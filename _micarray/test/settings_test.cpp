#include "../MicArray/settings.h"
#include "../MicArray/api.h"
#include "../MicArray/shared.h"
#include <cassert>
#include <WiFi.h>
#include "../MicArray/health.h"
#include "../MicArray/link_ws.h"
SharedState G;
static uint8_t netBits = 0;
void wsLinkReconfigure(uint8_t w) { netBits |= w; }
const char* deviceId() { return "MicArray-3F2A"; }
float audioLevelDbfs() { return -50; }
bool audioCalibrationArmed() { return false; }
uint32_t storageFreeMb() { return 1; } uint32_t storageTotalMb() { return 2; } const char* storageOpenFile() { return ""; }
static int restarts = 0;
void requestRestart(const char*) { restarts++; } void requestRecording(bool, const char*) {} void requestSleep(const char*) {}
void requestSetupMode(bool, const char*) {} void requestRecalibration(const char*) {} void noteActivity() {}
void requestBootloader(const char*) {}
void ledsFlash(uint8_t, uint8_t, uint8_t, int) {} void imuSetTapThreshold(uint8_t) {} void calibForget() {}
void dlog(const char*, ...) {}
#include "../MicArray/audio.h"
bool audioDiag(AudioDiag* d) { *d = AudioDiag{}; return false; }
bool imuProbe(uint8_t* id, float a[3], bool* i) { *id = 0xD1; a[0] = a[1] = 0; a[2] = 1; *i = false; return true; }
int i2cScan(uint8_t* f, int) { f[0] = 0x68; return 1; }
void ledsTest() {} bool ledsTestState(int*, int*) { return false; } const char* ledsBlueMode() { return "an"; }
uint16_t powerAdcPinMv() { return 1950; } bool imuUpsideDown() { return false; } bool imuBusUp() { return true; }
int main() {
  healthBegin();
  settingsLoad();
  char js[2600];
  apiApplySettings("name=Raum%20%22Donau%22%20vorne&wifi_ssid=Buero+5G&wifi_pass=geheim%26x&ws_url=ws%3A%2F%2F10.0.0.5%3A9000%2Faudio&idle_min=10&tap=12&led=100&ble=0", js, sizeof(js));
  printf("1 %s\n", js);
  assert(strstr(js, "\"ok\":true") && strstr(js, "\"restart\":false"));   // BLE lief nicht -> aus braucht keinen Neustart
  assert(!strcmp(S.name, "Raum \"Donau\" vorne") && !strcmp(S.wifiSsid, "Buero 5G") && !strcmp(S.wifiPass, "geheim&x"));
  assert(S.idleMin == 10 && S.tap == 12 && S.led == 100 && S.bleMode == 0 && restarts == 0);   // BLE lief nicht: kein Neustart
  apiApplySettings("ble=2", js, sizeof(js)); assert(S.bleMode == 2 && restarts == 1 && strstr(js, "\"restart\":true"));
  apiApplySettings("ble=1", js, sizeof(js)); assert(S.bleMode == 0 && restarts == 1);   // Seite von 2.4.1–2.4.2: "automatisch" -> aus
  apiApplySettings("ble=true", js, sizeof(js)); assert(S.bleMode == 2 && restarts == 2);   // Seite bis 2.4.0: Schalter an -> an
  apiApplySettings("ble=aus", js, sizeof(js)); assert(S.bleMode == 0);
  assert(!bleWanted(1) && bleWanted(2) && !bleWanted(0));             // "automatisch" gibt es nicht mehr
  apiApplySettings("ble=7", js, sizeof(js)); assert(strstr(js, "\"ok\":false") && S.bleMode == 0);  // ungültig: abgelehnt
  apiApplySettings("led=30&tap=99", js, sizeof(js));
  printf("2 %s\n", js);
  assert(strstr(js, "\"ok\":false") && strstr(js, "\"key\":\"tap\"") && S.led == 100 && S.tap == 12);   // nichts halb übernommen
  apiApplySettings("ws_url=http%3A%2F%2Fx", js, sizeof(js)); assert(strstr(js, "\"ok\":false"));
  apiApplySettings("admin_pass=123", js, sizeof(js)); assert(strstr(js, "\"ok\":false"));            // zu kurz
  apiApplySettings("wifi_pass=&admin_pass=", js, sizeof(js)); assert(strstr(js, "\"ok\":true") && !strcmp(S.wifiPass, "geheim&x"));  // leer = unverändert
  apiApplySettings("touch=21", js, sizeof(js)); assert(strstr(js, "\"ok\":false") && S.touch == TOUCH_THRESHOLD);   // 0..20 %
  apiApplySettings("touch=0", js, sizeof(js)); assert(strstr(js, "\"restart\":false") && S.touch == 0);       // aus, ohne Neustart
  apiApplySettings("touch=5", js, sizeof(js)); assert(S.touch == 5);
  // „Mit WLAN verbinden“ (2.6): ab Werk an, aus = Station aus, Zugangsdaten bleiben, wirkt ohne Neustart, bleibt gespeichert
  assert(S.wifiOn && wifiStationOn());
  netBits = 0; apiApplySettings("wifi_on=0", js, sizeof(js));
  assert(strstr(js, "\"restart\":false") && !S.wifiOn && !wifiStationOn() && wifiConfigured() && (netBits & NET_WIFI));
  assert(!strcmp(S.wifiSsid, "Buero 5G") && !strcmp(S.wifiPass, "geheim&x"));   // gespeichert: siehe wlan_ausschalten
  settingsJson(js, sizeof(js)); assert(strstr(js, "\"wifi_on\":false"));
  netBits = 0; apiApplySettings("wifi_on=1", js, sizeof(js)); assert(S.wifiOn && wifiStationOn() && (netBits & NET_WIFI));
  netBits = 0; apiApplySettings("wifi_on=1", js, sizeof(js)); assert(!netBits);   // unverändert: nichts neu verbinden
  settingsMarkTouchSeen(); assert(S.touchSeen);                     // gespeichert wird es im Start-Simulator geprüft
  settingsJson(js, sizeof(js)); printf("3 %s\n", js);
  assert(strstr(js, "\"touch\":5") && !strstr(js, "tseen"));
  assert(strstr(js, "\"name\":\"Raum \\\"Donau\\\" vorne\"") && !strstr(js, "geheim"));
  char h[64], p[64]; uint16_t port; bool ssl;
  assert(parseWsUrl("wss://cloud.example.com/v1/audio", h, 64, &port, p, 64, &ssl) && ssl && port == 443 && !strcmp(h, "cloud.example.com") && !strcmp(p, "/v1/audio"));
  assert(parseWsUrl("ws://192.168.1.50:8765", h, 64, &port, p, 64, &ssl) && !ssl && port == 8765 && !strcmp(p, "/"));
  assert(!parseWsUrl("ws://:80/x", h, 64, &port, p, 64, &ssl));
  printf("Code %s, Admin %s\n", setupCode(), adminPassword());
  assert(strlen(setupCode()) == 8);
  apiCommand("gibtsnicht", js, sizeof(js)); assert(strstr(js, "\"ok\":false"));
  apiCommand("identify", js, sizeof(js)); printf("4 %s\n", js);
  apiInfo(js, sizeof(js)); printf("5 %s\n", js);
  apiStatus(js, sizeof(js)); printf("6 %s\n", js);
  printf("ALLES OK\n");
}
