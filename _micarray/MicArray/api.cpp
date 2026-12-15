#include "api.h"
#include "esp_heap_caps.h"
#include "config.h"
#include "shared.h"
#include "settings.h"
#include "audio.h"
#include "storage.h"
#include "calib.h"
#include "leds.h"
#include "imu_bmi160.h"
#include "power.h"
#include "pins.h"
#include "health.h"
#include "link_ws.h"
#include "sensors.h"
#include "clips.h"
#include <WiFi.h>
#include <esp_system.h>

static const char* tf(bool b) { return b ? "true" : "false"; }

const char* hostName() {                       // "micarray-3f2a" (für http://micarray-3f2a.local)
  static char h[32] = "";
  if (!h[0]) {
    strncpy(h, deviceId(), sizeof(h) - 1);
    for (char* p = h; *p; p++) *p = tolower(*p);
  }
  return h;
}

static void micCount(int* good, int* alive);

// Codes aus ESP-IDF 5.5 (esp_wifi_types_generic.h, Tabelle „Wi-Fi Reason Code“ im WLAN-Leitfaden)
const char* wifiReasonText(uint16_t r, char* buf, size_t n) {
  switch (r) {
    case 0:   return "";
    case 2:                                   // AUTH_EXPIRE (beim Verbinden: Anmeldung läuft in die Zeitüberschreitung)
    case 15:                                  // 4WAY_HANDSHAKE_TIMEOUT – laut ESP-IDF: falsches Passwort
    case 204: return "Passwort falsch?";      // HANDSHAKE_TIMEOUT (dasselbe, ESP-eigener Code)
    case 201: return "Netz nicht gefunden";   // NO_AP_FOUND
    case 202: return "Anmeldung abgelehnt";   // AUTH_FAIL
    case 5:   return "Router lässt keine weiteren Geräte zu";   // ASSOC_TOOMANY
    case 203: return "Router lehnt die Verbindung ab";          // ASSOC_FAIL
    case 205: return "Verbindung fehlgeschlagen";               // CONNECTION_FAIL
    case 3:   return "Vom Router getrennt";   // AUTH_LEAVE
    case 8:   return "Vom Gerät getrennt";    // ASSOC_LEAVE (esp_wifi_disconnect)
    case 4:                                   // DISASSOC_DUE_TO_INACTIVITY
    case 200: return "Verbindung abgerissen (Signal zu schwach?)";   // BEACON_TIMEOUT
    case 210: return "Verschlüsselung passt nicht";             // NO_AP_FOUND_W_COMPATIBLE_SECURITY
    case 211: return "Netz zu schwach verschlüsselt";           // NO_AP_FOUND_IN_AUTHMODE_THRESHOLD (mind. WPA2)
    case 212: return "Signal zu schwach";                       // NO_AP_FOUND_IN_RSSI_THRESHOLD
  }
  snprintf(buf, n, "Getrennt (Code %u)", (unsigned)r);
  return buf;
}

static long secsSince(uint32_t ms) { return (long)((millis() - ms) / 1000); }

static float skipSecs() {                     // übersprungenes Audio, alle Ausgänge zusammen (Diagnose: je Ausgang)
  uint64_t f = 0;
  for (int r = 0; r < AR_COUNT; r++) f += G.audioSkip[r];
  return f / (float)SAMPLE_RATE;
}

size_t apiStatus(char* out, size_t len) {
  char name[100], ssid[80], saved[80], url[260], file[110], src[40], rtxt[60], rj[80], cw[120];
  jstr(saved, sizeof(saved), S.wifiSsid);
  int micsGood, micsAlive; micCount(&micsGood, &micsAlive);
  jstr(name, sizeof(name), S.name);
  WifiLink wl = wifiLinkCopy();                // gesammelt vom WLAN-Task
  if (!wl.up) wl.ap = WifiAp();                // Daten des WLANs nur, solange verbunden
  jstr(ssid, sizeof(ssid), wl.ap.ssid);
  jstr(url, sizeof(url), S.wsUrl);
  jstr(file, sizeof(file), G.recording ? G.fileName : "");
  jstr(src, sizeof(src), G.calSource);
  jstr(cw, sizeof(cw), G.calWhy);
  jstr(rj, sizeof(rj), wifiReasonText(wl.reason, rtxt, sizeof(rtxt)));
  ClipsInfo ci; clipsInfo(&ci);
  return snprintf(out, len,
    "{\"device\":\"%s\",\"name\":%s,\"fw\":\"%s\",\"uptime\":%lu,\"batt_mv\":%u,\"usb\":%s,\"chg\":%s,\"usb_host\":%s,"
    "\"rec\":%s,\"session\":%lu,\"file\":%s,\"level\":%.1f,"
    "\"cal\":{\"ok\":%s,\"on\":%s,\"waiting\":%s,\"src\":%s,\"offset\":%d,\"trim\":[%.2f,%.2f,%.2f,%.2f],\"tilt\":%.2f,\"noise\":%.1f,\"why\":%s,\"rejects\":%lu},"
    "\"mics\":{\"good\":%d,\"alive\":%d,\"of\":%d},"
    "\"cloud\":%s,\"ws_enable\":%s,\"ws_url\":%s,"
    "\"wifi\":{\"on\":%s,\"up\":%s,\"ssid\":%s,\"saved\":%s,\"searching\":%s,\"rssi\":%d,\"ip\":\"%s\",\"host\":\"%s.local\","
    "\"channel\":%u,\"bssid\":\"%s\",\"gw\":\"%s\",\"since_s\":%ld,\"tries\":%u,\"reason\":%u,\"reason_text\":%s,\"down_s\":%ld},"
    "\"setup\":%s,\"ap\":\"%s\",\"ap_info\":{\"why\":%u,\"clients\":%u,\"closes_s\":%ld,\"opens_s\":%ld},"
    "\"clips\":{\"ready\":%s,\"busy\":%s,\"rec_s\":%.1f,\"n\":%u,\"free_kb\":%lu,\"rec\":%lu},"
    "\"ble\":%s,\"ble_want\":%s,\"ble_linked\":%s,\"usb_stream\":%s,\"skip_s\":%.1f,"
    "\"sd\":{\"ok\":%s,\"on\":%s,\"fitted\":%s,\"free_mb\":%lu,\"total_mb\":%lu}}",
    deviceId(), name, FW_VERSION, (unsigned long)(millis() / 1000), (unsigned)(healthOk(M_BATT) ? G.battMv : 0),   // ohne brauchbare Messung: 0
    tf(G.vbus || G.usbHost), tf(G.vbus), tf(G.usbHost),
    tf(G.recording), (unsigned long)G.sessionId, file, audioLevelDbfs(),
    tf(G.calibrated), tf(S.calEnable), tf(G.recording && audioCalibrationArmed()),
    src, (int)G.calOffset, G.calTrimDb[0], G.calTrimDb[1], G.calTrimDb[2], G.calTrimDb[3], G.calTilt, G.noiseDbfs, cw, (unsigned long)G.calRejects,
    micsGood, micsAlive, NUM_CH,
    tf(G.cloud), tf(S.wsEnable), url,
    tf(S.wifiOn), tf(wl.up), ssid, saved, tf(!wl.up && G.wifiSearching), (int)wl.ap.rssi, wl.ap.ip, hostName(),
    (unsigned)wl.ap.channel, wl.ap.bssid, wl.ap.gw, wl.up ? secsSince(wl.upMs) : -1L, (unsigned)wl.tries, (unsigned)wl.reason, rj,
    wl.wasDown ? secsSince(wl.downMs) : -1L,
    tf(G.apUp), deviceId(), (unsigned)G.apWhy, (unsigned)G.apClients, (long)G.apClosesS, (long)G.apOpensS,
    tf(ci.ready), tf(ci.busy), ci.recMs / 1000.0f, (unsigned)ci.count, (unsigned long)ci.freeKb, (unsigned long)ci.recId,
    tf(G.bleState == 1), tf(bleWanted()), tf(G.bleLinked), tf(G.usbStream), skipSecs(),
    tf(G.sdOk), tf(S.sdEnable), tf(SD_ENABLE), (unsigned long)storageFreeMb(), (unsigned long)storageTotalMb());
}

