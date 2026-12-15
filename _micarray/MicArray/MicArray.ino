// =====================================================================
//  MicArray – Firmware für das 4-Mikrofon-Array (ESP32-S3-DevKitC-1 N16R8), Gehäuse v4
//
//  • Doppeltipp oder Touchfläche (halten, bis die LEDs angehen) weckt das Gerät und startet die Aufnahme
//  • Einstecken von USB weckt das Gerät (Aufnahme per Doppeltipp, Touch, Web-Interface oder Befehl)
//  • Aufnahme: 4 Kanäle, 16 bit -> microSD (WAV) + WebSocket (WLAN) + BLE + USB
//  • LEDs: blau = WLAN (an: verbunden, blitzt alle 2 s: sucht, blinkt: Einrichtungs-WLAN offen)
//          rot pulsiert = Aufnahme · grün = Cloud
//  • x min Stille UND keine Bewegung -> Aufnahme beenden, Tiefschlaf
//  • Doppeltipp, Touchfläche oder BOOT-Taste kurz: Aufnahme an/aus · 3 s halten: Einrichtungs-WLAN
//  • Web-Interface: http://micarray-xxxx.local (Heimnetz) oder Einrichtungs-WLAN -> 192.168.4.1
//    Einrichtungs-WLAN: ohne eingetragenes WLAN immer, 5 min nach dem Einschalten, wenn das gespeicherte
//    WLAN 1 min nicht erreichbar ist, per USB-Befehl SETUP, Web, 3 s auf dem Kopf oder Touch/BOOT 3 s halten.
//    Ohne WLAN geht dieselbe Seite auch über USB (Web-Tool).
//
//  Hardware: config.h · Pins: pins.h · Anleitung: README.md
// =====================================================================
#include <Arduino.h>
#include <stdarg.h>
#include "config.h"
#include "pins.h"
#include "shared.h"
#include "audio.h"
#include "storage.h"
#include "leds.h"
#include "imu_bmi160.h"
#include "power.h"
#include "link_usb.h"
#include "link_ws.h"
#include "link_ble.h"
#include "calib.h"
#include "settings.h"
#include "api.h"
#include "web.h"
#include "health.h"
#include "sensors.h"
#include "clips.h"
#include "soc/rtc_cntl_reg.h"

SharedState G;

const char* deviceId() {             // z. B. "MicArray-3F2A" – mehrere Geräte im Raum unterscheidbar
  static char id[32] = "";
  if (!id[0]) {
    uint64_t mac = ESP.getEfuseMac();
    snprintf(id, sizeof(id), "%s-%04X", DEVICE_NAME, (unsigned)((mac >> 32) & 0xFFFF));
  }
  return id;
}

uint32_t bootId() {
  static uint32_t id = 0;
  if (!id) id = esp_random() | 1;
  return id;
}

static volatile int8_t  recRequest   = -1;     // -1 nichts, 0 aus, 1 an
static volatile bool    sleepRequest = false;
static uint32_t         wakeMs       = 0;
static uint32_t         lastBattMs   = 0;
static uint32_t         calWaitMs    = 0;
static volatile uint32_t restartAt   = 0;      // 0 = kein Neustart geplant
static volatile bool    toBootloader = false;  // beim Neustart im Flash-Modus (ROM-Download) landen
static volatile int8_t  setupRequest = -1;     // -1 nichts, 0 zu, 1 auf
static volatile bool    recalRequest = false;
static uint32_t         setupSince   = 0;
static uint32_t         flipSince    = 0;
static uint8_t          lowBattCount = 0;      // Akku zu leer, so oft in Folge gemessen
static uint32_t         lastProbeMs  = 0;
static uint32_t         lastTempMs   = 0;
// Einrichtungs-WLAN (siehe setupApLoop)
static bool             setupManual  = false;  // von Hand geöffnet
static bool             autoSuppressed = false; // von Hand geschlossen: nicht gleich wieder von selbst öffnen
static bool             setupCloseNow = false;
static uint32_t         bootApUntil  = 0;      // 5 min nach dem Einschalten
static uint32_t         wifiDownSince = 0;     // gespeichertes WLAN nicht verbunden seit

