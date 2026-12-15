#include "clips.h"
#include <FFat.h>
#include "config.h"
#include "shared.h"
#include "audio.h"
#include "health.h"
#include "settings.h"
#include "adpcm.h"

// ---------------- WAV mit IMA-ADPCM (Microsoft-Format 0x0011) ----------------
// Ein Block: je Kanal 4 Byte Kopf (erstes Sample, Index), dann abwechselnd je Kanal 4 Byte = 8 Samples.
static constexpr int BLOCK = 512 * NUM_CH;                              // 2048 Byte je Block
static constexpr int SPB = (BLOCK - 4 * NUM_CH) * 2 / NUM_CH + 1;       // 1017 Frames je Block
static constexpr int HDR_OLD = 60;                                       // bis 2.5: RIFF + fmt(20) + fact + data
static constexpr int HDR = 76;                                           // ab 2.6: dazu "mrec" (Aufnahme-Nummer, Teil)
static constexpr int HDR_MAX = 96;                                       // so viel lesen, um den Kopf zu finden
// Teil einer Aufnahme: ganze Blöcke (~30 s), damit beim Zusammenfügen kein aufgefüllter Block in der Mitte steht
static constexpr uint32_t SEG_FRAMES = (uint32_t)CLIP_MAX_S * SAMPLE_RATE / SPB * SPB;
static const char* const DIR = "/clips";

// Kopf schreiben. rec/part landen im eigenen Chunk "mrec" vor "data" – RIFF-Leser (Web-Seite ab 2.5, ima.py,
// Audacity) überspringen unbekannte Chunks. hdr = HDR_OLD: Kopf ohne "mrec" (Dateien aus 2.5 reparieren).
static void putHeader(uint8_t* h, uint32_t dataBytes, uint32_t frames, uint32_t rec, uint16_t part, int hdr = HDR) {
  auto u32 = [&](int o, uint32_t v) { h[o] = v; h[o + 1] = v >> 8; h[o + 2] = v >> 16; h[o + 3] = v >> 24; };
  auto u16 = [&](int o, uint16_t v) { h[o] = v; h[o + 1] = v >> 8; };
  memcpy(h, "RIFF", 4); u32(4, hdr - 8 + dataBytes); memcpy(h + 8, "WAVE", 4);
  memcpy(h + 12, "fmt ", 4); u32(16, 20); u16(20, 0x11); u16(22, NUM_CH); u32(24, SAMPLE_RATE);
  u32(28, (uint32_t)((uint64_t)SAMPLE_RATE * BLOCK / SPB)); u16(32, BLOCK); u16(34, 4); u16(36, 2); u16(38, SPB);
  memcpy(h + 40, "fact", 4); u32(44, 4); u32(48, frames);
  int o = 52;
  if (hdr == HDR) { memcpy(h + o, "mrec", 4); u32(o + 4, 8); u32(o + 8, rec); u16(o + 12, part); u16(o + 14, 0); o += 16; }
  memcpy(h + o, "data", 4); u32(o + 4, dataBytes);
}

// Kopf lesen: wo die Daten beginnen, und (ab 2.6) Aufnahme-Nummer und Teil. false: kein brauchbarer Kopf.
static bool parseHeader(const uint8_t* h, size_t n, int* hdr, uint32_t* rec, uint16_t* part) {
  auto u32 = [&](size_t o) { return (uint32_t)h[o] | h[o + 1] << 8 | h[o + 2] << 16 | (uint32_t)h[o + 3] << 24; };
  *rec = 0; *part = 1;
  if (n < (size_t)HDR_OLD || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) return false;
  for (size_t o = 12; o + 8 <= n; ) {
    uint32_t sz = u32(o + 4);
    if (!memcmp(h + o, "data", 4)) { *hdr = (int)o + 8; return true; }
    if (!memcmp(h + o, "mrec", 4) && sz >= 6 && o + 14 <= n) { *rec = u32(o + 8); *part = (uint16_t)(h[o + 12] | h[o + 13] << 8); }
    if (sz > 64) return false;                                         // kein Kopf von uns
    o += 8 + sz + (sz & 1);
  }
  return false;
}