size_t apiInfo(char* out, size_t len) {
  char name[100]; jstr(name, sizeof(name), S.name);
  return snprintf(out, len,
    "{\"device\":\"%s\",\"name\":%s,\"fw\":\"%s\",\"host\":\"%s.local\",\"ap_ssid\":\"%s\",\"setup_code\":\"%s\","
    "\"ap_ip\":\"192.168.4.1\",\"channels\":%d,\"rate\":%d,\"mic_angles\":[45,135,225,315],\"mic_radius_mm\":%d,"
    "\"elf\":\"%s\",\"safe\":%s}",
    deviceId(), name, FW_VERSION, hostName(), deviceId(), setupCodeShown(), NUM_CH, SAMPLE_RATE,
    (int)lroundf(MIC_RADIUS_M * 1000), healthFirmwareId(), tf(healthSafeMode()));
}

// ---------------- Einstellungen ----------------
// Web und USB ändern die Einstellungen in verschiedenen Tasks. Ohne Sperre teilten sie sich die Sicherungskopie:
// scheiterte eine Änderung der einen Seite, rollte sie die gleichzeitige der anderen mit zurück (Review-Punkt 8).
static Settings backup;
static SemaphoreHandle_t setMx = nullptr;
static TaskHandle_t setHolder = nullptr;        // wer gerade ändert; nur der liest/schreibt backup
static volatile bool setLocked = false;         // (der Halter darf nullptr sein: setup / Haupt-Thread im Test)
static const uint32_t SET_WAIT_MS = 2000;

void apiBegin() { if (!setMx) setMx = xSemaphoreCreateMutex(); }

static bool settingsLock() {
  TaskHandle_t me = xTaskGetCurrentTaskHandle();
  if (setLocked && setHolder == me) return true;       // schon gesperrt (weitere Werte derselben Änderung)
  if (setMx && xSemaphoreTake(setMx, pdMS_TO_TICKS(SET_WAIT_MS)) != pdTRUE) return false;
  setHolder = me; setLocked = true;
  backup = S;
  return true;
}

static void settingsUnlock() {
  setLocked = false; setHolder = nullptr;
  if (setMx) xSemaphoreGive(setMx);
}

bool apiSetOne(const char* key, const char* value, bool* restart) {
  if (!settingsLock()) return false;
  return settingsSet(key, value, restart);
}

size_t apiFinishSettings(bool ok, bool restart, const char* badKey, char* out, size_t len) {
  if (!setLocked || setHolder != xTaskGetCurrentTaskHandle()) {   // nichts gesetzt – oder die Sperre kam nicht
    if (ok) return snprintf(out, len, "{\"ok\":true,\"restart\":false}");
    return snprintf(out, len, "{\"ok\":false,\"error\":\"Einstellungen werden gerade woanders geändert – nochmal versuchen\"}");
  }
  if (!ok) {
    S = backup;                                  // nichts halb übernehmen
    settingsUnlock();
    char k[60]; jstr(k, sizeof(k), badKey ? badKey : "");
    return snprintf(out, len, "{\"ok\":false,\"error\":\"Ungültiger Wert\",\"key\":%s}", k);
  }
  // Alles wirkt sofort, ohne Neustart (nur Bluetooth an/aus braucht einen): WLAN, Server und Zeitzone
  // übernimmt der WLAN-Task, die LEDs und das Schlafen lesen S laufend.
  uint8_t net = 0;
  if (strcmp(backup.wifiSsid, S.wifiSsid) || strcmp(backup.wifiPass, S.wifiPass) || backup.wifiOn != S.wifiOn) net |= NET_WIFI;
  if (backup.wsEnable != S.wsEnable || strcmp(backup.wsUrl, S.wsUrl) || strcmp(backup.wsToken, S.wsToken)) net |= NET_SERVER;
  if (strcmp(backup.tz, S.tz)) net |= NET_TZ;
  settingsSave();
  uint8_t tap = S.tap;
  settingsUnlock();                              // gespeichert: der Rest liest S nur
  imuSetTapThreshold(tap);
  if (net) wsLinkReconfigure(net);
  if (restart) requestRestart("Einstellungen");
  return snprintf(out, len, "{\"ok\":true,\"restart\":%s}", tf(restart));
}

void urlDecode(char* s) {
  char* o = s;
  for (char* p = s; *p; p++) {
    if (*p == '+') *o++ = ' ';
    else if (*p == '%' && isxdigit((unsigned char)p[1]) && isxdigit((unsigned char)p[2])) {
      char h[3] = {p[1], p[2], 0};
      *o++ = (char)strtol(h, nullptr, 16);
      p += 2;
    } else *o++ = *p;
  }
  *o = 0;
}

