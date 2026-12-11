#include <Arduino.h>
#include "link_usb.h"
#include "shared.h"
#include "audio.h"
#include "api.h"
#include "settings.h"

// Antwort an die Einstellungsseite (Web Serial): eine Zeile "@<tag> <json>"
static void reply(const char* tag, const char* js) {
  if (G.usbStream) return;
  Serial.printf("@%s %s\n", tag, js);
}

static void handleApi(char* line) {          // "@status", "@set k=v&…", "@cmd rec_on", …
  static char js[2600];
  char* arg = strchr(line, ' ');
  if (arg) *arg++ = 0; else arg = (char*)"";
  const char* tag = line + 1;
  if      (!strcmp(tag, "status"))   apiStatus(js, sizeof(js));
  else if (!strcmp(tag, "info"))     apiInfo(js, sizeof(js));
  else if (!strcmp(tag, "settings")) settingsJson(js, sizeof(js));
  else if (!strcmp(tag, "set"))      apiApplySettings(arg, js, sizeof(js));
  else if (!strcmp(tag, "cmd"))      apiCommand(arg, js, sizeof(js));
  else if (!strcmp(tag, "scan"))     apiScan(js, sizeof(js));
  else snprintf(js, sizeof(js), "{\"ok\":false,\"error\":\"unbekannt\"}");
  reply(tag, js);
}

static void handleLine(char* line) {
  noteActivity();
  if (line[0] == '@') { handleApi(line); return; }
  for (char* p = line; *p; p++) *p = toupper(*p);     // (SET mit Werten wird vorher behandelt)
  if      (!strcmp(line, "STREAM ON"))  { G.usbStream = true; }
  else if (!strcmp(line, "STREAM OFF")) { G.usbStream = false; }
  else if (!strcmp(line, "REC ON"))     { requestRecording(true, "usb"); }
  else if (!strcmp(line, "REC OFF"))    { requestRecording(false, "usb"); }
  else if (!strcmp(line, "SLEEP"))      { requestSleep("usb"); }
  else if (!strcmp(line, "RESTART"))    { requestRestart("usb"); }
  else if (!strcmp(line, "SETUP"))      { requestSetupMode(true, "usb"); }
  else if (!strcmp(line, "BOOTLOADER")) { requestBootloader("usb"); }
  else if (!strcmp(line, "STATUS")) {
    char js[256]; statusJson(js, sizeof(js));
    if (!G.usbStream) Serial.printf("%s\n", js);
  }
  else if (!strcmp(line, "CODE")) {
    if (!G.usbStream) Serial.printf("Einrichtungs-WLAN: %s  Code: %s  Adresse: http://192.168.4.1  "
                                    "(im Heimnetz: http://%s.local, Benutzer admin)\n", deviceId(), setupCode(), hostName());
  }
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
  if (!G.usbStream) Serial.printf("%s\n", js);
}

static void usbTask(void*) {
  static char line[1100]; size_t len = 0;
  const uint32_t frames = BLOCK_FRAMES;
  uint8_t* pkt = (uint8_t*)ps_malloc(sizeof(PacketHeader) + frames * NUM_CH * 2);
  int16_t* pcm = (int16_t*)(pkt + sizeof(PacketHeader));
  uint64_t pos = 0; uint32_t seq = 0; bool wasStreaming = false;

  for (;;) {
    // Befehle lesen
    while (Serial.available()) {
      char c = Serial.read();
      if (c == '\n' || c == '\r') {
        if (len) {
          line[len] = 0;
          if (!strncasecmp(line, "SET ", 4)) handleSet(line);
          else if (!strcasecmp(line, "GET")) { char js[1100]; settingsJson(js, sizeof(js)); if (!G.usbStream) Serial.printf("%s\n", js); }
          else handleLine(line);
          len = 0;
        }
      }
      else if (len < sizeof(line) - 1) line[len++] = c;
    }
    // Port geschlossen -> Streaming aus
    if (!Serial) G.usbStream = false;

    if (G.usbStream) {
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