// Ein Block aus SPB interleavten Frames; der Zustand (Index) läuft über die Blöcke weiter
static void encodeBlock(AdpcmState* st, const int16_t* in, uint8_t* out) {
  for (int c = 0; c < NUM_CH; c++) {
    st[c].pred = in[c];                                                  // erstes Sample steht unverändert im Kopf
    uint8_t* h = out + 4 * c;
    h[0] = (uint8_t)(st[c].pred & 0xFF); h[1] = (uint8_t)((uint16_t)st[c].pred >> 8); h[2] = (uint8_t)st[c].index; h[3] = 0;
  }
  uint8_t* p = out + 4 * NUM_CH;
  for (int g = 0; g < (SPB - 1) / 8; g++)
    for (int c = 0; c < NUM_CH; c++)
      for (int k = 0; k < 8; k += 2) {
        int f = 1 + g * 8 + k;
        uint8_t lo = adpcmEncodeSample(st[c], in[f * NUM_CH + c]);
        uint8_t hi = adpcmEncodeSample(st[c], in[(f + 1) * NUM_CH + c]);
        *p++ = (uint8_t)(lo | (hi << 4));
      }
}

// ---------------- Zustand ----------------
static SemaphoreHandle_t mx = nullptr;                // Liste, Löschen, Platz schaffen: nie gleichzeitig
static volatile bool ready = false, busy = false, wantStop = false;
static volatile uint8_t req = 0;                      // 1 = ab jetzt, 2 = rückwirkend
static volatile uint8_t kind = 0;                     // was gerade geschrieben wird (wie req; 3 = Aufnahme)
// Jede Aufnahme (rec_on … rec_off) wird auch ins Gerät geschrieben, in Teilen von ~30 s (ab 2.6)
static volatile uint32_t doneSession = 0;             // diese Aufnahme (G.sessionId) ist geschrieben oder wird es gerade
static volatile uint32_t recId = 0;                   // Nummer der laufenden Aufnahme im Gerät (= Nummer ihres 1. Teils)
static volatile uint16_t recPart = 0;
static volatile uint16_t reqBack = 0;
static volatile uint32_t recStart = 0;
static volatile uint16_t count = 0;
static volatile uint32_t totalKb = 0, freeKb = 0;
static char curName[24] = "";
static uint32_t seqNext = 1;
static uint32_t ovfAtStart = 0;
// Während der Flash gelöscht wird, steht der Cache – fast immer reicht die DMA-Reserve (100 ms). Wenn nicht, zählt die
// I2S-Treiber-ISR einen Überlauf: den melden wir beim Abschluss, damit eine Aufnahme mit Lücke nicht unbemerkt bleibt.
static uint32_t audioOverruns() { AudioDiag d; audioDiag(&d); return d.overruns[0] + d.overruns[1]; }

struct Lock { bool ok; Lock() : ok(mx && xSemaphoreTake(mx, pdMS_TO_TICKS(2000)) == pdTRUE) {} ~Lock() { if (ok) xSemaphoreGive(mx); } };

bool clipsValidName(const char* n) {
  size_t l = n ? strlen(n) : 0;
  if (l < 10 || l > 20 || strncmp(n, "clip_", 5) || strcmp(n + l - 4, ".ima")) return false;
  for (size_t i = 5; i < l - 4; i++) if (n[i] < '0' || n[i] > '9') return false;
  return true;
}
static uint32_t seqOf(const char* n) { return (uint32_t)strtoul(n + 5, nullptr, 10); }
static const char* baseName(const char* p) { const char* s = strrchr(p, '/'); return s ? s + 1 : p; }