// JSON-Text ab p (auf dem Anführungszeichen) lesen; Escapes werden nur übersprungen, nicht übersetzt (Befehle sind
// ASCII ohne Escapes). Liefert die Stelle nach dem schließenden Anführungszeichen, nullptr = kaputt.
static const char* wsStr(const char* p, const char* e, char* out, size_t outLen) {
  size_t n = 0; bool fits = true;
  for (p++; p < e; p++) {
    if (*p == '\\') { if (++p >= e) return nullptr; fits = false; continue; }
    if (*p == '"') { if (out && outLen) out[fits && n < outLen ? n : 0] = 0; return p + 1; }
    if (out && fits) { if (n + 1 < outLen) out[n++] = *p; else fits = false; }
  }
  return nullptr;
}

bool wsCommand(const char* msg, size_t len, char* out, size_t outLen) {
  if (!msg || !out || outLen < 2) return false;
  out[0] = 0;
  const char* p = msg; const char* e = msg + len;
  auto ws = [&]() { while (p < e && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++; };
  ws();
  if (p < e && *p == '"') {                                   // ganze Nachricht ist ein JSON-Text
    p = wsStr(p, e, out, outLen); if (!p) { out[0] = 0; return false; }
    ws(); if (p != e) { out[0] = 0; return false; }
    return out[0] != 0;
  }
  if (p >= e || *p != '{') return false;
  char type[24] = "";
  int depth = 0; bool wantKey = true;
  while (p < e) {
    char c = *p;
    if (c == '"') {
      if (depth == 1 && wantKey) {                            // Schlüssel auf oberster Ebene
        char key[8];
        p = wsStr(p, e, key, sizeof(key)); if (!p) break;
        ws(); if (p >= e || *p != ':') break;
        p++; ws();
        bool isCmd = !strcmp(key, "cmd"), isType = !strcmp(key, "type");
        if ((isCmd || isType) && p < e && *p == '"') {
          char v[24];
          p = wsStr(p, e, v, sizeof(v)); if (!p) break;
          if (isCmd) { strncpy(out, v, outLen - 1); out[outLen - 1] = 0; return out[0] != 0; }
          strncpy(type, v, sizeof(type) - 1); type[sizeof(type) - 1] = 0;
        }
        wantKey = false;
        continue;
      }
      p = wsStr(p, e, nullptr, 0); if (!p) break;            // Wert oder tiefer liegender Text
      continue;
    }
    if (c == '{' || c == '[') depth++;
    else if (c == '}' || c == ']') { if (--depth == 0) break; }
    else if (c == ',' && depth == 1) wantKey = true;
    p++;
  }
  if (type[0]) { strncpy(out, type, outLen - 1); out[outLen - 1] = 0; return true; }
  return false;
}

size_t apiApplySettings(const char* enc, char* out, size_t len) {
  const size_t cap = 1024;
  char* buf = (char*)bigAlloc(cap);                       // kurz, im PSRAM
  if (!buf) return snprintf(out, len, "{\"ok\":false,\"error\":\"kein Speicher\"}");
  strncpy(buf, enc, cap - 1); buf[cap - 1] = 0;
  bool restart = false, ok = true;
  const char* bad = nullptr;
  char* save = nullptr;
  for (char* tok = strtok_r(buf, "&", &save); tok; tok = strtok_r(nullptr, "&", &save)) {
    char* eq = strchr(tok, '=');
    if (!eq) continue;
    *eq = 0;
    urlDecode(tok); urlDecode(eq + 1);
    if (!apiSetOne(tok, eq + 1, &restart)) { ok = false; bad = tok; break; }
  }
  size_t n = apiFinishSettings(ok, restart, bad, out, len);   // bad zeigt in buf: erst danach freigeben
  free(buf);
  return n;
}

// ---------------- Befehle ----------------
size_t apiCommand(const char* c, char* out, size_t len) {
  noteActivity();
  const char* msg = nullptr;
  if      (!strcmp(c, "rec_on"))     { requestRecording(true, "web");  msg = "Aufnahme startet"; }
  else if (!strcmp(c, "rec_off"))    { requestRecording(false, "web"); msg = "Aufnahme endet"; }
  else if (!strcmp(c, "recal"))      { requestRecalibration("web");    msg = "Bitte einmal mittig über dem Gerät klatschen"; }
  else if (!strcmp(c, "forget_cal")) { calibForget(); requestRecalibration("web"); msg = "Gespeicherte Kalibrierung gelöscht"; }
  else if (!strcmp(c, "identify"))   { ledsFlash(255, 255, 255, 6);    msg = "LEDs blinken"; }
  else if (!strcmp(c, "ledtest"))    { ledsTest(); msg = "LED-Test: jede LED rot, grün, blau, dann die Board-LED"; }
  else if (!strcmp(c, "sleep"))      { requestSleep("web");            msg = "Gerät schläft gleich"; }
  else if (!strcmp(c, "restart"))    { requestRestart("web");          msg = "Neustart"; }
  else if (!strcmp(c, "setup_on"))   { requestSetupMode(true, "web");  msg = "Einrichtungs-WLAN geöffnet"; }
  else if (!strcmp(c, "setup_off"))  { requestSetupMode(false, "web"); msg = "Einrichtungs-WLAN geschlossen"; }
  else if (!strcmp(c, "bootloader")) { requestBootloader("web");     msg = "Flash-Modus: Gerät neu verbinden und installieren"; }
  else if (!strcmp(c, "guard_clear")) { healthClear(); requestRestart("Startwächter zurückgesetzt"); msg = "Gesperrte Bauteile freigegeben, Neustart"; }
  else if (!strcmp(c, "factory"))    { settingsFactoryReset(); requestRestart("Werkseinstellungen"); msg = "Werkseinstellungen, Neustart"; }
  else if (!strcmp(c, "clip_start") || !strcmp(c, "clip_last")) {      // Kurzaufnahme: ab jetzt / die letzten Sekunden
    ClipStart r = clipsStart(!strcmp(c, "clip_last") ? CLIP_BACK_S : 0);
    if (r != ClipStart::Ok) { char e[80]; jstr(e, sizeof(e), clipStartText(r)); return snprintf(out, len, "{\"ok\":false,\"error\":%s}", e); }
    msg = !strcmp(c, "clip_last") ? "Die letzten Sekunden werden gesichert" : "Kurzaufnahme läuft";
  }
  else if (!strcmp(c, "clip_stop"))  { clipsStop(); msg = "Kurzaufnahme endet"; }
  if (!msg) return snprintf(out, len, "{\"ok\":false,\"error\":\"Unbekannter Befehl\"}");
  char m[120]; jstr(m, sizeof(m), msg);
  return snprintf(out, len, "{\"ok\":true,\"msg\":%s}", m);
}

// Pegel je Mic aus dem letzten Messfenster (~250 ms) – klein genug für 4 Abfragen pro Sekunde, auch über die COM-Buchse
size_t apiLevels(char* out, size_t len) {
  AudioDiag d;
  if (!audioDiag(&d)) return snprintf(out, len, "{\"ok\":false,\"seq\":0,\"mics\":[]}");
  size_t n = snprintf(out, len, "{\"ok\":true,\"seq\":%lu,\"level\":%.1f,\"mics\":[", (unsigned long)d.seq, audioLevelDbfs());
  for (int c = 0; c < NUM_CH && n < len; c++)
    n += snprintf(out + n, len - n, "%s{\"rms\":%.1f,\"peak\":%.1f,\"clip\":%lu}", c ? "," : "", d.rmsDb[c], d.peakDb[c], (unsigned long)d.clips[c]);
  if (n < len) {
    if (d.doaValid) n += snprintf(out + n, len - n, "],\"dir\":{\"deg\":%.0f,\"conf\":%.2f}}", d.doaDeg, d.doaConf);
    else n += snprintf(out + n, len - n, "],\"dir\":null}");
  }
  return n < len ? n : len - 1;
}

size_t apiScan(char* out, size_t len) {
  // Ohne laufendes WLAN nicht scannen: scanNetworks() würde den Funk starten (gesperrt / Sicherheitsmodus)
  if (!healthOk(M_WIFI)) return snprintf(out, len, "{\"ok\":false,\"error\":\"WLAN %s\"}", healthStateName(healthState(M_WIFI)));
  int n = WiFi.scanNetworks(false, false);
  size_t o = snprintf(out, len, "[");
  int shown = 0;
  for (int i = 0; i < n && shown < 20 && o < len - 120; i++) {
    String ss = WiFi.SSID(i);
    if (!ss.length()) continue;
    bool dup = false;                                  // gleiche SSID nur einmal (stärkster zuerst)
    for (int j = 0; j < i; j++) if (WiFi.SSID(j) == ss) { dup = true; break; }
    if (dup) continue;
    char js[80]; jstr(js, sizeof(js), ss.c_str());
    o += snprintf(out + o, len - o, "%s{\"ssid\":%s,\"rssi\":%d,\"open\":%s}", shown ? "," : "", js,
                  (int)WiFi.RSSI(i), tf(WiFi.encryptionType(i) == WIFI_AUTH_OPEN));
    shown++;
  }
  WiFi.scanDelete();
  o += snprintf(out + o, len - o, "]");
  return o;
}


// =====================================================================
//  Selbsttest / Diagnose
// =====================================================================
static const char* resetName() { HealthInfo h; healthInfo(&h); return h.lastReset; }

// ADC nur anfassen, wenn die Akkumessung gestartet wurde (gesperrt: hing oder stürzte dort ab)
static bool adcUsable() {
  ModState b = healthState(M_BATT);
  return b == ModState::Ok || b == ModState::Missing || b == ModState::Failed;
}

static const int   micBus[NUM_CH]  = MIC_BUS;
static const int   micSlot[NUM_CH] = MIC_SLOT;
static const float micAng[NUM_CH]  = MIC_ANGLES_DEG;
static float micAngleDeg(int c) { return micAng[c]; }
static const char* const SIDE[2] = {"L/R an GND", "L/R an 3V3"};
static const int DATA_PIN[2] = {PIN_I2S0_SD, PIN_I2S1_SD};

struct DiagView {
  AudioDiag a; bool have; uint32_t age;
  bool busOk[2];
  const char* state[NUM_CH];
  char hints[8][170]; int nh;
};

static void hint(DiagView& v, const char* fmt, ...) {
  if (v.nh >= 8) return;
  va_list ap; va_start(ap, fmt); vsnprintf(v.hints[v.nh++], sizeof(v.hints[0]), fmt, ap); va_end(ap);
}

// liefert dieses Mic überhaupt Ton? (auch wenn er auffällig ist: zu leise, übersteuert …)
static bool micDelivers(const char* st) {
  return strcmp(st, "aus") && strcmp(st, "keine Daten") && strcmp(st, "kein Takt") && strcmp(st, "stumm") && strcmp(st, "klemmt");
}

// WLAN in einem Satz: verbunden / sucht / Einrichtungs-WLAN
static const char* wifiText(char* b, size_t n) {
  const char* ap = G.apUp ? (G.apClients ? " · Einrichtungs-WLAN offen, jemand drin" : " · Einrichtungs-WLAN offen") : "";
  if (G.wifiUp) snprintf(b, n, "verbunden mit „%s“%s", S.wifiSsid, ap);
  else if (wifiConfigured() && !S.wifiOn && (healthOk(M_WIFI) || healthState(M_WIFI) == ModState::Off))
    snprintf(b, n, "„Mit WLAN verbinden“ aus%s", ap);   // Funk vielleicht nie gestartet: kein Fehler
  else if (!healthOk(M_WIFI)) snprintf(b, n, "%s", healthStateName(healthState(M_WIFI)));
  else if (G.wifiSearching) snprintf(b, n, "sucht „%s“%s", S.wifiSsid, ap);
  else snprintf(b, n, "%s", !G.apUp ? "aus" : G.apClients ? "Einrichtungs-WLAN offen, jemand drin" : "Einrichtungs-WLAN offen");
  return b;
}

// Zustand eines Mics aus dem letzten Messfenster – dieselben Regeln für Diagnose und Status
static const char* micState(const AudioDiag& a, bool fresh, const bool busOk[2], int c) {
  if (!a.running)              return "aus";
  if (!fresh)                  return "keine Daten";
  if (!busOk[micBus[c]])       return "kein Takt";
  if (a.stuck[c])              return a.zeroFrac[c] > 0.99f ? "stumm" : "klemmt";
  if (a.rmsDb[c] > -6.0f)      return "unplausibel";   // Vollaussteuerung ohne Ton: Datenleitung offen
  if (a.clips[c] > 0)          return "übersteuert";
  if (a.rmsDb[c] < -88.0f)     return "sehr leise";
  return "ok";
}

// Für den Status: wie viele Mics sind ok, wie viele liefern überhaupt Ton (-1 = Audio läuft nicht / noch keine Messung)
static void micCount(int* good, int* alive) {
  AudioDiag a; bool have = audioDiag(&a);
  bool fresh = have && millis() - a.ms < 1500, bus[2];
  *good = *alive = -1;
  if (!a.running || !fresh || !healthOk(M_AUDIO)) return;
  for (int b = 0; b < 2; b++) bus[b] = a.winFails[b] == 0;
  *good = *alive = 0;
  for (int c = 0; c < NUM_CH; c++) {
    const char* st = micState(a, true, bus, c);
    if (!strcmp(st, "ok")) (*good)++;
    if (micDelivers(st)) (*alive)++;
  }
}

static void diagEvaluate(DiagView& v, bool imuOk, uint8_t imuId, const uint8_t* i2c, int ni2c, bool scanned) {
  v.have = audioDiag(&v.a);
  v.age = v.have ? millis() - v.a.ms : 0;
  v.nh = 0;
  bool fresh = v.have && v.age < 1500;
  for (int b = 0; b < 2; b++) v.busOk[b] = fresh && v.a.winFails[b] == 0;
  for (int c = 0; c < NUM_CH; c++) v.state[c] = micState(v.a, fresh, v.busOk, c);
  // Hinweise
  HealthInfo g; healthInfo(&g);
  if (g.safe) hint(v, "Sicherheitsmodus nach %u Abstürzen: nur USB, Einstellungen und Diagnose laufen. Ursache in der Konsole suchen, dann „Gesperrte Bauteile freigeben“.", (unsigned)g.crashes);
  else if (g.blocked) {
    char a[120]; healthModList(g.blocked, a, sizeof(a));
    hint(v, "Übersprungen, weil der letzte Start dabei abstürzte: %s. Nach dem Beheben „Gesperrte Bauteile freigeben“.", a);
  }
  if (healthState(M_AUDIO) != ModState::Ok && healthState(M_AUDIO) != ModState::Blocked && !g.safe)
    hint(v, "Mikrofone (I2S) starten nicht: %s.", healthNote(M_AUDIO)[0] ? healthNote(M_AUDIO) : healthStateName(healthState(M_AUDIO)));
  else if (!v.a.running && healthOk(M_AUDIO)) hint(v, "Audio ist aus (Gerät schläft gleich).");
  else if (!fresh) hint(v, "Von I2S0 kommen keine Daten: Takt GPIO%d/%d und die Versorgung der Mics prüfen.", PIN_I2S0_SCK, PIN_I2S0_WS);
  if (fresh && !v.busOk[1])
    hint(v, "Mic 2 und 4 bekommen keinen Takt: Drahtbrücken GPIO%d↔GPIO%d und GPIO%d↔GPIO%d prüfen.",
         PIN_I2S0_SCK, PIN_I2S1_SCK_IN, PIN_I2S0_WS, PIN_I2S1_WS_IN);
  for (int b = 0; b < 2 && fresh; b++) {
    if (!v.busOk[b]) continue;
    int m[2], k = 0;
    for (int c = 0; c < NUM_CH; c++) if (micBus[c] == b) m[k++] = c;
    if (k < 2) continue;
    bool s0 = !strcmp(v.state[m[0]], "stumm"), s1 = !strcmp(v.state[m[1]], "stumm");
    if (s0 && s1)
      hint(v, "Mic %d und %d (Daten an GPIO%d) liefern nur Nullen: Datenleitung, 3V3/GND der beiden Mics prüfen.",
           m[0] + 1, m[1] + 1, DATA_PIN[b]);
    else for (int j = 0; j < 2; j++) if (j ? s1 : s0) {
      int x = m[j], y = m[1 - j];
      hint(v, "Mic %d liefert nur Nullen, Mic %d am selben Datenpin GPIO%d läuft: Bei Mic %d muss %s – sonst sprechen beide auf derselben Seite.",
           x + 1, y + 1, DATA_PIN[b], x + 1, SIDE[micSlot[x]]);
    }
  }
  for (int c = 0; c < NUM_CH && fresh; c++) {
    if (!strcmp(v.state[c], "klemmt"))      hint(v, "Mic %d: der Wert ändert sich nicht – Takt (SCK/WS) am Mic prüfen.", c + 1);
    if (!strcmp(v.state[c], "unplausibel")) hint(v, "Mic %d: Vollaussteuerung ohne Ton – Datenleitung offen oder Wackelkontakt?", c + 1);
    if (!strcmp(v.state[c], "sehr leise"))  hint(v, "Mic %d ist leiser als sein eigenes Rauschen – Schallloch frei? Lötstellen?", c + 1);
  }
  static const uint8_t PA[6] = {0, 0, 0, 1, 1, 2}, PB[6] = {1, 2, 3, 2, 3, 3};
  for (int k = 0; k < 6 && fresh; k++)
    if (v.a.corr[k] > 0.98f && v.a.rmsDb[PA[k]] > -80 && v.a.rmsDb[PB[k]] > -80 &&
        !strcmp(v.state[PA[k]], "ok") && !strcmp(v.state[PB[k]], "ok"))
      hint(v, "Mic %d und %d liefern fast dasselbe Signal – L/R-Pins prüfen.", PA[k] + 1, PB[k] + 1);
  if (v.a.running && (v.a.overruns[0] || v.a.overruns[1]))
    hint(v, "Audio: %lu Blöcke à 20 ms verloren (Audio-Task kam nicht hinterher). Öfter? I2S_DMA_BLOCKS in config.h erhöhen.",
         (unsigned long)(v.a.overruns[0] > v.a.overruns[1] ? v.a.overruns[0] : v.a.overruns[1]));
  {                                                    // ein Ausgang kam nicht hinterher: seine Aufnahme hat Lücken
    static const char* const NM[AR_COUNT] = {"SD-Karte", "Server", "USB", "Bluetooth", "Gerät"};
    char t[140]; size_t k = 0; t[0] = 0;
    for (int r = 0; r < AR_COUNT; r++) {
      uint32_t f = G.audioSkip[r];
      if (f && k < sizeof(t)) {
        int w = snprintf(t + k, sizeof(t) - k, "%s%s %.0f s", k ? ", " : "", NM[r], f / (float)SAMPLE_RATE + 0.49f);
        if (w > 0) k += (size_t)w;
      }
    }
    if (k) hint(v, "Lücken in der Aufnahme – übersprungen: %s. Dieser Ausgang kam nicht hinterher (WLAN weg, Karte zu langsam?).", t);
  }
  if (healthState(M_BLE) == ModState::Failed) hint(v, "Bluetooth ließ sich nicht starten – das Gerät läuft ohne BLE. Unter Einstellungen abschalten, wenn du es nicht brauchst.");
  if (healthState(M_WIFI) == ModState::Failed) hint(v, "WLAN: %s – das Gerät läuft ohne WLAN.", healthNote(M_WIFI));
  {
    WifiLink wl = wifiLinkCopy();
    if (!wl.up && wl.tries >= 3 && wl.reason && S.wifiSsid[0]) {
      char t[60];
      hint(v, "WLAN „%s“: %s – %u Versuche", S.wifiSsid, wifiReasonText(wl.reason, t, sizeof(t)), (unsigned)wl.tries);
    }
  }
  {
    uint32_t freeKb = ESP.getFreeHeap() >> 10;            // interner Arbeitsspeicher (WLAN, Bluetooth, Verbindungen)
    if (freeKb < LOW_HEAP_KB)
      hint(v, "Nur %lu kB Arbeitsspeicher frei%s – WLAN-Verbindungen können abbrechen.", (unsigned long)freeKb,
           healthOk(M_BLE) ? ": Bluetooth belegt fast alles. Unter Einstellungen ausschalten, wenn du es nicht brauchst" : "");
  }
  if (healthState(M_BATT) == ModState::Missing && !strcmp(healthNote(M_BATT), "Messleitung GPIO1 offen"))
    hint(v, "Akkumessung: GPIO1 hängt offen (Teiler R4/R5 fehlt?) – das Gerät schaltet deshalb nie wegen leerem Akku ab.");
  if (healthState(M_BATT) == ModState::Failed) hint(v, "Akkumessung %s – das Gerät schaltet deshalb nie wegen leerem Akku ab.", healthNote(M_BATT));
  TouchView tv; touchView(&tv);
  if (tv.running && tv.on && tv.seen && !tv.canWake)
    hint(v, "Touchfläche hat %d-mal ohne Finger geweckt und weckt deshalb nicht mehr – einmal berühren schaltet es wieder ein. Öfter? Schwelle erhöhen.", TOUCH_FALSE_WAKES);
  if (tv.lastStuckMs && millis() - tv.lastStuckMs < 600000UL)
    hint(v, "Touchfläche war über 20 s dauernd „berührt“ (Wasser, Metall auf dem Deckel?) – Ruhewert neu gesetzt.");
  if (healthState(M_BOOT) == ModState::Failed) hint(v, "BOOT-Taste (GPIO0) %s.", healthNote(M_BOOT));
  if (!isnan(G.chipTempC) && G.chipTempC >= TEMP_WARN_C)
    hint(v, "Chip sehr warm (%.0f °C): Sonne, Heizung, Laden im geschlossenen Gehäuse?", G.chipTempC);
  if (!imuOk && imuBusUp()) {
    bool at69 = false;
    for (int i = 0; i < ni2c; i++) if (i2c[i] == 0x69) at69 = true;
    if (at69) hint(v, "BMI160 antwortet auf 0x69: SAO an GND legen (Firmware erwartet 0x68).");
    else hint(v, "BMI160 nicht gefunden (ID 0x%02X): SDA GPIO%d, SCL GPIO%d, 3V3, GND prüfen%s.", imuId, PIN_I2C_SDA, PIN_I2C_SCL,
              scanned && ni2c == 0 ? " – am I2C-Bus antwortet gar nichts" : "");
  }
}

// Zustand eines Bauteils für die Anzeige. Mikrofone: Der laufende I2S-Bus allein heißt nicht „ok“ –
// es zählt, ob die Mics auch Ton liefern.
static void modView(Mod m, const DiagView& v, const char** state, const char** note, char* buf, size_t len) {
  *state = healthStateName(healthState(m));
  *note = healthNote(m);
  if (m != M_AUDIO || !healthOk(M_AUDIO) || !v.a.running) return;
  int alive = 0, good = 0;
  for (int c = 0; c < NUM_CH; c++) {
    if (!strcmp(v.state[c], "ok")) good++;
    if (micDelivers(v.state[c])) alive++;
  }
  *state = good == NUM_CH ? "ok" : alive == 0 ? "fehlt" : "teilweise";
  if (alive == 0) snprintf(buf, len, "kein Mikrofon liefert Daten");
  else snprintf(buf, len, "%d von %d ok", good, NUM_CH);
  *note = buf;
}

// Speicher für die Diagnose: größter zusammenhängender freier Block im internen Speicher (WLAN braucht Blöcke von
// einigen kB) und je Task der kleinste freie Stack-Rest seit dem Start – zeigt, wo sich noch Speicher holen lässt.
static uint32_t heapBlockKb() { return (uint32_t)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) >> 10); }
struct StackInfo { const char* task; uint32_t size; };
static const StackInfo STACKS[] = {{"loopTask", STACK_LOOP}, {"capture", STACK_CAPTURE}, {"net", STACK_NET}, {"web", STACK_WEB},
                                   {"usb", STACK_USB}, {"leds", STACK_LEDS}, {"calib", STACK_CALIB}, {"ble", STACK_BLE},
                                   {"storage", STACK_STORAGE}, {"clips", STACK_CLIPS}};
