// =====================================================================
//  MicArray – Firmware für das 4-Mikrofon-Array (ESP32-S3-DevKitC-1 N16R8), Gehäuse v4
//
//  • Doppeltipp weckt das Gerät und startet sofort die Aufnahme
//  • Einstecken von USB weckt das Gerät (Aufnahme per Doppeltipp, Web-Interface oder Befehl)
//  • Aufnahme: 4 Kanäle, 16 bit -> microSD (WAV) + WebSocket (WLAN) + BLE + USB
//  • LEDs: blau = an (blinkt: Einrichtungs-WLAN offen) · rot pulsiert = Aufnahme · grün = Cloud
//  • x min Stille UND keine Bewegung -> Aufnahme beenden, Tiefschlaf
//  • Doppeltipp im Betrieb: Aufnahme an/aus
//  • Web-Interface: http://micarray-xxxx.local (Heimnetz) oder Einrichtungs-WLAN -> 192.168.4.1
//    Einrichtungs-WLAN öffnet sich beim ersten Start, per USB-Befehl SETUP oder wenn das Gerät
//    3 s auf dem Kopf liegt. Ohne WLAN geht dieselbe Seite auch über USB (einstellungen.html).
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

// ---------------------------------------------------------------------
void dlog(const char* fmt, ...) {
  char buf[200];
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
    (unsigned)G.battMv, audioLevelDbfs(), G.fileName, (unsigned long)G.sessionId);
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
  G.sessionId = G.sessionId + 1;
  G.recStartFrame = gLog.head();
  G.recording = true;
  storageStart();
  noteActivity();
  if (S.calEnable && !G.calibrated) {         // erste Aufnahme nach dem Aufwachen: auf Klatscher warten
    audioArmCalibration(true);
    calWaitMs = millis();
    dlog("# Bitte einmal mittig über dem Gerät klatschen (30–50 cm über den LEDs)\n");
  }
}

static void stopRecording() {
  if (!G.recording) return;
  G.recStopFrame = gLog.head();
  G.recording = false;
  storageStop();
}

static void shutdownAndSleep(const char* why) {
  dlog("# Ausschalten: %s\n", why);
  stopRecording();
  for (int i = 0; i < 100 && storageBusy(); i++) delay(20);   // WAV sauber schließen
  for (int i = 0; i < 250 && wsLinkBusy(); i++) delay(20);    // Rest der Aufnahme an den Server
  wsLinkStop();
  G.active = false;
  ledsOff();
  audioStop();                                   // Takt aus -> Mics schlafen
  imuSetAwake(false);                            // im Schlaf nur Doppeltipp
  imuClearLatch();
  delay(20);
  if (digitalRead(PIN_IMU_INT) == HIGH) imuClearLatch();
  Serial.flush();
  powerDeepSleep();
}

// ---------------------------------------------------------------------
void setup() {
  WakeReason reason = powerWakeReason();
  powerBegin();

  // Nur zum Prüfen aufgewacht (USB-Strom war beim Einschlafen da)?
  if (reason == WakeReason::TimerCheck) {
    if (digitalRead(PIN_IMU_INT) == HIGH) reason = WakeReason::DoubleTap;    // genau jetzt getippt
    else powerQuickSleep();   // USB noch da -> weiterschlafen; abgesteckt -> jetzt auf Einstecken warten
  }

  Serial.begin(115200);
  Serial0.begin(115200);                         // COM-Buchse: Meldungen + Befehle (ohne Audio-Strom)
  settingsLoad();
  G.vbus = powerVbus();
  G.battMv = powerBatteryMv();
  if (!G.vbus && G.battMv > 1000 && G.battMv < BATT_CUTOFF_MV) {
    // Akku leer – außer ein Rechner hängt an der USB-Buchse des ESP (der versorgt das Board dann)
    uint32_t t0 = millis();
    while (!powerUsbHost() && millis() - t0 < 1500) delay(50);
    if (!powerUsbHost()) {
      dlog("# Akku leer (%u mV) – schlafe. Ohne Akku am Prüfplatz: GPIO1 an GND legen.\n", (unsigned)G.battMv);
      Serial0.flush();
      powerDeepSleep();
    }
  }
  G.usbHost = powerUsbHost();

  ledsBegin();
  G.active = true;
  wakeMs = millis();
  noteActivity();

  imuBegin(reason == WakeReason::PowerOn || reason == WakeReason::Other);
  imuSetAwake(true);
  imuClearLatch();                               // Weck-Tipp nicht doppelt zählen

  if (!wifiConfigured()) { G.setupMode = true; setupSince = millis(); }   // erster Start: Einrichtungs-WLAN
  calibBegin();
  if (!audioBegin()) dlog("# FEHLER: Audio/PSRAM – PSRAM in der IDE auf 'OPI PSRAM' stellen\n");
  storageBegin();
  usbLinkBegin();
  bleLinkBegin();                                // Bluetooth vor dem WLAN starten (nicht gleichzeitig)
  wsLinkBegin();

  dlog("# %s (%s) Firmware %s gestartet, Grund: %d, Akku %u mV, Ladegerät %d, USB %d\n", deviceId(), S.name, FW_VERSION,
       (int)reason, (unsigned)G.battMv, (int)G.vbus, (int)G.usbHost);
  dlog("# Einrichtung: WLAN \"%s\", Code %s  ·  Web: http://%s.local (Benutzer admin)\n", deviceId(), setupCode(), hostName());
  dlog("# Befehle: HILFE · Selbsttest: DIAG\n");
  if (reason == WakeReason::DoubleTap) startRecording();
  if (reason == WakeReason::UsbPlugged && S.recOnUsb) startRecording();
}