static void measure() {
  totalKb = (uint32_t)(FFat.totalBytes() >> 10);
  uint64_t used = FFat.usedBytes();
  freeKb = (uint32_t)((FFat.totalBytes() > used ? FFat.totalBytes() - used : 0) >> 10);
}

// Clips der Reihe nach (älteste zuerst). Höchstens CLIP_MAX_COUNT + 4 – mehr legt die Firmware nie an.
// Die Liste liegt einmal im PSRAM (nicht auf den Stacks der Tasks); benutzt wird sie nur unter der Sperre mx
// (bzw. vor "ready" nur vom Clip-Task).
static constexpr int MAXF = CLIP_MAX_COUNT + 4;
struct Entry { uint32_t seq, bytes, t, rec; uint16_t part; uint8_t hdr; };
static Entry* listBuf() { static Entry* e = nullptr; if (!e) e = (Entry*)bigAlloc(sizeof(Entry) * MAXF); return e; }
static int listClips(Entry* e) {
  int n = 0;
  if (!e) return 0;
  File d = FFat.open(DIR);
  if (!d) return 0;
  for (File f = d.openNextFile(); f && n < MAXF; f = d.openNextFile()) {
    const char* nm = baseName(f.name());
    if (!f.isDirectory() && clipsValidName(nm)) {
      uint8_t h[HDR_MAX]; int hdr = HDR_OLD;
      size_t got = f.read(h, sizeof(h));
      Entry& x = e[n++];
      x.seq = seqOf(nm); x.bytes = f.size(); x.t = (uint32_t)f.getLastWrite();
      if (!parseHeader(h, got, &hdr, &x.rec, &x.part)) hdr = HDR_OLD;
      x.hdr = (uint8_t)hdr;
    }
    f.close();
  }
  d.close();
  for (int i = 1; i < n; i++) for (int j = i; j > 0 && e[j].seq < e[j - 1].seq; j--) { Entry t = e[j]; e[j] = e[j - 1]; e[j - 1] = t; }
  return n;
}
static void pathOf(char* p, size_t n, uint32_t seq) { snprintf(p, n, "%s/clip_%04lu.ima", DIR, (unsigned long)seq); }

static void noteState() {
  char n[48];
  snprintf(n, sizeof(n), "%u Clips · %lu kB frei", (unsigned)count, (unsigned long)freeKb);
  healthSet(M_CLIPS, ModState::Ok, n);
}

// Platz für needBytes schaffen: älteste löschen, bis die neue passt und die Reserve frei bleibt
static bool makeRoom(uint32_t needBytes) {
  Entry* e = listBuf();
  int n = listClips(e);
  measure();
  const uint32_t needKb = (needBytes >> 10) + 8 + CLIP_FLASH_RESERVE_KB;   // + Verwaltung (Cluster, Verzeichnis)
  int i = 0;
  while (i < n && (n - i >= CLIP_MAX_COUNT || freeKb < needKb)) {
    char p[40]; pathOf(p, sizeof(p), e[i].seq);
    if (FFat.remove(p)) dlog("# Kurzaufnahme clip_%04lu.ima gelöscht (Platz für die neue)\n", (unsigned long)e[i].seq);
    if (recId && e[i].rec == recId) dlog("# Aufnahme im Gerät: Teil %u dieser Aufnahme gelöscht – die neuesten bleiben\n", (unsigned)e[i].part);
    i++;
    measure();
  }
  count = (uint16_t)(n - i);
  return freeKb >= needKb;
}

