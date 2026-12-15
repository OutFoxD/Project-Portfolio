#include <Arduino.h>
#include "link_usb.h"
#include "shared.h"
#include "audio.h"
#include "api.h"
#include "settings.h"
#include "leds.h"
#include "health.h"

// Befehle kommen über die USB-Buchse des ESP (Serial, eingebaute USB-Seriell-Schnittstelle) und über die COM-Buchse (Serial0 = UART0,
// USB-Seriell-Wandler auf dem Board). Die Antwort geht an die Buchse, von der der Befehl kam.
// Der Audio-Datenstrom (STREAM ON) geht nur über die USB-Buchse (die COM-Buchse ist dafür zu langsam).
static Print* out = &Serial;
static bool fromUsb() { return out == (Print*)&Serial; }
static bool quiet() { return fromUsb() && G.usbStream; }    // während des Audio-Stroms keine Textzeilen

// Antwort an die Einstellungsseite (Web Serial): eine Zeile "@<tag> <json>"
static void reply(const char* tag, const char* js) {
  if (quiet()) return;
  out->printf("@%s %s\n", tag, js);
}

static void handleApi(char* line) {          // "@status", "@set k=v&…", "@cmd rec_on", "@diag full", …
  static char js[4096];
  char* arg = strchr(line, ' ');
  if (arg) *arg++ = 0; else arg = (char*)"";
  const char* tag = line + 1;
  if      (!strcmp(tag, "status"))   apiStatus(js, sizeof(js));
  else if (!strcmp(tag, "info"))     apiInfo(js, sizeof(js));
  else if (!strcmp(tag, "settings")) settingsJson(js, sizeof(js));
  else if (!strcmp(tag, "set"))      apiApplySettings(arg, js, sizeof(js));
  else if (!strcmp(tag, "cmd"))      apiCommand(arg, js, sizeof(js));
  else if (!strcmp(tag, "scan"))     apiScan(js, sizeof(js));
  else if (!strcmp(tag, "diag"))     apiDiag(js, sizeof(js), !strcmp(arg, "full"));
  else snprintf(js, sizeof(js), "{\"ok\":false,\"error\":\"unbekannt\"}");
  reply(tag, js);
}

static void handleLine(char* line) {
  noteActivity();
  if (line[0] == '@') { handleApi(line); return; }
  for (char* p = line; *p; p++) *p = toupper(*p);     // (SET mit Werten wird vorher behandelt)
  if      (!strcmp(line, "STREAM ON"))  { if (fromUsb()) G.usbStream = true; else out->printf("# Audio-Strom nur über die USB-Buchse des ESP\n"); }
  else if (!strcmp(line, "STREAM OFF")) { if (fromUsb()) G.usbStream = false; }
  else if (!strcmp(line, "REC ON"))     { requestRecording(true, "usb"); }
  else if (!strcmp(line, "REC OFF"))    { requestRecording(false, "usb"); }
  else if (!strcmp(line, "SLEEP"))      { requestSleep("usb"); }
  else if (!strcmp(line, "RESTART"))    { requestRestart("usb"); }
  else if (!strcmp(line, "SETUP"))      { requestSetupMode(true, "usb"); }
  else if (!strcmp(line, "BOOTLOADER")) { requestBootloader("usb"); }
  else if (!strcmp(line, "GUARD_CLEAR")) { healthClear(); requestRestart("Startwächter zurückgesetzt"); }
  else if (!strcmp(line, "LEDTEST"))    { ledsTest(); if (!quiet()) out->printf("# LED-Test: jede LED rot, grün, blau, dann die Board-LED\n"); }
  else if (!strcmp(line, "DIAG")) {
    static char txt[4096]; apiDiagText(txt, sizeof(txt));
    if (!quiet()) out->print(txt);
  }
  else if (!strcmp(line, "STATUS")) {
    char js[256]; statusJson(js, sizeof(js));
    if (!quiet()) out->printf("%s\n", js);
  }
  else if (!strcmp(line, "CODE")) {
    if (!quiet()) out->printf("Einrichtungs-WLAN: %s  Code: %s  Adresse: http://192.168.4.1  "
                              "(im Heimnetz: http://%s.local, Benutzer admin)\n", deviceId(), setupCode(), hostName());
  }
  else if (!strcmp(line, "HILFE") || !strcmp(line, "HELP") || !strcmp(line, "?")) {
    if (!quiet()) out->printf("# Befehle: STATUS, DIAG, LEDTEST, CODE, GET, SET <schlüssel> <wert>, REC ON/OFF, "
                              "SETUP, RESTART, SLEEP, BOOTLOADER, GUARD_CLEAR, STREAM ON/OFF (nur USB-Buchse)\n");
  }
  else if (!quiet()) out->printf("# Unbekannter Befehl: %s (HILFE zeigt alle)\n", line);
}

// SET <schlüssel> <wert>  – Wert darf Leerzeichen enthalten
static void handleSet(char* line) {
  char* k = line + 4;
  while (*k == ' ') k++;
  char* v = strchr(k, ' ');
  if (v) *v++ = 0; else v = (char*)"";
  bool restart = false;
  bool ok = apiSetOne(k, v, &restart);
  char js[200]; apiFinishSettings(ok, restart, k, js, sizeof(js));
  if (!quiet()) out->printf("%s\n", js);
}

// Zeilen von einer Buchse einsammeln und ausführen
struct LineIn { char buf[1100]; size_t len; };
static void pump(Stream& port, LineIn& in) {
  while (port.available()) {
    char c = port.read();
    if (c == '\n' || c == '\r') {
      if (in.len) {
        in.buf[in.len] = 0;
        out = &port;
        if (!strncasecmp(in.buf, "SET ", 4)) handleSet(in.buf);
        else if (!strcasecmp(in.buf, "GET")) { char js[1100]; settingsJson(js, sizeof(js)); if (!quiet()) out->printf("%s\n", js); }
        else handleLine(in.buf);
        in.len = 0;
      }
    }
    else if (in.len < sizeof(in.buf) - 1) in.buf[in.len++] = c;
  }
}

static void usbTask(void*) {
  static LineIn inUsb = {}, inUart = {};
  const uint32_t frames = BLOCK_FRAMES;
  uint8_t* pkt = (uint8_t*)bigAlloc(sizeof(PacketHeader) + frames * NUM_CH * 2);   // fehlt: Befehle gehen, Audio nicht
  int16_t* pcm = pkt ? (int16_t*)(pkt + sizeof(PacketHeader)) : nullptr;
  uint64_t pos = 0; uint32_t seq = 0; bool wasStreaming = false;

  for (;;) {
    // Befehle lesen: USB-Buchse und COM-Buchse
    pump(Serial, inUsb);
    pump(Serial0, inUart);
    // Port geschlossen -> Streaming aus
    if (!Serial) G.usbStream = false;

    if (G.usbStream && pkt) {
      if (!wasStreaming) { pos = gLog.head(); seq = 0; wasStreaming = true; }
      uint32_t n;
      while ((n = gLog.read(pos, pcm, frames)) > 0) {
        fillHeader(*(PacketHeader*)pkt, seq++, (uint32_t)(pos - n), (uint16_t)n, 0);
        Serial.write(pkt, sizeof(PacketHeader) + n * NUM_CH * 2);
        if (n < frames) break;
      }
    } else {
      wasStreaming = false;
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

void usbLinkBegin() {
  Serial.setTxTimeoutMs(20);    // nicht hängen bleiben, wenn der PC nicht liest
  xTaskCreatePinnedToCore(usbTask, "usb", 8192, nullptr, 4, nullptr, 1);
}