static bool stackFree(const StackInfo& s, uint32_t* freeBytes) {    // false: Task läuft nicht
  TaskHandle_t h = xTaskGetHandle(s.task);
  if (!h) return false;
  *freeBytes = (uint32_t)uxTaskGetStackHighWaterMark(h);           // ESP-IDF: in Bytes
  return true;
}

size_t apiDiag(char* out, size_t len, bool full) {
  uint8_t id; float acc[3]; bool intPin;
  bool imuOk = imuProbe(&id, acc, &intPin);
  uint8_t i2c[16]; int ni2c = full ? i2cScan(i2c, 16) : 0;
  DiagView* vp = (DiagView*)bigAlloc(sizeof(DiagView));   // Web und USB können gleichzeitig fragen (PSRAM)
  if (!vp) return snprintf(out, len, "{\"ok\":false,\"error\":\"kein Speicher\"}");
  DiagView& v = *vp;
  diagEvaluate(v, imuOk, id, i2c, ni2c, full);

  size_t n = 0;
  auto add = [&](const char* fmt, ...) {
    if (n >= len) return;
    va_list ap; va_start(ap, fmt); int w = vsnprintf(out + n, len - n, fmt, ap); va_end(ap);
    if (w > 0) n += (size_t)w;
  };
  add("{\"ok\":true,\"fw\":\"%s\",\"elf\":\"%s\",\"uptime\":%lu,\"reset\":\"%s\",", FW_VERSION, healthFirmwareId(),
      (unsigned long)(millis() / 1000), resetName());
  {
    HealthInfo g; healthInfo(&g);
    char a[120], b[120]; healthModList(g.blocked, a, sizeof(a)); healthModList(g.lastCrashMods, b, sizeof(b));
    char ja[140], jb[140]; jstr(ja, sizeof(ja), a); jstr(jb, sizeof(jb), b);
    add("\"guard\":{\"safe\":%s,\"crashes\":%u,\"blocked\":%s,\"last_crash_during\":%s,\"last_was_crash\":%s,\"boots\":%lu},",
        tf(g.safe), (unsigned)g.crashes, ja, jb, tf(g.lastWasCrash), (unsigned long)g.boots);
    add("\"modules\":[");
    for (int m = 0; m < M_COUNT; m++) {
      const char* state; const char* note; char sum[56];
      modView((Mod)m, v, &state, &note, sum, sizeof(sum));
      char jn[80], jo[80]; jstr(jn, sizeof(jn), healthName((Mod)m)); jstr(jo, sizeof(jo), note);
      add("%s{\"key\":\"%s\",\"name\":%s,\"state\":\"%s\",\"note\":%s}", m ? "," : "", healthKey((Mod)m), jn, state, jo);
    }
    add("],");
  }
  add("\"audio\":{\"running\":%s,\"age_ms\":%lu,\"rate\":%d,\"bus\":[", tf(v.a.running), (unsigned long)v.age, SAMPLE_RATE);
  for (int b = 0; b < 2; b++)
    add("%s{\"ok\":%s,\"reads\":%lu,\"fails\":%lu,\"overruns\":%lu,\"sd_pin\":%d}", b ? "," : "", tf(v.busOk[b]),
        (unsigned long)v.a.reads[b], (unsigned long)v.a.fails[b], (unsigned long)v.a.overruns[b], DATA_PIN[b]);
  add("],\"mics\":[");
  for (int c = 0; c < NUM_CH; c++) {
    char st[40]; jstr(st, sizeof(st), v.state[c]);
    add("%s{\"n\":%d,\"angle\":%d,\"bus\":%d,\"side\":\"%s\",\"state\":%s,\"rms\":%.1f,\"peak\":%.1f,\"dc\":%.0f,\"zero\":%.2f,\"clip\":%lu}",
        c ? "," : "", c + 1, (int)micAngleDeg(c), micBus[c], micSlot[c] ? "R" : "L", st,
        v.a.rmsDb[c], v.a.peakDb[c], v.a.dc[c], v.a.zeroFrac[c], (unsigned long)v.a.clips[c]);
  }
  add("],\"corr\":[%.2f,%.2f,%.2f,%.2f,%.2f,%.2f]},", v.a.corr[0], v.a.corr[1], v.a.corr[2], v.a.corr[3], v.a.corr[4], v.a.corr[5]);
  add("\"imu\":{\"found\":%s,\"bus\":%s,\"id\":\"0x%02X\",\"acc\":[%.2f,%.2f,%.2f],\"int\":%d,\"upside_down\":%s},",
      tf(imuOk), tf(imuBusUp()), id, acc[0], acc[1], acc[2], intPin ? 1 : 0, tf(imuOk && imuUpsideDown()));
  if (full) {
    add("\"i2c\":[");
    for (int i = 0; i < ni2c; i++) add("%s\"0x%02X\"", i ? "," : "", i2c[i]);
    add("],");
  }
  int tl, tc; bool lt = ledsTestState(&tl, &tc);
  static const char* const LN[] = {"LED 1 (ON, links)", "LED 2 (REC, Mitte)", "LED 3 (CLOUD, rechts)", "Board-LED"};
  static const char* const CN[] = {"rot", "grün", "blau"};
  add("\"led_test\":{\"active\":%s,\"led\":\"%s\",\"color\":\"%s\"},\"led_blue\":\"%s\",", tf(lt), lt ? LN[tl < 4 ? tl : 3] : "",
      lt ? CN[tc] : "", ledsBlueMode());
  uint16_t pin = adcUsable() ? powerAdcPinMv() : 0;
  add("\"power\":{\"batt_mv\":%u,\"adc_pin_mv\":%u,\"chg_pin\":%d,\"usb_host\":%s,\"bench\":%s},",
      (unsigned)G.battMv, (unsigned)pin, digitalRead(PIN_VBUS_DET), tf(G.usbHost), tf(S.bench));
  {
    TouchView tv; touchView(&tv);
    add("\"sensors\":{\"touch\":{\"running\":%s,\"on\":%s,\"pressed\":%s,\"seen\":%s,\"wake\":%s,\"raw\":%lu,\"base\":%lu,"
        "\"delta_pct\":%.1f,\"thr_pct\":%u,\"pin\":%d},\"boot\":{\"pressed\":%s,\"stuck\":%s},\"temp_c\":%s},",
        tf(tv.running), tf(tv.on), tf(tv.pressed), tf(tv.seen), tf(tv.canWake), (unsigned long)tv.raw, (unsigned long)tv.base,
        tv.deltaPct, (unsigned)S.touch, PIN_TOUCH, tf(bootPressed()), tf(bootStuck()),
        isnan(G.chipTempC) ? "null" : String(G.chipTempC, 1).c_str());
  }
  char wt[120], wj[160]; jstr(wj, sizeof(wj), wifiText(wt, sizeof(wt)));
  WifiLink wl = wifiLinkCopy();
  add("\"sys\":{\"chip\":\"%s\",\"rev\":%d,\"mhz\":%lu,\"flash_mb\":%lu,\"psram_kb\":%lu,\"psram_free_kb\":%lu,\"heap_free_kb\":%lu,\"heap_min_kb\":%lu,"
      "\"heap_block_kb\":%lu,\"wifi\":%s,\"ap\":%s,\"ap_clients\":%u,\"rssi\":%d,\"ble\":%s},",
      ESP.getChipModel(), (int)ESP.getChipRevision(), (unsigned long)ESP.getCpuFreqMHz(), (unsigned long)(ESP.getFlashChipSize() >> 20),
      (unsigned long)(ESP.getPsramSize() >> 10), (unsigned long)(ESP.getFreePsram() >> 10),
      (unsigned long)(ESP.getFreeHeap() >> 10), (unsigned long)(ESP.getMinFreeHeap() >> 10), (unsigned long)heapBlockKb(),
      wj, tf(G.apUp), (unsigned)G.apClients,
      wl.up ? (int)wl.ap.rssi : 0,
      healthState(M_BLE) == ModState::Ok ? "\"an\"" : healthState(M_BLE) == ModState::Failed ? "\"Start fehlgeschlagen\"" :
      healthState(M_BLE) == ModState::Blocked ? "\"gesperrt\"" : "\"aus\"");
  add("\"skips\":{\"sd\":%.1f,\"ws\":%.1f,\"usb\":%.1f,\"ble\":%.1f,\"flash\":%.1f},",   // übersprungene Sekunden je Ausgang
      G.audioSkip[AR_SD] / (float)SAMPLE_RATE, G.audioSkip[AR_WS] / (float)SAMPLE_RATE, G.audioSkip[AR_USB] / (float)SAMPLE_RATE,
      G.audioSkip[AR_BLE] / (float)SAMPLE_RATE, G.audioSkip[AR_FLASH] / (float)SAMPLE_RATE);
  add("\"stacks\":[");
  {
    int k = 0;
    for (const StackInfo& st : STACKS) {
      uint32_t fr;
      if (stackFree(st, &fr)) add("%s{\"task\":\"%s\",\"size\":%lu,\"free\":%lu}", k++ ? "," : "", st.task, (unsigned long)st.size, (unsigned long)fr);
    }
  }
  add("],");
  add("\"hints\":[");
  for (int i = 0; i < v.nh; i++) { char h[220]; jstr(h, sizeof(h), v.hints[i]); add("%s%s", i ? "," : "", h); }
  add("]}");
  free(vp);
  return n;
}