// Nach Stromausfall: Kopf passend zur Dateigröße setzen, angefangene Blöcke abschneiden
static void repair() {
  Entry* e = listBuf();
  int n = listClips(e);
  for (int i = 0; i < n; i++) {
    char p[40]; pathOf(p, sizeof(p), e[i].seq);
    if (e[i].seq >= seqNext) seqNext = e[i].seq + 1;
    int hdr = e[i].hdr;
    if (e[i].bytes < (uint32_t)(hdr + BLOCK)) { FFat.remove(p); continue; }   // nichts Brauchbares drin
    uint32_t blocks = (e[i].bytes - hdr) / BLOCK, data = blocks * BLOCK;
    File f = FFat.open(p, "r+");
    if (!f) continue;
    uint8_t h[HDR_MAX] = {}; f.read(h, hdr);
    uint32_t had = h[hdr - 4] | (h[hdr - 3] << 8) | (h[hdr - 2] << 16) | ((uint32_t)h[hdr - 1] << 24);
    if (had != data || memcmp(h, "RIFF", 4)) {
      putHeader(h, data, blocks * SPB, e[i].rec, e[i].part, hdr);
      f.seek(0); f.write(h, hdr);
      dlog("# Kurzaufnahme clip_%04lu.ima nach Stromausfall repariert (%.1f s)\n", (unsigned long)e[i].seq, blocks * SPB / (float)SAMPLE_RATE);
    }
    f.close();
  }
  count = (uint16_t)listClips(e);
}

// beschäftigt auch, solange eine Aufnahme noch nicht (fertig) ins Gerät geschrieben ist – vor dem Schlafen abwarten
bool clipsBusy() { return busy || req || (ready && G.sessionId != doneSession); }
ClipStart clipsStart(uint16_t back) {
  if (!ready || !gLog.ready()) return ClipStart::NotReady;
  if (G.recording) return ClipStart::Recording;          // die Aufnahme wird ohnehin im Gerät gespeichert
  if (busy || req) return ClipStart::Busy;
  reqBack = back > AUDIO_LOG_SECONDS - 5 ? AUDIO_LOG_SECONDS - 5 : back;
  wantStop = false;
  req = back ? 2 : 1;
  for (int i = 0; i < 40 && req; i++) delay(10);       // der Task meldet gleich, ob Platz da ist
  if (req) return ClipStart::Ok;                         // nimmt ihn gleich an
  return busy ? ClipStart::Ok : ClipStart::NoSpace;
}
void clipsStop() { wantStop = true; }
void clipsFinish(uint32_t waitMs) {
  if (!busy) return;
  wantStop = true;
  for (uint32_t t = 0; busy && t < waitMs; t += 10) delay(10);
}
const char* clipStartText(ClipStart r) {
  switch (r) {
    case ClipStart::Ok: return "";
    case ClipStart::Busy: return "Läuft schon";
    case ClipStart::Recording: return "Die Aufnahme wird schon im Gerät gespeichert";
    case ClipStart::NotReady: return ready ? "Audio läuft nicht" : "Flash-Speicher nicht bereit";
    default: return "Kein Platz im Flash";
  }
}

void clipsInfo(ClipsInfo* i) {
  i->ready = ready; i->busy = busy; i->recMs = busy ? millis() - recStart : 0;
  i->recId = busy && kind == 3 ? recId : 0;
  i->count = count; i->totalKb = totalKb; i->freeKb = freeKb;
}

