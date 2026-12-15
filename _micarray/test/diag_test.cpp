// Host-Test der Selbsttest-Auswertung (apiDiag / apiDiagText) mit nachgestellten Messwerten
#include "../MicArray/settings.h"
#include "../MicArray/api.h"
#include "../MicArray/shared.h"
#include "../MicArray/audio.h"
#include <cassert>
#include <cmath>
#include <string>
#include <WiFi.h>
#include "../MicArray/health.h"
SharedState G;
void wsLinkReconfigure(uint8_t) {}
const char* deviceId() { return "MicArray-3F2A"; }
float audioLevelDbfs() { return -50; }
bool audioCalibrationArmed() { return false; }
uint32_t storageFreeMb() { return 1; } uint32_t storageTotalMb() { return 2; } const char* storageOpenFile() { return ""; }
void requestRestart(const char*) {} void requestRecording(bool, const char*) {} void requestSleep(const char*) {}
void requestSetupMode(bool, const char*) {} void requestRecalibration(const char*) {} void noteActivity() {}
void requestBootloader(const char*) {}
void ledsFlash(uint8_t, uint8_t, uint8_t, int) {} void imuSetTapThreshold(uint8_t) {} void calibForget() {}
void dlog(const char*, ...) {}

static AudioDiag A; static bool imuThere = true; static int scanN = 1; static uint8_t scanAddr = 0x68;
bool audioDiag(AudioDiag* d) { *d = A; d->running = true; return d->seq > 0; }
bool imuProbe(uint8_t* id, float a[3], bool* i) { *id = imuThere ? 0xD1 : 0xFF; a[0] = a[1] = 0; a[2] = 1; *i = false; return imuThere; }
int i2cScan(uint8_t* f, int) { if (scanN) f[0] = scanAddr; return scanN; }
static bool ledOn = false; void ledsTest() { ledOn = true; }
bool ledsTestState(int* l, int* c) { if (!ledOn) return false; *l = 1; *c = 1; return true; }
const char* ledsBlueMode() { return "an"; }
uint16_t powerAdcPinMv() { return 1950; } bool imuUpsideDown() { return false; } bool imuBusUp() { return true; }

static void base() {
  A = AudioDiag{}; A.seq = 7; A.ms = millis();
  for (int c = 0; c < NUM_CH; c++) { A.rmsDb[c] = -62 - c; A.peakDb[c] = -45; A.dc[c] = 120; }
  for (int k = 0; k < 6; k++) A.corr[k] = 0.1f;
  imuThere = true; scanN = 1; scanAddr = 0x68; ledOn = false;
}
static std::string run(const char* name, bool full = false) {
  static char js[4096]; size_t n = apiDiag(js, sizeof(js), full);
  assert(n < sizeof(js) - 1);
  FILE* f = fopen((std::string("/tmp/diag_") + name + ".json").c_str(), "w"); fputs(js, f); fclose(f);
  return js;
}
static bool has(const std::string& s, const char* x) { return s.find(x) != std::string::npos; }

