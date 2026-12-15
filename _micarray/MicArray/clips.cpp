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
static constexpr int HDR = 60;                                           // RIFF + fmt(20) + fact + data
static const char* const DIR = "/clips";

static void putHeader(uint8_t* h, uint32_t dataBytes, uint32_t frames) {
  auto u32 = [&](int o, uint32_t v) { h[o] = v; h[o + 1] = v >> 8; h[o + 2] = v >> 16; h[o + 3] = v >> 24; };
  auto u16 = [&](int o, uint16_t v) { h[o] = v; h[o + 1] = v >> 8; };
  memcpy(h, "RIFF", 4); u32(4, HDR - 8 + dataBytes); memcpy(h + 8, "WAVE", 4);
  memcpy(h + 12, "fmt ", 4); u32(16, 20); u16(20, 0x11); u16(22, NUM_CH); u32(24, SAMPLE_RATE);
  u32(28, (uint32_t)((uint64_t)SAMPLE_RATE * BLOCK / SPB)); u16(32, BLOCK); u16(34, 4); u16(36, 2); u16(38, SPB);
  memcpy(h + 40, "fact", 4); u32(44, 4); u32(48, frames);
  memcpy(h + 52, "data", 4); u32(56, dataBytes);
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
static volatile uint8_t kind = 0;                     // was gerade geschrieben wird (wie req)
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
struct Entry { uint32_t seq; uint32_t bytes; time_t t; };
static int listClips(Entry* e, int max) {
  int n = 0;
  File d = FFat.open(DIR);
  if (!d) return 0;
  for (File f = d.openNextFile(); f && n < max; f = d.openNextFile()) {
    const char* nm = baseName(f.name());
    if (!f.isDirectory() && clipsValidName(nm)) { e[n].seq = seqOf(nm); e[n].bytes = f.size(); e[n].t = f.getLastWrite(); n++; }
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
  Entry e[CLIP_MAX_COUNT + 4];
  int n = listClips(e, CLIP_MAX_COUNT + 4);
  measure();
  const uint32_t needKb = (needBytes >> 10) + 8 + CLIP_FLASH_RESERVE_KB;   // + Verwaltung (Cluster, Verzeichnis)
  int i = 0;
  while (i < n && (n - i >= CLIP_MAX_COUNT || freeKb < needKb)) {
    char p[40]; pathOf(p, sizeof(p), e[i].seq);
    if (FFat.remove(p)) dlog("# Kurzaufnahme clip_%04lu.ima gelöscht (Platz für die neue)\n", (unsigned long)e[i].seq);
    i++;
    measure();
  }
  count = (uint16_t)(n - i);
  return freeKb >= needKb;
}

// Nach Stromausfall: Kopf passend zur Dateigröße setzen, angefangene Blöcke abschneiden
static void repair() {
  Entry e[CLIP_MAX_COUNT + 4];
  int n = listClips(e, CLIP_MAX_COUNT + 4);
  for (int i = 0; i < n; i++) {
    char p[40]; pathOf(p, sizeof(p), e[i].seq);
    if (e[i].seq >= seqNext) seqNext = e[i].seq + 1;
    if (e[i].bytes < (uint32_t)(HDR + BLOCK)) { FFat.remove(p); continue; }   // nichts Brauchbares drin
    uint32_t blocks = (e[i].bytes - HDR) / BLOCK, data = blocks * BLOCK;
    File f = FFat.open(p, "r+");
    if (!f) continue;
    uint8_t h[HDR]; f.read(h, HDR);
    uint32_t had = h[56] | (h[57] << 8) | (h[58] << 16) | ((uint32_t)h[59] << 24);
    if (had != data || memcmp(h, "RIFF", 4)) {
      putHeader(h, data, blocks * SPB);
      f.seek(0); f.write(h, HDR);
      dlog("# Kurzaufnahme clip_%04lu.ima nach Stromausfall repariert (%.1f s)\n", (unsigned long)e[i].seq, blocks * SPB / (float)SAMPLE_RATE);
    }
    f.close();
  }
  count = (uint16_t)listClips(e, CLIP_MAX_COUNT + 4);
}

bool clipsBusy() { return busy || req; }
ClipStart clipsStart(uint16_t back) {
  if (!ready || !gLog.ready()) return ClipStart::NotReady;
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
    case ClipStart::NotReady: return ready ? "Audio läuft nicht" : "Flash-Speicher nicht bereit";
    default: return "Kein Platz im Flash";
  }
}

void clipsInfo(ClipsInfo* i) {
  i->ready = ready; i->busy = busy; i->recMs = busy ? millis() - recStart : 0;
  i->count = count; i->totalKb = totalKb; i->freeKb = freeKb;
}

size_t clipsListJson(char* out, size_t len) {
  size_t n = snprintf(out, len, "{\"ready\":%s,\"busy\":%s,\"kind\":\"%s\",\"rec_s\":%.1f,\"max_s\":%d,\"back_s\":%d,\"total_kb\":%lu,\"free_kb\":%lu,"
                      "\"reserve_kb\":%d,\"current\":\"%s\",\"clips\":[",
                      ready ? "true" : "false", busy ? "true" : "false", busy ? (kind == 2 ? "back" : "live") : "",
                      busy ? (millis() - recStart) / 1000.0f : 0.0f,
                      CLIP_MAX_S, CLIP_BACK_S, (unsigned long)totalKb, (unsigned long)freeKb, CLIP_FLASH_RESERVE_KB, busy ? curName : "");
  if (ready) {
    Lock l;
    if (l.ok) {
      Entry e[CLIP_MAX_COUNT + 4];
      int k = listClips(e, CLIP_MAX_COUNT + 4);
      for (int i = k - 1; i >= 0 && n < len; i--) {                   // neueste zuerst
        char nm[24]; snprintf(nm, sizeof(nm), "clip_%04lu.ima", (unsigned long)e[i].seq);
        if (busy && !strcmp(nm, curName)) continue;                     // die laufende steht unter "current"
        uint32_t blocks = e[i].bytes > HDR ? (e[i].bytes - HDR) / BLOCK : 0;
        n += snprintf(out + n, len - n, "%s{\"name\":\"%s\",\"bytes\":%lu,\"secs\":%.1f,\"time\":%ld}", n && out[n - 1] != '[' ? "," : "",
                      nm, (unsigned long)e[i].bytes, blocks * SPB / (float)SAMPLE_RATE, (long)(e[i].t > 1600000000 ? e[i].t : 0));
      }
    }
  }
  if (n < len) n += snprintf(out + n, len - n, "]}");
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
  if (ok) { Entry e[CLIP_MAX_COUNT + 4]; count = (uint16_t)listClips(e, CLIP_MAX_COUNT + 4); measure(); noteState(); }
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
  uint64_t pos = 0, end = 0;
  uint32_t frames = 0, blocks = 0;
  for (;;) {
    if (req && !busy) {
      uint32_t want = req == 2 ? (uint32_t)reqBack * SAMPLE_RATE : (uint32_t)CLIP_MAX_S * SAMPLE_RATE;
      uint32_t needBytes = HDR + (want / SPB + 1) * BLOCK;
      bool ok = false;
      {
        Lock l;
        if (l.ok && makeRoom(needBytes)) {
          char p[40]; pathOf(p, sizeof(p), seqNext);
          f = FFat.open(p, "w");
          if (f) {
            uint8_t h[HDR]; putHeader(h, 0, 0);
            ok = f.write(h, HDR) == HDR;
            if (!ok) { f.close(); FFat.remove(p); }
          }
          if (ok) { snprintf(curName, sizeof(curName), "clip_%04lu.ima", (unsigned long)seqNext); seqNext++; }
        }
      }
      if (ok) {
        uint64_t head = gLog.head();
        pos = req == 2 ? (head > want ? head - want : 0) : head;
        end = pos + want;
        frames = blocks = 0;
        ovfAtStart = audioOverruns();
        for (int c = 0; c < NUM_CH; c++) st[c] = AdpcmState();
        recStart = millis();
        kind = req;
        busy = true;
        dlog("# Kurzaufnahme %s: %s\n", curName, req == 2 ? "letzte Sekunden" : "läuft (bis Stopp)");
      } else dlog("# Kurzaufnahme: kein Platz im Flash\n");
      req = 0;
    }
    if (!busy) { vTaskDelay(pdMS_TO_TICKS(50)); continue; }

    noteActivity();                                   // nicht einschlafen, solange eine Kurzaufnahme läuft
    uint64_t head = gLog.head();
    bool stopNow = wantStop || pos >= end;
    uint64_t upTo = head < end ? head : end;
    // ein ganzer Block liegt bereit – oder der Rest bis zum Ende/Stopp (sonst bliebe der letzte, kurze Block ewig liegen)
    if (upTo >= pos + SPB || (upTo > pos && (stopNow || upTo == end))) {
      uint32_t n = (uint32_t)(upTo - pos < (uint64_t)SPB ? upTo - pos : SPB);
      uint64_t before = pos;
      uint32_t got = gLog.read(pos, in, n);
      if (pos - before > got) dlog("# Kurzaufnahme: %lu Frames übersprungen (Flash zu langsam)\n", (unsigned long)(pos - before - got));
      for (uint32_t i = got; i < (uint32_t)SPB; i++)  // letzten Block mit dem letzten Wert auffüllen
        for (int c = 0; c < NUM_CH; c++) in[i * NUM_CH + c] = got ? in[(got - 1) * NUM_CH + c] : 0;
      encodeBlock(st, in, blk);
      bool okw = f.write(blk, BLOCK) == BLOCK;
      frames += got; blocks++;
      if (!okw) { dlog("# Kurzaufnahme: Schreiben fehlgeschlagen – beendet\n"); stopNow = true; pos = end; }
      if ((blocks & 15) == 0) {                       // etwa jede Sekunde: Reserve prüfen (Sicherheitsnetz)
        measure();
        if (freeKb < CLIP_FLASH_RESERVE_KB) { dlog("# Kurzaufnahme: Flash-Reserve erreicht – beendet\n"); stopNow = true; pos = end; }
      }
      vTaskDelay(1);                                  // andere Tasks auf diesem Kern nicht aushungern
      if (!(stopNow && pos >= upTo) && pos < end) continue;
    } else if (!stopNow) { vTaskDelay(pdMS_TO_TICKS(20)); continue; }
    // Abschließen
    uint8_t h[HDR]; putHeader(h, blocks * BLOCK, frames);
    f.seek(0); f.write(h, HDR); f.close();
    dlog("# Kurzaufnahme %s fertig: %.1f s, %lu kB\n", curName, frames / (float)SAMPLE_RATE, (unsigned long)((HDR + blocks * BLOCK) >> 10));
    if (uint32_t o = audioOverruns() - ovfAtStart)
      dlog("# Kurzaufnahme %s: %lu Aussetzer beim Mitschreiben (Mic-Puffer übergelaufen)\n", curName, (unsigned long)o);
    { Lock l; Entry e[CLIP_MAX_COUNT + 4]; count = (uint16_t)listClips(e, CLIP_MAX_COUNT + 4); measure(); }
    noteState();
    busy = false; wantStop = false; curName[0] = 0;
  }
}

bool clipsBegin() {
  if (!mx) mx = xSemaphoreCreateMutex();
  if (!mx) return false;
  return xTaskCreatePinnedToCore(clipTask, "clips", STACK_CLIPS, nullptr, 4, nullptr, 1) == pdPASS;
}