size_t clipsListJson(char* out, size_t len) {
  bool b = busy; uint8_t k3 = kind;
  size_t n = snprintf(out, len, "{\"ready\":%s,\"busy\":%s,\"kind\":\"%s\",\"rec_s\":%.1f,\"max_s\":%d,\"back_s\":%d,\"total_kb\":%lu,\"free_kb\":%lu,"
                      "\"reserve_kb\":%d,\"current\":\"%s\",\"rec\":%lu,\"part\":%u,\"clips\":[",
                      ready ? "true" : "false", b ? "true" : "false", b ? (k3 == 3 ? "rec" : k3 == 2 ? "back" : "live") : "",
                      b ? (millis() - recStart) / 1000.0f : 0.0f,
                      CLIP_MAX_S, CLIP_BACK_S, (unsigned long)totalKb, (unsigned long)freeKb, CLIP_FLASH_RESERVE_KB, b ? curName : "",
                      (unsigned long)(b && k3 == 3 ? recId : 0), (unsigned)(b && k3 == 3 ? recPart : 0));
  if (n >= len) return len ? len - 1 : 0;
  if (ready) {
    Lock l;
    if (l.ok) {
      Entry* e = listBuf();
      int k = listClips(e);
      bool first = true;
      for (int i = k - 1; i >= 0; i--) {                              // neueste zuerst
        char nm[24]; snprintf(nm, sizeof(nm), "clip_%04lu.ima", (unsigned long)e[i].seq);
        if (busy && !strcmp(nm, curName)) continue;                     // die laufende steht unter "current"
        uint32_t blocks = e[i].bytes > e[i].hdr ? (e[i].bytes - e[i].hdr) / BLOCK : 0;
        char one[160];
        int w = snprintf(one, sizeof(one), "%s{\"name\":\"%s\",\"bytes\":%lu,\"secs\":%.1f,\"time\":%ld,\"rec\":%lu,\"part\":%u}",
                         first ? "" : ",", nm, (unsigned long)e[i].bytes, blocks * SPB / (float)SAMPLE_RATE,
                         (long)(e[i].t > 1600000000 ? e[i].t : 0), (unsigned long)e[i].rec, (unsigned)e[i].part);
        if (w <= 0 || n + (size_t)w + 3 > len) break;                   // passt nicht mehr: lieber kürzer als kaputtes JSON
        memcpy(out + n, one, (size_t)w + 1); n += (size_t)w; first = false;
      }
    }
  }
  if (n + 3 <= len) n += snprintf(out + n, len - n, "]}");
  return n < len ? n : len - 1;
}