// ---------------------------------------------------------------------
void dlog(const char* fmt, ...) {
  char buf[320];
  va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof(buf), fmt, ap); va_end(ap);
  Serial0.print(buf);                          // COM-Buchse (USB-Seriell-Wandler): immer
  if (G.usbStream || !Serial) return;          // USB-Buchse: nicht in den Audio-Datenstrom
  Serial.print(buf);
}

void noteActivity() { G.lastActivityMs = millis(); }

void requestRecording(bool on, const char* source) {
  recRequest = on ? 1 : 0;
  dlog("# Aufnahme %s (%s)\n", on ? "an" : "aus", source);
}

void requestSleep(const char* source) {
  sleepRequest = true;
  dlog("# Schlafen angefordert (%s)\n", source);
}

void requestRestart(const char* source) {
  restartAt = millis() + 1500;                 // Zeit für die HTTP-Antwort
  dlog("# Neustart angefordert (%s)\n", source);
}

void requestBootloader(const char* source) {
  toBootloader = true;
  restartAt = millis() + 800;
  dlog("# Neustart in den Flash-Modus (%s)\n", source);
}

void requestSetupMode(bool on, const char* source) {
  setupRequest = on ? 1 : 0;
  dlog("# Einrichtungs-WLAN %s (%s)\n", on ? "auf" : "zu", source);
}

void requestRecalibration(const char* source) {
  recalRequest = true;
  dlog("# Neu kalibrieren (%s)\n", source);
}

size_t statusJson(char* out, size_t len) {
  return snprintf(out, len,
    "{\"type\":\"status\",\"rec\":%s,\"cal\":%s,\"cloud\":%s,\"ble\":%s,\"usb\":%s,\"sd\":%s,"
    "\"batt_mv\":%u,\"level_dbfs\":%.1f,\"file\":\"%s\",\"session\":%lu}",
    G.recording ? "true" : "false", G.calibrated ? "true" : "false", G.cloud ? "true" : "false",
    G.bleLinked ? "true" : "false", (G.vbus || G.usbHost) ? "true" : "false", G.sdOk ? "true" : "false",
    (unsigned)(healthOk(M_BATT) ? G.battMv : 0), audioLevelDbfs(), G.fileName, (unsigned long)G.sessionId);
}

size_t calibrationJson(char* out, size_t len) {
  return snprintf(out, len,
    "{\"type\":\"calibration\",\"device\":\"%s\",\"source\":\"%s\",\"i2s_offset_samples\":%d,"
    "\"trim_db\":[%.2f,%.2f,%.2f,%.2f],\"tilt\":%.2f,\"room_noise_dbfs\":%.1f,\"applied_from_frame\":%llu}",
    deviceId(), G.calSource, (int)G.calOffset, G.calTrimDb[0], G.calTrimDb[1], G.calTrimDb[2], G.calTrimDb[3],
    G.calTilt, G.noiseDbfs, (unsigned long long)audioCalAppliedFrame());
}

// ---------------------------------------------------------------------
static void startRecording() {
  if (G.recording) return;
  if (!healthOk(M_AUDIO)) { dlog("# Aufnahme nicht möglich: Mikrofone (I2S) %s\n", healthStateName(healthState(M_AUDIO))); return; }
  G.sessionId = G.sessionId + 1;
  G.recStartFrame = gLog.head();
  G.recording = true;
  storageStart();
  noteActivity();
  if (S.calEnable && !G.calibrated) {         // erste Aufnahme nach dem Aufwachen: auf Klatscher warten
    audioArmCalibration(true);
    G.calWhy[0] = 0;
    calWaitMs = millis();
    dlog("# Bitte einmal mittig über dem Gerät klatschen (30–50 cm über den LEDs)\n");
  }
}

static void stopRecording() {
  if (!G.recording) return;
  G.recStopFrame = gLog.head();
  G.recording = false;
  audioArmCalibration(false);                  // nicht mehr auf einen Klatscher warten (nächste Aufnahme fragt neu)
  calWaitMs = 0;
  storageStop();
}

// Warten, ohne dass der Watchdog zuschlägt (für Aufräumarbeiten vor Schlaf und Neustart)
static void waitWhile(bool (*busy)(), int steps) {
  for (int i = 0; i < steps && busy(); i++) { delay(20); feedLoopWDT(); }
}