size_t apiDiagText(char* out, size_t len) {
  char wt[120];
  uint8_t id; float acc[3]; bool intPin;
  bool imuOk = imuProbe(&id, acc, &intPin);
  uint8_t i2c[16]; int ni2c = i2cScan(i2c, 16);
  DiagView* vp = (DiagView*)bigAlloc(sizeof(DiagView));
  if (!vp) return snprintf(out, len, "# kein Speicher\n");
  DiagView& v = *vp;
  diagEvaluate(v, imuOk, id, i2c, ni2c, true);
  size_t n = 0;
  auto add = [&](const char* fmt, ...) {
    if (n >= len) return;
    va_list ap; va_start(ap, fmt); int w = vsnprintf(out + n, len - n, fmt, ap); va_end(ap);
    if (w > 0) n += (size_t)w;
  };
  add("# ---- MicArray Diagnose (Firmware %s / %s, läuft seit %lu s, Start: %s) ----\n", FW_VERSION, healthFirmwareId(),
      (unsigned long)(millis() / 1000), resetName());
  for (int m = 0; m < M_COUNT; m++) {
    const char* state; const char* note; char sum[56];
    modView((Mod)m, v, &state, &note, sum, sizeof(sum));
    const char* nm = healthName((Mod)m);
    int chars = 0; for (const char* p = nm; *p; p++) if ((*p & 0xC0) != 0x80) chars++;   // UTF-8: Zeichen, nicht Bytes
    add("# %s%*s %-9s %s\n", nm, chars < 21 ? 21 - chars : 0, "", state, note);
  }
  for (int b = 0; b < 2; b++)
    add("# I2S%d: %s  (%lu Blöcke, %lu Zeitüberschreitungen, %lu verloren)\n", b, v.busOk[b] ? "läuft" : "FEHLER",
        (unsigned long)v.a.reads[b], (unsigned long)v.a.fails[b], (unsigned long)v.a.overruns[b]);
  for (int c = 0; c < NUM_CH; c++)
    add("# Mic %d (%3d°, I2S%d %s, GPIO%d): %-12s Pegel %6.1f dBFS  Spitze %6.1f  DC %6.0f  Nullen %3.0f %%\n",
        c + 1, (int)micAngleDeg(c), micBus[c], micSlot[c] ? "R" : "L", DATA_PIN[micBus[c]], v.state[c],
        v.a.rmsDb[c], v.a.peakDb[c], v.a.dc[c], v.a.zeroFrac[c] * 100);
  add("# BMI160: %s (ID 0x%02X)  x %.2f  y %.2f  z %.2f g  INT1 %d\n", imuOk ? "gefunden" : imuBusUp() ? "FEHLT" : "nicht gestartet", id, acc[0], acc[1], acc[2], intPin ? 1 : 0);
  {
    TouchView tv; touchView(&tv);
    add("# Touchfläche (GPIO%d): %s  Wert %lu  Ruhewert %lu  Änderung %+.1f %% (Schwelle %u %%)%s\n", PIN_TOUCH,
        !tv.running ? "läuft nicht" : !tv.on ? "aus" : tv.pressed ? "BERÜHRT" : "frei", (unsigned long)tv.raw, (unsigned long)tv.base,
        tv.deltaPct, (unsigned)S.touch, tv.canWake ? "  weckt" : tv.seen ? "" : "  noch nie berührt");
    add("# BOOT-Taste: %s   Chip-Temperatur: %s\n", bootStuck() ? "klemmt" : bootPressed() ? "GEDRÜCKT" : "frei",
        isnan(G.chipTempC) ? "–" : (String(G.chipTempC, 0) + " °C").c_str());
  }
  add("# I2C:");
  if (!ni2c) add(" nichts");
  for (int i = 0; i < ni2c; i++) add(" 0x%02X", i2c[i]);
  add("\n# Akku %u mV (GPIO1 %u mV)  Ladegerät-Pin %d  Rechner an USB %d\n",
      (unsigned)G.battMv, (unsigned)(adcUsable() ? powerAdcPinMv() : 0), digitalRead(PIN_VBUS_DET), (int)G.usbHost);
  add("# %s rev %d, PSRAM %lu kB (%lu frei), WLAN %s, Bluetooth %s\n", ESP.getChipModel(), (int)ESP.getChipRevision(),
      (unsigned long)(ESP.getPsramSize() >> 10), (unsigned long)(ESP.getFreePsram() >> 10),
      wifiText(wt, sizeof(wt)), healthStateName(healthState(M_BLE)));
  add("# Arbeitsspeicher: %lu kB frei, größter Block %lu kB, Minimum seit dem Start %lu kB\n", (unsigned long)(ESP.getFreeHeap() >> 10),
      (unsigned long)heapBlockKb(), (unsigned long)(ESP.getMinFreeHeap() >> 10));
  add("# Stack frei (Minimum):");
  for (const StackInfo& st : STACKS) {
    uint32_t fr;
    if (stackFree(st, &fr)) add(" %s %lu/%lu", st.task, (unsigned long)fr, (unsigned long)st.size);
  }
  add(" Bytes\n");
  for (int i = 0; i < v.nh; i++) add("# Hinweis: %s\n", v.hints[i]);
  if (!v.nh) add("# Keine Auffälligkeiten.\n");
  add("# LED-Test: Befehl LEDTEST\n");
  free(vp);
  return n;
}
