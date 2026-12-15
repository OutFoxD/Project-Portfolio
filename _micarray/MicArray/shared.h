#pragma once
#include <Arduino.h>
#include "config.h"

// ---------------------------------------------------------------------
//  WLAN-Verbindung im Einzelnen (status.wifi, Diagnose). Schreibt nur der WLAN-Task, unter G.wifiMux;
//  alle anderen holen sich mit wifiLinkCopy() eine Kopie.
// ---------------------------------------------------------------------
struct WifiAp {                           // das verbundene WLAN – nur gültig, solange up
  char    ssid[33] = "", ip[16] = "", gw[16] = "", bssid[18] = "";
  int8_t  rssi = 0;                       // dBm
  uint8_t channel = 0;
};
struct WifiLink {
  bool     up = false;                    // verbunden (wie G.wifiUp)
  WifiAp   ap;
  uint32_t upMs = 0;                      // millis() beim Verbinden
  bool     wasDown = false;               // seit dem Start schon einmal getrennt
  uint32_t downMs = 0;                    // millis() bei der letzten Trennung
  uint16_t tries = 0;                     // fehlgeschlagene Verbindungsversuche seit der letzten Verbindung
  uint16_t reason = 0;                    // letzter Trenn-Grund (wifi_err_reason_t), 0 = noch keiner
};

// ---------------------------------------------------------------------
//  Gemeinsamer Zustand aller Module
// ---------------------------------------------------------------------
// Wer liest aus dem Audio-Ringpuffer (gLog)? Hängt einer mehr als AUDIO_LOG_SECONDS hinterher, springt er nach vorn –
// die übersprungenen Frames werden je Ausgang gezählt (Diagnose, Status), damit eine Lücke nicht unbemerkt bleibt.
enum AudioReader : uint8_t { AR_SD, AR_WS, AR_USB, AR_BLE, AR_FLASH, AR_COUNT, AR_NONE = 255 };

struct SharedState {
  volatile uint32_t audioSkip[AR_COUNT] = {};   // übersprungene Frames je Ausgang seit dem Start (ein Schreiber je Feld)
  volatile bool     active      = false;  // Gerät an (wach)
  volatile bool     recording   = false;  // Aufnahme läuft (rote LED pulsiert)
  volatile bool     cloud       = false;  // WebSocket verbunden (grüne LED)
  volatile bool     bleLinked   = false;  // BLE-Empfänger hat Audio abonniert
  volatile int8_t   bleState    = 0;      // 0 aus, 1 läuft, -1 Start fehlgeschlagen
  volatile bool     usbStream   = false;  // PC liest Audio über USB
  volatile bool     vbus        = false;  // Ladegerät steckt (Ladebuchse am TP4056)
  volatile bool     usbHost     = false;  // Rechner an der USB-Buchse des ESP (Daten, Web-Tool)
  volatile bool     sdOk        = false;
  volatile bool     setupMode   = false;  // Einrichtungs-WLAN soll offen sein (Hauptschleife entscheidet)
  volatile bool     apUp        = false;  // Einrichtungs-WLAN ist wirklich offen (WLAN-Task; blaue LED blinkt)
  volatile uint8_t  apClients   = 0;      // Handys/Rechner im Einrichtungs-WLAN
  volatile uint8_t  apWhy       = 0;      // warum offen: 0 zu, 1 kein WLAN eingetragen, 2 von Hand, 3 nach dem Einschalten,
                                          //   4 gespeichertes WLAN fehlt, 5 wird noch benutzt
  volatile int32_t  apClosesS   = -1;     // schließt voraussichtlich in … s (-1: nicht nach Zeit)
  volatile int32_t  apOpensS    = -1;     // zu: öffnet sich von selbst in … s (-1: nicht absehbar)
  volatile bool     wifiUp      = false;  // mit dem WLAN verbunden (blaue LED an)
  volatile bool     wifiSearching = false; // gespeichertes WLAN eingetragen, aber nicht verbunden (blaue LED blitzt)
  WifiLink          wifi;                 // Verbindungsdetails – nur über wifiLinkCopy() lesen
  portMUX_TYPE      wifiMux = portMUX_INITIALIZER_UNLOCKED;
  volatile float    chipTempC   = NAN;    // Chip-Temperatur (NAN = nicht messbar)
  volatile uint16_t battMv      = 0;
  volatile uint32_t lastActivityMs = 0;   // Sprache, Bewegung oder Befehl
  volatile uint32_t sessionId   = 0;      // zählt jede Aufnahme hoch
  volatile uint64_t recStartFrame = 0;    // Position im AudioLog beim Start der Aufnahme
  volatile uint64_t recStopFrame  = 0;    // … und beim Ende
  char              fileName[48] = "";
  // Klatsch-Kalibrierung
  volatile bool     calibrated  = false;  // gilt bis zum nächsten Schlafen
  volatile int16_t  calOffset   = 0;      // I2S1 (Mic 2/4) gegenüber I2S0 (Mic 1/3) in Samples
  float             calTrimDb[NUM_CH] = {};
  float             calTilt     = 0;      // wie weit neben der Mitte geklatscht wurde (0 = genau mittig)
  float             noiseDbfs   = 0;      // Raum vor dem Klatscher
  char              calSource[16] = "";   // "klatscher" oder "gespeichert"
  volatile uint32_t calSeq      = 0;      // zählt hoch bei jeder neuen Kalibrierung
  char              calWhy[96]  = "";     // warum der letzte Klatscher abgelehnt wurde ("" = keiner seit dem letzten Erfolg)
  volatile uint32_t calRejects  = 0;      // abgelehnte Klatscher seit dem Start
};
extern SharedState G;