// Schlafen nur, wenn das Gerät wieder aufwachen kann (Doppeltipp braucht den BMI160, Touch eine schon einmal
// berührte Fläche) – nie am Prüfplatz und nie im Sicherheitsmodus. Sonst bleibt es wach.
static bool canWake() { return healthOk(M_IMU) || touchCanWake(); }
static bool canSleep() { return !S.bench && !healthSafeMode() && canWake(); }

static void shutdownAndSleep(const char* why) {
  dlog("# Ausschalten: %s\n", why);
  stopRecording();
  waitWhile(storageBusy, 100);                   // WAV sauber schließen
  clipsStop();
  waitWhile(clipsBusy, 100);                     // Kurzaufnahme sauber abschließen
  waitWhile(wsLinkBusy, 250);                    // Rest der Aufnahme an den Server
  wsLinkStop();
  G.active = false;
  ledsOff();
  audioStop();                                   // Takt aus -> Mics schlafen
  bool tap = healthOk(M_IMU);
  imuSetAwake(false);                            // im Schlaf nur Doppeltipp
  imuClearLatch();
  delay(20);
  if (tap && digitalRead(PIN_IMU_INT) == HIGH) imuClearLatch();
  healthCleanSleep(millis());                    // sauber beendet: seltene Abstürze nicht über Sitzungen sammeln
  Serial.flush();
  Serial0.flush();
  powerDeepSleep(tap, touchCanWake());
}

// Akkumessung prüfen: Nur mit brauchbarer Messung wird je wegen leerem Akku abgeschaltet.
// Auch der ADC ist ein Bauteil: hängt oder stürzt er beim ersten Mal, wird er beim nächsten Start übersprungen.
static bool battBlocked = false;
static void probeBattery() {
  if (battBlocked) return;
  bool first = healthState(M_BATT) == ModState::Off;
  if (first) {
    if (!healthMayStart(M_BATT)) { battBlocked = true; return; }
    healthEnter(M_BATT);
  }
  uint16_t mv = 0;
  BattProbe p = powerProbeBattery(&mv);
  G.battMv = mv;
  char n[56] = "";
  ModState s = ModState::Ok;
  switch (p) {
    case BattProbe::Ok:          break;
    case BattProbe::NoBattery:   s = ModState::Missing; strcpy(n, "0 V – kein Akku oder Teiler"); break;
    case BattProbe::Floating:    s = ModState::Missing; strcpy(n, "Messleitung GPIO1 offen"); break;
    case BattProbe::Implausible: s = ModState::Failed; snprintf(n, sizeof(n), "unplausibel (%u mV)", (unsigned)mv); break;
  }
  if (first) healthLeave(M_BATT, s, n); else healthSet(M_BATT, s, n);
}

static bool battEmpty() {
  return healthOk(M_BATT) && !S.bench && !G.vbus && !G.usbHost && G.battMv < BATT_CUTOFF_MV;
}

static void logGuard() {
  HealthInfo h; healthInfo(&h);
  char a[120];
  if (h.lastWasCrash) {
    healthModList(h.lastCrashMods, a, sizeof(a));
    dlog("# Letzter Start endete mit: %s%s%s (%u in Folge)\n", h.lastReset, a[0] ? " – beim Start von " : "", a, (unsigned)h.crashes);
  }
  if (h.blocked) {
    healthModList(h.blocked, a, sizeof(a));
    dlog("# Startwächter: übersprungen wird %s. Aufheben: Strom weg, RESET-Taste oder Befehl GUARD_CLEAR\n", a);
  }
  if (h.safe)
    dlog("# SICHERHEITSMODUS nach %u Abstürzen: nur USB/COM, Einstellungen und Diagnose. Aufheben: Strom weg, RESET oder GUARD_CLEAR\n",
         (unsigned)h.crashes);
}