static size_t b64(const uint8_t* in, size_t n, char* out) {
  static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  size_t o = 0;
  for (size_t i = 0; i < n; i += 3) {
    uint32_t v = in[i] << 16 | (i + 1 < n ? in[i + 1] << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
    out[o++] = T[v >> 18 & 63]; out[o++] = T[v >> 12 & 63];
    out[o++] = i + 1 < n ? T[v >> 6 & 63] : '='; out[o++] = i + 2 < n ? T[v & 63] : '=';
  }
  return o;
}

size_t clipsReadJson(const char* name, uint32_t off, uint32_t want, char* out, size_t outLen) {
  if (!ready || !clipsValidName(name)) return snprintf(out, outLen, "{\"ok\":false,\"error\":\"Ungültiger Name\"}");
  if (busy && !strcmp(name, curName)) return snprintf(out, outLen, "{\"ok\":false,\"error\":\"Wird gerade aufgenommen\"}");
  char p[40]; snprintf(p, sizeof(p), "%s/%s", DIR, name);
  File f = FFat.open(p, "r");
  if (!f) return snprintf(out, outLen, "{\"ok\":false,\"error\":\"Nicht gefunden\"}");
  uint32_t total = f.size();
  if (want > 2048) want = 2048;
  // Hinten im Puffer lesen, vorne als Base64 schreiben: die Ausgabe (4 Zeichen je 3 Byte) holt die noch nicht
  // gelesenen Bytes nie ein, solange vorne Platz für den Kopf und das Ergebnis ist (4096 B reichen für 2048 B)
  if (outLen < 200 + want * 4 / 3 + 8 || outLen < want + 200) { f.close(); return snprintf(out, outLen, "{\"ok\":false,\"error\":\"Puffer zu klein\"}"); }
  uint8_t* raw = (uint8_t*)out + outLen - want;
  uint32_t got = 0;
  if (off < total && f.seek(off)) got = f.read(raw, want);
  f.close();
  size_t n = snprintf(out, outLen, "{\"ok\":true,\"f\":\"%s\",\"off\":%lu,\"n\":%lu,\"total\":%lu,\"b64\":\"", name,
                      (unsigned long)off, (unsigned long)got, (unsigned long)total);
  n += b64(raw, got, out + n);
  n += snprintf(out + n, outLen - n, "\"}");
  return n;
}

bool clipsDelete(const char* name) {
  if (!ready || !clipsValidName(name) || (busy && !strcmp(name, curName))) return false;
  Lock l; if (!l.ok) return false;
  char p[40]; snprintf(p, sizeof(p), "%s/%s", DIR, name);
  bool ok = FFat.remove(p);
  if (ok) { count = (uint16_t)listClips(listBuf()); measure(); noteState(); }
  return ok;
}

bool clipsOpen(const char* name, File* f) {
  if (!ready || !clipsValidName(name) || (busy && !strcmp(name, curName))) return false;
  char p[40]; snprintf(p, sizeof(p), "%s/%s", DIR, name);
  *f = FFat.open(p, "r");
  return (bool)*f;
}

// ---------------- Aufnahme-Task ----------------
static void clipTask(void*) {
  // 0) Erst einbinden, wenn gerade kein anderes Bauteil startet (Mikrofone, Bluetooth … in setup()). Stürzt das Gerät
  //    beim Start eines Bauteils ab, sperrt der Startwächter alle, die gerade starten – die Kurzaufnahmen sollen dann
  //    nicht für den Absturz von z. B. Bluetooth mitgesperrt werden (und umgekehrt).
  for (uint32_t t0 = millis(), calm = 0; millis() - t0 < 20000; vTaskDelay(pdMS_TO_TICKS(50))) {
    if (healthStarting() & ~(1u << M_CLIPS)) calm = 0;
    else if ((calm += 50) >= 1000) break;
  }
  // 1) Einbinden – beim allerersten Mal formatieren (kann eine Weile dauern, der Startwächter wartet so lange)
  healthEnter(M_CLIPS);
  healthAllowLongStart(M_CLIPS, 180000);
  bool mounted = FFat.begin(false, "/ffat", 4, "ffat");
  if (!mounted) {
    healthSet(M_CLIPS, ModState::Starting, "richtet den Flash-Speicher ein (einmalig) …");
    dlog("# Kurzaufnahmen: richte den Flash-Speicher ein (einmalig, dauert etwas) …\n");
    mounted = FFat.format(false, (char*)"ffat") && FFat.begin(false, "/ffat", 4, "ffat");
  }
  if (!mounted) { healthLeave(M_CLIPS, ModState::Failed, "Flash-Speicher (ffat) lässt sich nicht einbinden"); vTaskDelete(nullptr); }
  if (!FFat.exists(DIR)) FFat.mkdir(DIR);
  repair();
  measure();
  // 2) Puffer – nur, wenn danach genug PSRAM frei bleibt
  const size_t inBytes = SPB * NUM_CH * sizeof(int16_t);
  size_t psFree = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
  int16_t* in = nullptr; uint8_t* blk = nullptr;
  if (psFree >= (size_t)CLIP_PSRAM_RESERVE_KB * 1024 + inBytes + BLOCK) {
    in = (int16_t*)heap_caps_malloc(inBytes, MALLOC_CAP_SPIRAM);
    blk = (uint8_t*)heap_caps_malloc(BLOCK, MALLOC_CAP_SPIRAM);
  }
  if (!in || !blk) {
    healthLeave(M_CLIPS, ModState::Failed, "zu wenig PSRAM frei – Kurzaufnahmen aus");
    vTaskDelete(nullptr);
  }
  healthLeave(M_CLIPS, ModState::Ok);
  noteState();
  ready = true;
  dlog("# Kurzaufnahmen: %u im Flash, %lu kB frei von %lu kB\n", (unsigned)count, (unsigned long)freeKb, (unsigned long)totalKb);

  AdpcmState st[NUM_CH];
  File f;
  uint64_t pos = 0, end = 0;                          // end: hier endet die laufende Datei
  uint32_t frames = 0, blocks = 0;
  uint32_t recSession = 0;                            // Aufnahme (G.sessionId), deren Teile gerade geschrieben werden
  uint64_t recStopAt = UINT64_MAX;                    // dort endet sie (bekannt, sobald sie gestoppt ist)

  // Neue Datei anlegen: vorher die ältesten löschen, bis sie (needBytes) sicher passt und die Reserve frei bleibt
  auto openFile = [&](uint32_t needBytes, bool recFile, uint16_t part) -> bool {   // recFile: Teil einer Aufnahme
    Lock l;
    if (!l.ok || !makeRoom(needBytes)) return false;
    char p[40]; pathOf(p, sizeof(p), seqNext);
    f = FFat.open(p, "w");
    if (!f) return false;
    uint32_t rec = !recFile ? 0 : part == 1 ? seqNext : recId;       // Nummer der Aufnahme = Nummer ihres 1. Teils
    uint8_t h[HDR]; putHeader(h, 0, 0, rec, part);
    if (f.write(h, HDR) != HDR) { f.close(); FFat.remove(p); return false; }
    snprintf(curName, sizeof(curName), "clip_%04lu.ima", (unsigned long)seqNext);
    if (recFile && part == 1) recId = seqNext;
    seqNext++;
    frames = blocks = 0;
    ovfAtStart = audioOverruns();
    for (int c = 0; c < NUM_CH; c++) st[c] = AdpcmState();
    return true;
  };
  // Nächster Teil der Aufnahme – Platz für einen ganzen Teil
  auto openPart = [&]() -> bool {
    uint16_t part = recPart + 1;
    if (!openFile(HDR + SEG_FRAMES / SPB * BLOCK, true, part)) return false;
    recPart = part;
    end = pos + SEG_FRAMES;
    dlog("# Aufnahme im Gerät: %s (Teil %u)\n", curName, (unsigned)part);
    return true;
  };

  for (;;) {
    // Jede Aufnahme (rec_on … rec_off) auch ins Gerät – auch eine, die schon wieder gestoppt ist (aus dem AudioLog)
    bool recPending = G.sessionId && G.sessionId != doneSession;
    if (!busy && recPending) {
      recSession = G.sessionId; doneSession = recSession;
      if (req) { req = 0; dlog("# Kurzaufnahme verworfen: die Aufnahme wird ohnehin im Gerät gespeichert\n"); }
      pos = G.recStartFrame;
      recStopAt = UINT64_MAX;
      recId = 0; recPart = 0;
      if (openPart()) { recStart = millis(); kind = 3; busy = true; }
      else { recId = 0; recPart = 0; dlog("# Aufnahme im Gerät: kein Platz im Flash – nur Server/SD\n"); }
    } else if (req && !busy) {
      uint32_t want = req == 2 ? (uint32_t)reqBack * SAMPLE_RATE : (uint32_t)CLIP_MAX_S * SAMPLE_RATE;
      uint32_t needBytes = HDR + (want / SPB + 1) * BLOCK;
      if (openFile(needBytes, false, 1)) {
        uint64_t head = gLog.head();
        pos = req == 2 ? (head > want ? head - want : 0) : head;
        end = pos + want;
        recStart = millis();
        kind = req;
        busy = true;
        dlog("# Kurzaufnahme %s: %s\n", curName, req == 2 ? "letzte Sekunden" : "läuft (bis Stopp)");
      } else dlog("# Kurzaufnahme: kein Platz im Flash\n");
      req = 0;
    }
    if (!busy) { vTaskDelay(pdMS_TO_TICKS(50)); continue; }

    bool isRec = kind == 3;
    if (!isRec) noteActivity();                       // nicht einschlafen, solange eine Kurzaufnahme läuft (eine Aufnahme
                                                      // hält das Gerät nicht wach – wie bisher)
    if (isRec && recStopAt == UINT64_MAX && !(G.recording && G.sessionId == recSession)) recStopAt = G.recStopFrame;
    // Kurzaufnahme: Stopp – auch, wenn eine Aufnahme startet (die kommt dann dran)
    bool manualStop = !isRec && (wantStop || (kind == 1 && recPending));
    uint64_t head = gLog.head();
    uint64_t limit = isRec && recStopAt < end ? recStopAt : end;   // hier endet diese Datei
    uint64_t upTo = head < limit ? head : limit;
    bool wrote = false;
    // ein ganzer Block liegt bereit – oder der Rest bis zum Ende/Stopp (sonst bliebe der letzte, kurze Block ewig liegen)
    if (pos < limit && (upTo >= pos + SPB || (upTo > pos && (upTo == limit || manualStop)))) {
      uint32_t n = (uint32_t)(upTo - pos < (uint64_t)SPB ? upTo - pos : SPB);
      uint32_t got = gLog.read(pos, in, n, AR_FLASH);
      for (uint32_t i = got; i < (uint32_t)SPB; i++)  // letzten Block mit dem letzten Wert auffüllen
        for (int c = 0; c < NUM_CH; c++) in[i * NUM_CH + c] = got ? in[(got - 1) * NUM_CH + c] : 0;
      encodeBlock(st, in, blk);
      bool okw = f.write(blk, BLOCK) == BLOCK;
      frames += got; blocks++;
      wrote = true;
      if (!okw) {
        dlog("# Kurzaufnahme: Schreiben fehlgeschlagen – beendet\n");
        end = pos;
        if (isRec) recStopAt = pos;                   // im Gerät ist hier Schluss (Server/SD laufen weiter)
      }
      if ((blocks & 15) == 0) {                       // etwa jede Sekunde: Reserve prüfen (Sicherheitsnetz)
        measure();
        if (freeKb < CLIP_FLASH_RESERVE_KB) {
          dlog("# Kurzaufnahme: Flash-Reserve erreicht – %s\n", isRec ? "nächster Teil macht Platz" : "beendet");
          end = pos;                                  // diese Datei schließen; eine Aufnahme geht im nächsten Teil weiter
        }
      }
      vTaskDelay(1);                                  // andere Tasks auf diesem Kern nicht aushungern
    }
    bool fileDone = pos >= end || (isRec && pos >= recStopAt) || (manualStop && pos >= upTo);
    if (!fileDone) { if (!wrote) vTaskDelay(pdMS_TO_TICKS(20)); continue; }
    // Datei abschließen
    uint8_t h[HDR]; putHeader(h, blocks * BLOCK, frames, isRec ? recId : 0, isRec ? recPart : 1);
    f.seek(0); f.write(h, HDR); f.close();
    if (isRec && !blocks) {                           // leerer Teil (Aufnahme endete genau an der Grenze): weg damit
      char p[40]; snprintf(p, sizeof(p), "%s/%s", DIR, curName);
      Lock l; FFat.remove(p);
    } else dlog("# %s %s fertig: %.1f s, %lu kB\n", isRec ? "Aufnahme im Gerät:" : "Kurzaufnahme", curName,
                frames / (float)SAMPLE_RATE, (unsigned long)((HDR + blocks * BLOCK) >> 10));
    if (uint32_t o = audioOverruns() - ovfAtStart)
      dlog("# Kurzaufnahme %s: %lu Aussetzer beim Mitschreiben (Mic-Puffer übergelaufen)\n", curName, (unsigned long)o);
    { Lock l; if (l.ok) { count = (uint16_t)listClips(listBuf()); measure(); } }
    noteState();
    if (isRec && pos < recStopAt) {                   // Aufnahme läuft weiter: nächster Teil
      if (openPart()) continue;
      dlog("# Aufnahme im Gerät: kein Platz für den nächsten Teil – nur noch Server/SD\n");
    }
    busy = false; wantStop = false; curName[0] = 0; kind = 0;
    if (isRec) { recId = 0; recPart = 0; }
  }
}

bool clipsBegin() {
  if (!mx) mx = xSemaphoreCreateMutex();
  if (!mx) return false;
  return xTaskCreatePinnedToCore(clipTask, "clips", STACK_CLIPS, nullptr, 4, nullptr, 1) == pdPASS;
}