int main() {
  healthBegin();
  for (int m = 0; m < M_COUNT; m++) healthSet((Mod)m, ModState::Ok);
  settingsLoad();
  base(); auto s = run("ok", true);
  assert(has(s, "\"hints\":[]") && !has(s, "\"state\":\"stumm\"") && has(s, "\"i2c\":[\"0x68\"]"));
  printf("ok-Fall: %zu Byte\n", s.size());

  base(); A.winFails[1] = 4; s = run("takt");
  assert(has(s, "\"n\":2,\"angle\":135,\"bus\":1,\"side\":\"L\",\"state\":\"kein Takt\"") && has(s, "Drahtbrücken GPIO4↔GPIO15"));

  base(); A.stuck[2] = true; A.zeroFrac[2] = 1; s = run("mic3");
  assert(has(s, "\"n\":3,\"angle\":225,\"bus\":0,\"side\":\"R\",\"state\":\"stumm\"") && has(s, "Bei Mic 3 muss L/R an 3V3"));

  base(); A.stuck[0] = A.stuck[2] = true; A.zeroFrac[0] = A.zeroFrac[2] = 1; s = run("bus0");
  assert(has(s, "Mic 1 und 3 (Daten an GPIO6) liefern nur Nullen"));

  base(); A.rmsDb[3] = 9; A.clips[3] = 3000; s = run("garbage");
  assert(has(s, "\"n\":4,\"angle\":315,\"bus\":1,\"side\":\"R\",\"state\":\"unplausibel\""));

  base(); A.clips[1] = 12; A.rmsDb[1] = -20; s = run("clip");
  assert(has(s, "\"state\":\"übersteuert\""));

  base(); A.corr[0] = 0.995f; s = run("corr");
  assert(has(s, "Mic 1 und 2 liefern fast dasselbe Signal"));

  base(); imuThere = false; scanN = 0; s = run("noimu", true);
  assert(has(s, "\"found\":false") && has(s, "am I2C-Bus antwortet gar nichts"));
  base(); imuThere = false; scanN = 1; scanAddr = 0x69; s = run("imu69", true);
  assert(has(s, "SAO an GND"));

  base(); A.ms = millis() - 5000; s = run("alt");
  assert(has(s, "\"state\":\"keine Daten\"") && has(s, "Von I2S0 kommen keine Daten"));

  base(); ledOn = true; s = run("led");
  assert(has(s, "\"led_test\":{\"active\":true,\"led\":\"LED 2 (REC, Mitte)\",\"color\":\"grün\"}"));

  // WLAN: Trenn-Grund als Text (Codes aus ESP-IDF 5.5), Hinweis erst ab 3 Fehlversuchen und nur ohne Verbindung
  char rb[40];
  assert(!strcmp(wifiReasonText(15, rb, sizeof(rb)), "Passwort falsch?") && !strcmp(wifiReasonText(204, rb, sizeof(rb)), "Passwort falsch?"));
  assert(!strcmp(wifiReasonText(201, rb, sizeof(rb)), "Netz nicht gefunden") && !strcmp(wifiReasonText(202, rb, sizeof(rb)), "Anmeldung abgelehnt"));
  assert(!strcmp(wifiReasonText(5, rb, sizeof(rb)), "Router lässt keine weiteren Geräte zu"));
  assert(!strcmp(wifiReasonText(0, rb, sizeof(rb)), "") && !strcmp(wifiReasonText(23, rb, sizeof(rb)), "Getrennt (Code 23)"));
  strcpy(S.wifiSsid, "Heim");
  base(); G.wifi.reason = 15; G.wifi.tries = 2; s = run("wlan2");
  assert(!has(s, "WLAN „Heim“"));
  base(); G.wifi.tries = 5; s = run("wlan5");
  assert(has(s, "WLAN „Heim“: Passwort falsch? – 5 Versuche"));
  base(); G.wifi.up = true; s = run("wlanup");
  assert(!has(s, "WLAN „Heim“"));
  G.wifi = WifiLink(); S.wifiSsid[0] = 0;

  static char txt[2600]; base(); A.winFails[1] = 2; apiDiagText(txt, sizeof(txt)); printf("%s", txt);
  assert(has(txt, "Mic 4") && has(txt, "Hinweis"));
  // Server-Befehle (WebSocket): nur "cmd" bzw. "type" auf oberster Ebene, oder die ganze Nachricht als JSON-Text
  auto wc = [](const char* m) { static char o[16]; return wsCommand(m, strlen(m), o, sizeof(o)) ? std::string(o) : std::string("-"); };
  assert(wc("{\"cmd\":\"start\"}") == "start" && wc(" { \"type\" : \"stop\" } ") == "stop" && wc("\"sleep\"") == "sleep");
  assert(wc("{\"type\":\"x\",\"cmd\":\"identify\"}") == "identify");           // cmd vor type
  assert(wc("{\"type\":\"log\",\"msg\":\"start\"}") == "log");                  // nur type – kein Befehl der Firmware
  assert(wc("{\"msg\":\"start\"}") == "-" && wc("{\"a\":{\"cmd\":\"start\"}}") == "-" && wc("[\"start\"]") == "-");
  assert(wc("start") == "-" && wc("{\"cmd\":\"start") == "-" && wc("") == "-" && wc("{\"cmd\":1}") == "-");
  assert(wc("{\"n\":\"a\\\"cmd\\\":\\\"start\",\"cmd\":\"stop\"}") == "stop");   // Escapes im Text davor
  assert(wc("{\"cmd\":\"ein-sehr-langer-befehl-ohne-ende\"}") == "-");          // zu lang = kein Befehl, nicht abgeschnitten
  printf("Alle Diagnose-Fälle OK\n");
}