static void logModules() {
  char line[300]; size_t n = snprintf(line, sizeof(line), "# Bauteile:");
  bool first = true;
  for (int m = M_AUDIO; m < M_COUNT; m++) {
    const char* note = healthNote((Mod)m);
    char item[140];
    snprintf(item, sizeof(item), "%s %s %s%s%s%s", first ? "" : " ·", healthName((Mod)m),
             healthStateName(healthState((Mod)m)), note[0] ? " (" : "", note, note[0] ? ")" : "");
    if (n + strlen(item) > 240) { dlog("%s\n", line); n = snprintf(line, sizeof(line), "#  "); }   // dlog fasst 320 Zeichen
    n += snprintf(line + n, sizeof(line) - n, "%s", item);
    first = false;
  }
  dlog("%s\n", line);
}

// Zustand von Touchfläche, BOOT-Taste und Temperatur für die Diagnose (nur bei Änderung neu setzen)
static void sensorHealth() {
  static int lastT = -1, lastB = -1;
  TouchView v; touchView(&v);
  if (v.running) {                                   // nicht gestartet / gesperrt: Zustand bleibt, wie er ist
    int code = !v.on ? 1 : !v.seen ? 2 : !v.canWake ? 3 : 4;
    if (code != lastT) {
      lastT = code;
      if (code == 1) healthSet(M_TOUCH, ModState::Off, "in den Einstellungen aus");
      else if (code == 2) healthSet(M_TOUCH, ModState::Unverified, "noch nie berührt – Kupferfläche an GPIO14?");
      else if (code == 3) healthSet(M_TOUCH, ModState::Ok, "weckt nicht: 3-mal ohne Finger geweckt – wieder berühren");
      else healthSet(M_TOUCH, ModState::Ok, "weckt aus dem Schlaf");
    }
  }
  if (healthState(M_BOOT) == ModState::Ok || healthState(M_BOOT) == ModState::Failed) {
    int code = bootStuck() ? 1 : 0;
    if (code != lastB) {
      lastB = code;
      healthSet(M_BOOT, code ? ModState::Failed : ModState::Ok, code ? "dauernd gedrückt – zählt nicht (COM-Leitung DTR?)" : "");
    }
  }
}

// ---------------------------------------------------------------------
//  Einrichtungs-WLAN. Offen ist es,
//   • wenn noch kein WLAN eingetragen ist,
//   • wenn es jemand öffnet (Web, USB-Befehl SETUP, 3 s auf dem Kopf, Touchfläche oder BOOT-Taste 3 s halten) –
//     dann schließt es 15 min nach der letzten Benutzung,
//   • von selbst: 5 min nach dem Einschalten und wenn das gespeicherte WLAN 1 min nicht erreichbar ist –
//     dann schließt es, wenn beides vorbei ist und 2 min niemand drin war.
//  Von Hand geschlossen bleibt es zu, bis das WLAN wieder verbunden war oder das Gerät neu startet.
// ---------------------------------------------------------------------
static void setupApLoop(uint32_t now) {
  if (setupRequest >= 0) {
    bool on = setupRequest == 1; setupRequest = -1;
    if (on) { ledsFlash(0, 0, 255, 3); setupManual = true; setupSince = now; autoSuppressed = false; }
    else { setupManual = false; autoSuppressed = true; setupCloseNow = true; }
  }
  bool cfg = wifiConfigured();
  if (G.wifiUp) autoSuppressed = false;
  // „Mit WLAN verbinden“ aus: kein „gespeichertes WLAN nicht erreichbar“ – es wird ja gar nicht gesucht
  if (G.wifiUp || !wifiStationOn() || healthState(M_WIFI) != ModState::Ok) wifiDownSince = 0;
  else if (!wifiDownSince) wifiDownSince = now ? now : 1;      // 0 heißt "verbunden"
  bool autoBoot = bootApUntil && (int32_t)(bootApUntil - now) > 0;
  bool autoDown = wifiDownSince && now - wifiDownSince > WIFI_FALLBACK_S * 1000UL;
  if (!autoBoot) bootApUntil = 0;
  if (setupManual && cfg && !G.apClients && now - setupSince > SETUP_AP_TIMEOUT_MIN * 60000UL &&
      now - webLastRequestMs() > SETUP_AP_TIMEOUT_MIN * 60000UL) {
    setupManual = false;
    dlog("# Einrichtungs-WLAN: %d min nicht benutzt\n", SETUP_AP_TIMEOUT_MIN);
  }
  bool want = !cfg || setupManual || (!autoSuppressed && (autoBoot || autoDown));
  bool idle = !G.apClients && now - webLastRequestMs() > SETUP_AUTO_IDLE_S * 1000UL;
  // Für die Anzeige: warum offen, wann es schließt bzw. sich öffnet
  {
    auto left = [&](uint32_t at) -> int32_t { return (int32_t)(at - now) > 0 ? (int32_t)((at - now) / 1000) : 0; };
    uint32_t lastUse = webLastRequestMs();
    if (!G.setupMode && !want) {
      G.apWhy = 0; G.apClosesS = -1;
      G.apOpensS = (cfg && wifiDownSince && !autoSuppressed) ? left(wifiDownSince + WIFI_FALLBACK_S * 1000UL) : -1;
    } else {
      G.apOpensS = -1;
      if (!cfg) { G.apWhy = 1; G.apClosesS = -1; }
      else if (setupManual) {
        uint32_t base = (int32_t)(lastUse - setupSince) > 0 ? lastUse : setupSince;
        G.apWhy = 2; G.apClosesS = G.apClients ? -1 : left(base + SETUP_AP_TIMEOUT_MIN * 60000UL);
      } else if (autoDown) { G.apWhy = 4; G.apClosesS = -1; }
      else {
        uint32_t idleAt = lastUse + SETUP_AUTO_IDLE_S * 1000UL;
        uint32_t at = autoBoot && (int32_t)(bootApUntil - idleAt) > 0 ? bootApUntil : idleAt;
        G.apWhy = autoBoot ? 3 : 5; G.apClosesS = G.apClients ? -1 : left(at);
      }
    }
  }
  if (want && !G.setupMode) {
    G.setupMode = true;
    if (!setupManual)
      dlog("# Einrichtungs-WLAN auf (%s)\n", !cfg ? "kein WLAN eingetragen" : autoBoot ? "nach dem Einschalten" :
           "gespeichertes WLAN nicht erreichbar");
  } else if (!want && G.setupMode && (setupCloseNow || idle)) {
    G.setupMode = false;
    if (!setupCloseNow) dlog("# Einrichtungs-WLAN zu (%s, niemand drin)\n", G.wifiUp ? "WLAN verbunden" : "Zeit um");
  }
  setupCloseNow = false;
}