// ---------------------------------------------------------------------
void loop() {
  uint32_t now = millis();

  // Bewegung / Doppeltipp
  ImuEvents ev = imuPoll();
  if (ev.motion) noteActivity();
  if (ev.doubleTap && now - wakeMs > TAP_GUARD_MS) {
    noteActivity();
    if (G.recording) stopRecording(); else startRecording();
  }

  // Kein Klatscher? Nach CAL_TIMEOUT_S die gespeicherte Kalibrierung nehmen (falls vorhanden)
  if (G.recording && !G.calibrated && CAL_TIMEOUT_S > 0 && calWaitMs &&
      now - calWaitMs > (uint32_t)CAL_TIMEOUT_S * 1000UL) {
    calWaitMs = 0;
    if (calibLoadStored()) audioArmCalibration(false);
    else dlog("# Noch keine gespeicherte Kalibrierung – warte weiter auf einen Klatscher\n");
  }

  // Wünsche aus den Verbindungen / dem Web-Interface
  if (recRequest >= 0) { if (recRequest) startRecording(); else stopRecording(); recRequest = -1; }
  if (sleepRequest) { sleepRequest = false; shutdownAndSleep("Befehl"); }
  if (recalRequest) {
    recalRequest = false;
    G.calibrated = false;                        // rote LED pulsiert wieder
    if (G.recording) { audioArmCalibration(true); calWaitMs = now; }
  }
  if (setupRequest >= 0) {
    bool on = setupRequest == 1; setupRequest = -1;
    if (on && !G.setupMode) { setupSince = now; ledsFlash(0, 0, 255, 3); }
    if (!on && !wifiConfigured()) on = true;     // ohne WLAN-Daten bleibt es offen
    G.setupMode = on;
  }
  if (restartAt && (int32_t)(now - restartAt) > 0) {
    restartAt = 0;
    stopRecording();
    for (int i = 0; i < 100 && storageBusy(); i++) delay(20);
    for (int i = 0; i < 250 && wsLinkBusy(); i++) delay(20);
    wsLinkStop();
    ledsOff();
    Serial.flush();
    if (toBootloader) {
      // ESP32-S3: beim nächsten Start im ROM-Download-Modus bleiben (wie BOOT gedrückt).
      // Er meldet sich dann als "USB JTAG/serial debug unit" – diesen Port im Web-Tool wählen.
      REG_WRITE(RTC_CNTL_OPTION1_REG, RTC_CNTL_FORCE_DOWNLOAD_BOOT);
    }
    ESP.restart();
  }

  // Gerät 3 s auf den Kopf legen -> Einrichtungs-WLAN
  if (imuUpsideDown()) {
    if (!flipSince) flipSince = now;
    else if (now - flipSince > SETUP_FLIP_S * 1000UL && !G.setupMode) requestSetupMode(true, "auf den Kopf gelegt");
  } else flipSince = 0;
  // Einrichtungs-WLAN schließt sich, wenn es niemand benutzt (nur wenn ein WLAN eingetragen ist)
  if (G.setupMode && wifiConfigured() &&
      now - setupSince > SETUP_AP_TIMEOUT_MIN * 60000UL && now - webLastRequestMs() > SETUP_AP_TIMEOUT_MIN * 60000UL)
    requestSetupMode(false, "Zeit abgelaufen");

  // Ladegerät / USB / Akku
  bool vbus = powerVbus(), host = powerUsbHost();
  if ((vbus && !G.vbus) || (host && !G.usbHost)) noteActivity();   // Einstecken zählt als Aktivität
  G.vbus = vbus; G.usbHost = host;
  if (now - lastBattMs > 5000) {
    lastBattMs = now;
    G.battMv = powerBatteryMv();
    if (!G.vbus && !G.usbHost && G.battMv > 1000 && G.battMv < BATT_CUTOFF_MV) {
      dlog("# Akku %u mV\n", (unsigned)G.battMv);
      shutdownAndSleep("Akku leer");
    }
  }

  // x min Stille und keine Bewegung -> aus (0 = nie)
  uint32_t last = G.lastActivityMs;               // kann von anderen Tasks gerade neuer sein
  if (S.idleMin && (int32_t)(now - last) > (int32_t)(S.idleMin * 60000UL)) shutdownAndSleep("Stille und keine Bewegung");

  delay(50);
}