inline WifiLink wifiLinkCopy() {
  portENTER_CRITICAL(&G.wifiMux); WifiLink w = G.wifi; portEXIT_CRITICAL(&G.wifiMux);
  return w;
}

// Wünsche an die Hauptschleife (thread-sicher über Flags)
void requestRecording(bool on, const char* source);
void requestSleep(const char* source);
void requestRestart(const char* source);     // sauber beenden (WAV schließen) und neu starten
void requestSetupMode(bool on, const char* source);
void requestRecalibration(const char* source); // beim nächsten Klatscher neu kalibrieren
void requestBootloader(const char* source);    // Neustart in den Flash-Modus (für das Web-Tool)
void noteActivity();

// Großer Puffer: ins PSRAM, sonst in den internen Speicher. nullptr, wenn beides fehlt – prüfen!
inline void* bigAlloc(size_t n) { void* p = ps_malloc(n); return p ? p : malloc(n); }

// Text-Puffer für Antworten (JSON, Diagnose): wird beim ersten Gebrauch im PSRAM angelegt und bleibt. Bis 2.4.2 lagen
// diese Puffer fest im internen Speicher (zusammen ~21 kB) – der fehlte WLAN und Bluetooth. Nur aus einem Task benutzen.
template <size_t N> struct TextBuf {
  static constexpr size_t size = N;
  char* get() { if (!p_) { p_ = (char*)bigAlloc(N); if (p_) p_[0] = 0; } return p_; }
 private:
  char* p_ = nullptr;
};

// Log-Ausgabe über USB (wird unterdrückt, solange Audio über USB läuft)
void dlog(const char* fmt, ...);

// Eindeutiger Gerätename (DEVICE_NAME + Teil der MAC-Adresse)
const char* deviceId();
uint32_t bootId();          // Zufallszahl je Start – Aufnahme-Nummern beginnen nach dem Aufwachen wieder bei 1

// Kurzer Status als JSON (für WebSocket/BLE/USB)
size_t statusJson(char* out, size_t len);
size_t calibrationJson(char* out, size_t len);   // Ergebnis der Klatsch-Kalibrierung

// Gemeinsamer Paketkopf für WebSocket, USB und BLE (16 Byte, little endian)
//  magic "MA3A" (Formatkennung, bleibt auch bei 4 Kanälen) | seq u32 | frameIndex u32 | frames u16 | channels u8 | format u8
//  format 0 = PCM 16 bit interleaved, 1 = IMA-ADPCM (je Kanal: s16 pred, u8 index, u8 0, Nibbles)
struct __attribute__((packed)) PacketHeader {
  char     magic[4];
  uint32_t seq;
  uint32_t frameIndex;
  uint16_t frames;
  uint8_t  channels;
  uint8_t  format;
};
static_assert(sizeof(PacketHeader) == 16, "Header muss 16 Byte haben");
inline void fillHeader(PacketHeader& h, uint32_t seq, uint32_t frameIndex, uint16_t frames, uint8_t fmt) {
  h.magic[0] = 'M'; h.magic[1] = 'A'; h.magic[2] = '3'; h.magic[3] = 'A';
  h.seq = seq; h.frameIndex = frameIndex; h.frames = frames; h.channels = NUM_CH; h.format = fmt;
}