// ---------------------------------------------------------------------
//  Start: jedes Bauteil ist optional. Der Startwächter (health.h) merkt sich, was gerade startet, und
//  überspringt es nach einem Absturz beim nächsten Start. Der Watchdog startet neu, wenn etwas hängt.
// ---------------------------------------------------------------------
void setup() {
  healthBegin();
  enableLoopWDT();                               // hängt etwas > 5 s: Neustart, der Wächter überspringt es dann
  WakeReason reason = powerWakeReason();
  powerBegin();

  // Nur zum Prüfen aufgewacht (USB-Strom war beim Einschlafen da)?
  if (reason == WakeReason::TimerCheck) {
    if (powerTapPending()) reason = WakeReason::DoubleTap;    // genau jetzt getippt
    else powerQuickSleep();   // USB noch da -> weiterschlafen; abgesteckt -> jetzt auf Einstecken warten
  }

#if defined(ARDUINO_USB_MODE) && ARDUINO_USB_MODE == 1
  Serial.setTxBufferSize(4096);                  // USB-Buchse des ESP (eingebaute USB-Seriell-Schnittstelle)
#endif
  Serial.begin(115200);
  Serial0.begin(115200);                         // COM-Buchse: Meldungen + Befehle (ohne Audio-Strom)
  // Gleich als Erstes: zeigt, dass die Firmware läuft – auch wenn danach etwas hängt (dann sperrt es der Wächter)
  dlog("# MicArray %s (%s) startet …\n", FW_VERSION, healthFirmwareId());
  logGuard();

  if (healthMayStart(M_NVS)) {
    healthEnter(M_NVS); settingsLoad(); identBegin(true); healthLeave(M_NVS, ModState::Ok);
  } else { settingsDefaults(); identBegin(false); }
  apiBegin();                                    // Sperre für Einstellungs-Änderungen (Web und USB gleichzeitig)
  feedLoopWDT();

  // Touchfläche gleich zu Beginn: nach dem Wecken per Touch muss der Finger noch aufliegen, sonst war es Störung
  if (healthMayStart(M_TOUCH)) {
    healthEnter(M_TOUCH);
    bool ok = touchBegin();
    healthLeave(M_TOUCH, ok ? ModState::Unverified : ModState::Failed, ok ? "" : "Touch-Peripherie liefert keine Werte");
  }
  if (reason == WakeReason::Touch) {
    if (touchConfirmWake()) dlog("# Per Touch geweckt\n");
    else {
      bool again = touchFalseWakes() < TOUCH_FALSE_WAKES;
      dlog("# Touch hat ohne Finger geweckt (%u-mal in Folge)%s\n", (unsigned)touchFalseWakes(),
           again ? " – schlafe weiter" : " – Touch weckt nicht mehr, bis die Fläche wieder berührt wird");
      Serial0.flush();
      if (again || powerSleptWithTap()) powerQuickSleep();   // sonst gäbe es keine Weckquelle mehr: wach bleiben
      reason = WakeReason::Other;                            // keine Aufnahme starten
    }
  }
  if (healthMayStart(M_BOOT)) {
    healthEnter(M_BOOT);
    bool ok = bootBegin();
    healthLeave(M_BOOT, ok ? ModState::Ok : ModState::Failed, ok ? "" : "beim Start gedrückt – zählt erst nach dem Loslassen");
  }
  if (healthMayStart(M_TEMP)) {
    healthEnter(M_TEMP);
    float c = NAN;
    bool ok = tempBegin(&c);
    G.chipTempC = c;
    char n[24]; snprintf(n, sizeof(n), "%.0f °C", c);
    healthLeave(M_TEMP, ok ? ModState::Ok : ModState::Failed, ok ? n : "Sensor liefert nichts");
  }
  sensorHealth();
  feedLoopWDT();

  G.vbus = powerVbus();
  probeBattery();
  if (battEmpty()) {
    // Akku leer – außer ein Rechner hängt an der USB-Buchse des ESP (der versorgt das Board dann)
    uint32_t t0 = millis();
    while (!powerUsbHost() && millis() - t0 < 1500) delay(50);
    G.usbHost = powerUsbHost();
    if (battEmpty()) {
      dlog("# Akku leer (%u mV) – schlafe bis zum Einstecken des Ladegeräts. Prüfplatz ohne Akku: Einstellung „Prüfplatz“.\n",
           (unsigned)G.battMv);
      Serial0.flush();
      powerDeepSleep(false, false);
    }
  }
  G.usbHost = powerUsbHost();
  feedLoopWDT();

  if (healthMayStart(M_LEDS)) {
    healthEnter(M_LEDS); ledsBegin(); healthLeave(M_LEDS, ModState::Unverified, "melden nichts zurück – LED-Test zeigt es");
  }
  G.active = true;
  wakeMs = millis();
  noteActivity();
  feedLoopWDT();

  if (healthMayStart(M_IMU)) {
    healthEnter(M_IMU);
    uint8_t id = 0;
    bool ok = imuBegin(reason == WakeReason::PowerOn || reason == WakeReason::Other, &id);
    char n[40]; snprintf(n, sizeof(n), "keine Antwort an 0x68 (ID 0x%02X)", id);
    healthLeave(M_IMU, ok ? ModState::Ok : ModState::Missing, ok ? "" : n);
    if (ok) { imuSetAwake(true); imuClearLatch(); }   // Weck-Tipp nicht doppelt zählen
  }
  feedLoopWDT();

  // Einrichtungs-WLAN gleich mit dem Funk starten: ohne eingetragenes WLAN und 5 min nach dem Einschalten
  if (reason == WakeReason::PowerOn) bootApUntil = (millis() + SETUP_BOOT_MIN * 60000UL) | 1;
  if (!wifiConfigured() || bootApUntil) { G.setupMode = true; setupSince = millis(); }
  if (healthMayStart(M_AUDIO)) {
    healthEnter(M_AUDIO);
    calibBegin();
    const char* why = "";
    bool ok = audioBegin(&why);
    healthLeave(M_AUDIO, ok ? ModState::Ok : ModState::Failed, why);
    if (!ok) dlog("# Audio startet nicht: %s – das Gerät läuft ohne Aufnahme weiter\n", why);
  }
  feedLoopWDT();
  storageBegin();
  if (healthMayStart(M_CLIPS)) {                 // Kurzaufnahmen im Flash: Einbinden läuft im eigenen Task
    healthSet(M_CLIPS, ModState::Starting, "wird eingebunden");
    if (!clipsBegin()) healthSet(M_CLIPS, ModState::Failed, "Task startet nicht");
  }
  usbLinkBegin();                                // Befehle über USB und COM: immer, auch im Sicherheitsmodus
  feedLoopWDT();

  if (bleWanted()) {                             // Bluetooth vor dem WLAN starten (nicht gleichzeitig)
    if (healthMayStart(M_BLE)) {
      healthEnter(M_BLE);
      bleLinkBegin();
      healthLeave(M_BLE, G.bleState == 1 ? ModState::Ok : ModState::Failed, G.bleState == 1 ? "" : "Start fehlgeschlagen");
    }
  } else healthSet(M_BLE, ModState::Off, !BLE_ENABLE ? "nicht eingebaut (BLE_ENABLE 0)" :
                   "in den Einstellungen aus (braucht fast den ganzen Arbeitsspeicher)");
  feedLoopWDT();
  if (healthMayStart(M_WIFI)) {                 // der Funk startet im WLAN-Task (auch dort überwacht)
    healthSet(M_WIFI, ModState::Off, wifiConfigured() && !S.wifiOn ? "„Mit WLAN verbinden“ aus" : "startet im Hintergrund");
    wsLinkBegin();
  }

  dlog("# %s (%s) Firmware %s (%s) gestartet, Grund: %d, Akku %u mV, Ladegerät %d, USB %d%s\n", deviceId(), S.name,
       FW_VERSION, healthFirmwareId(), (int)reason, (unsigned)G.battMv, (int)G.vbus, (int)G.usbHost,
       healthSafeMode() ? " – SICHERHEITSMODUS" : "");
  logModules();
  if (!canSleep())
    dlog("# Schlafen aus: %s\n", S.bench ? "Prüfplatz" : healthSafeMode() ? "Sicherheitsmodus" :
         "ohne BMI160 und ohne (schon einmal berührte) Touchfläche ließe es sich nicht wecken");
  if (!healthSafeMode())
    dlog("# Einrichtung: WLAN \"%s\", Code %s  ·  Web: http://%s.local (Benutzer admin)\n", deviceId(),
         setupCodeShown()[0] ? setupCodeShown() : "(entsteht beim ersten WLAN-Start)", hostName());
  dlog("# Befehle: HILFE · Selbsttest: DIAG\n");
  if (reason == WakeReason::DoubleTap || reason == WakeReason::Touch) startRecording();
  if (reason == WakeReason::UsbPlugged && S.recOnUsb) startRecording();
}

