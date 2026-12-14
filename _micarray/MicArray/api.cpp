#include "api.h"
#include "config.h"
#include "shared.h"
#include "settings.h"
#include "audio.h"
#include "storage.h"
#include "calib.h"
#include "leds.h"
#include "imu_bmi160.h"
#include <WiFi.h>

static const char* tf(bool b) { return b ? "true" : "false"; }

const char* hostName() {                       // "micarray-3f2a" (für http://micarray-3f2a.local)
  static char h[32] = "";
  if (!h[0]) {
    strncpy(h, deviceId(), sizeof(h) - 1);
    for (char* p = h; *p; p++) *p = tolower(*p);
  }
  return h;
}

size_t apiStatus(char* out, size_t len) {
  char name[100], ssid[80], url[260], file[110], src[40], ip[20] = "";
  jstr(name, sizeof(name), S.name);
  String cur = G.wifiUp ? WiFi.SSID() : String("");
  jstr(ssid, sizeof(ssid), cur.c_str());
  jstr(url, sizeof(url), S.wsUrl);
  jstr(file, sizeof(file), G.recording ? G.fileName : "");
  jstr(src, sizeof(src), G.calSource);
  if (G.wifiUp) strncpy(ip, WiFi.localIP().toString().c_str(), sizeof(ip) - 1);
  int rssi = G.wifiUp ? WiFi.RSSI() : 0;
  return snprintf(out, len,
    "{\"device\":\"%s\",\"name\":%s,\"fw\":\"%s\",\"uptime\":%lu,\"batt_mv\":%u,\"usb\":%s,\"chg\":%s,\"usb_host\":%s,"
    "\"rec\":%s,\"session\":%lu,\"file\":%s,\"level\":%.1f,"
    "\"cal\":{\"ok\":%s,\"src\":%s,\"offset\":%d,\"trim\":[%.2f,%.2f,%.2f,%.2f],\"tilt\":%.2f,\"noise\":%.1f},"
    "\"cloud\":%s,\"ws_enable\":%s,\"ws_url\":%s,"
    "\"wifi\":{\"up\":%s,\"ssid\":%s,\"rssi\":%d,\"ip\":\"%s\",\"host\":\"%s.local\"},"
    "\"setup\":%s,\"ap\":\"%s\",\"ble\":%s,\"ble_linked\":%s,\"usb_stream\":%s,"
    "\"sd\":{\"ok\":%s,\"on\":%s,\"fitted\":%s,\"free_mb\":%lu,\"total_mb\":%lu}}",
    deviceId(), name, FW_VERSION, (unsigned long)(millis() / 1000), (unsigned)G.battMv, tf(G.vbus || G.usbHost), tf(G.vbus), tf(G.usbHost),
    tf(G.recording), (unsigned long)G.sessionId, file, audioLevelDbfs(),
    tf(G.calibrated), src, (int)G.calOffset, G.calTrimDb[0], G.calTrimDb[1], G.calTrimDb[2], G.calTrimDb[3],
    G.calTilt, G.noiseDbfs,
    tf(G.cloud), tf(S.wsEnable), url,
    tf(G.wifiUp), ssid, rssi, ip, hostName(),
    tf(G.setupMode), deviceId(), tf(BLE_ENABLE && S.bleEnable), tf(G.bleLinked), tf(G.usbStream),
    tf(G.sdOk), tf(S.sdEnable), tf(SD_ENABLE), (unsigned long)storageFreeMb(), (unsigned long)storageTotalMb());
}

size_t apiInfo(char* out, size_t len) {
  char name[100]; jstr(name, sizeof(name), S.name);
  return snprintf(out, len,
    "{\"device\":\"%s\",\"name\":%s,\"fw\":\"%s\",\"host\":\"%s.local\",\"ap_ssid\":\"%s\",\"setup_code\":\"%s\","
    "\"ap_ip\":\"192.168.4.1\",\"channels\":%d,\"rate\":%d,\"mic_angles\":[45,135,225,315],\"mic_radius_mm\":%d}",
    deviceId(), name, FW_VERSION, hostName(), deviceId(), setupCode(), NUM_CH, SAMPLE_RATE,
    (int)lroundf(MIC_RADIUS_M * 1000));
}

// ---------------- Einstellungen ----------------
static Settings backup;
static bool backupTaken = false;

bool apiSetOne(const char* key, const char* value, bool* restart) {
  if (!backupTaken) { backup = S; backupTaken = true; }
  return settingsSet(key, value, restart);
}

size_t apiFinishSettings(bool ok, bool restart, const char* badKey, char* out, size_t len) {
  if (!ok) {
    if (backupTaken) S = backup;                 // nichts halb übernehmen
    backupTaken = false;
    char k[60]; jstr(k, sizeof(k), badKey ? badKey : "");
    return snprintf(out, len, "{\"ok\":false,\"error\":\"Ungültiger Wert\",\"key\":%s}", k);
  }
  backupTaken = false;
  settingsSave();
  imuSetTapThreshold(S.tap);                     // sofort wirksam; LEDs lesen S laufend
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

size_t apiApplySettings(const char* enc, char* out, size_t len) {
  static char buf[1024];
  strncpy(buf, enc, sizeof(buf) - 1); buf[sizeof(buf) - 1] = 0;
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
  return apiFinishSettings(ok, restart, bad, out, len);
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
  else if (!strcmp(c, "sleep"))      { requestSleep("web");            msg = "Gerät schläft gleich"; }
  else if (!strcmp(c, "restart"))    { requestRestart("web");          msg = "Neustart"; }
  else if (!strcmp(c, "setup_on"))   { requestSetupMode(true, "web");  msg = "Einrichtungs-WLAN geöffnet"; }
  else if (!strcmp(c, "setup_off"))  { requestSetupMode(false, "web"); msg = "Einrichtungs-WLAN geschlossen"; }
  else if (!strcmp(c, "bootloader")) { requestBootloader("web");     msg = "Flash-Modus: Gerät neu verbinden und installieren"; }
  else if (!strcmp(c, "factory"))    { settingsFactoryReset(); requestRestart("Werkseinstellungen"); msg = "Werkseinstellungen, Neustart"; }
  if (!msg) return snprintf(out, len, "{\"ok\":false,\"error\":\"Unbekannter Befehl\"}");
  char m[120]; jstr(m, sizeof(m), msg);
  return snprintf(out, len, "{\"ok\":true,\"msg\":%s}", m);
}

size_t apiScan(char* out, size_t len) {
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