// ---------------------------------------------------------------------
void loop() {
  uint32_t now = millis();
  healthLoop(now);

  // Bewegung / Doppeltipp
  ImuEvents ev = imuPoll();
  if (ev.motion) noteActivity();
  if (ev.doubleTap && now - wakeMs > TAP_GUARD_MS) {
    noteActivity();
    if (G.recording) stopRecording(); else startRecording();
  }

  // Touchfläche und BOOT-Taste: kurz = Aufnahme an/aus, 3 s halten = Einrichtungs-WLAN
  ButtonEvents be = sensorsPoll(now);
  const Press pr[2] = {be.touch, be.boot};
  for (int i = 0; i < 2; i++) {
    if (pr[i] == Press::None) continue;
    noteActivity();
    const char* who = i ? "BOOT-Taste" : "Touchfläche";
    if (pr[i] == Press::Tap && now - wakeMs > TAP_GUARD_MS) {
      dlog("# %s: Aufnahme %s\n", who, G.recording ? "aus" : "an");
      if (G.recording) stopRecording(); else startRecording();
    }
    if (pr[i] == Press::Hold) requestSetupMode(true, i ? "BOOT-Taste gehalten" : "Touchfläche gehalten");
  }
  sensorHealth();

  // Kein Klatscher? Nach CAL_TIMEOUT_S die gespeicherte Kalibrierung nehmen (falls vorhanden)
  if (G.recording && !G.calibrated && CAL_TIMEOUT_S > 0 && calWaitMs &&
      now - calWaitMs > (uint32_t)CAL_TIMEOUT_S * 1000UL) {
    calWaitMs = 0;
    if (calibLoadStored()) audioArmCalibration(false);
    else dlog("# Noch keine gespeicherte Kalibrierung – warte weiter auf einen Klatscher\n");
  }

  // Wünsche aus den Verbindungen / dem Web-Interface
  if (recRequest >= 0) { if (recRequest) startRecording(); else stopRecording(); recRequest = -1; }
  if (sleepRequest) {
    sleepRequest = false;
    if (canWake() || G.vbus) shutdownAndSleep("Befehl");
    else dlog("# Schlafen abgelehnt: ohne BMI160, Touchfläche und Ladegerät ließe sich das Gerät nicht wecken\n");
  }
  if (recalRequest) {
    recalRequest = false;
    G.calibrated = false;                        // rote LED pulsiert wieder
    G.calWhy[0] = 0;
    if (G.recording) { audioArmCalibration(true); calWaitMs = now; }
  }
  if (restartAt && (int32_t)(now - restartAt) > 0) {
    restartAt = 0;
    stopRecording();
    waitWhile(storageBusy, 100);
    clipsStop();
    waitWhile(clipsBusy, 100);                   // Aufnahme / Kurzaufnahme im Gerät sauber abschließen
    waitWhile(wsLinkBusy, 250);
    wsLinkStop();
    ledsOff();
    Serial.flush();
    if (toBootloader) {
      // ESP32-S3: beim nächsten Start im ROM-Download-Modus bleiben (wie BOOT gedrückt). Normal nicht nötig:
      // das Web-Tool startet den Flash-Modus über die USB-Buchse bzw. die COM-Buchse selbst.
      REG_WRITE(RTC_CNTL_OPTION1_REG, RTC_CNTL_FORCE_DOWNLOAD_BOOT);
    }
    ESP.restart();
  }

  // Gerät 3 s auf den Kopf legen -> Einrichtungs-WLAN
  if (imuUpsideDown()) {
    if (!flipSince) flipSince = now;
    else if (now - flipSince > SETUP_FLIP_S * 1000UL && !G.setupMode) requestSetupMode(true, "auf den Kopf gelegt");
  } else flipSince = 0;
  setupApLoop(now);

  // Chip-Temperatur alle 5 s
  if (healthOk(M_TEMP) && now - lastTempMs > 5000) {
    lastTempMs = now;
    static bool hot = false;
    float c = chipTempC();
    if (!isnan(c)) {
      G.chipTempC = c;
      char n[24]; snprintf(n, sizeof(n), "%.0f °C", c);
      healthSet(M_TEMP, ModState::Ok, n);
      if (!hot && c >= TEMP_WARN_C) { hot = true; dlog("# Chip sehr warm: %.0f °C\n", c); }
      if (hot && c < TEMP_WARN_C - 5) hot = false;
    }
  }

  // Ladegerät / USB / Akku
  bool vbus = powerVbus(), host = powerUsbHost();
  if ((vbus && !G.vbus) || (host && !G.usbHost)) noteActivity();   // Einstecken zählt als Aktivität
  G.vbus = vbus; G.usbHost = host;
  if (now - lastBattMs > 5000) {
    lastBattMs = now;
    if (healthOk(M_BATT)) {
      G.battMv = powerBatteryMv();
      lowBattCount = battEmpty() ? lowBattCount + 1 : 0;        // 3 Messungen in Folge, nicht ein Ausreißer
      if (lowBattCount >= 3) {
        dlog("# Akku %u mV\n", (unsigned)G.battMv);
        shutdownAndSleep("Akku leer");
      }
    } else if (now - lastProbeMs > 60000) {                       // Messung unbrauchbar: ab und zu neu prüfen
      lastProbeMs = now;
      probeBattery();
    }
  }

  // x min Stille und keine Bewegung -> aus (0 = nie)
  uint32_t last = G.lastActivityMs;               // kann von anderen Tasks gerade neuer sein
  if (S.idleMin && canSleep() && (int32_t)(now - last) > (int32_t)(S.idleMin * 60000UL)) shutdownAndSleep("Stille und keine Bewegung");

  delay(50);
}
