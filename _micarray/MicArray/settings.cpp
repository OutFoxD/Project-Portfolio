#include "settings.h"
#include "shared.h"
#include "config.h"
#include <Preferences.h>

Settings S;

static void copyStr(char* dst, size_t n, const char* src) {
  strncpy(dst, src ? src : "", n - 1);
  dst[n - 1] = 0;
}

void settingsDefaults() {
  memset(&S, 0, sizeof(S));
  copyStr(S.name, sizeof(S.name), "");
  copyStr(S.wifiSsid, sizeof(S.wifiSsid), WIFI_SSID);
  copyStr(S.wifiPass, sizeof(S.wifiPass), WIFI_PASS);
  S.wsEnable = true;
  copyStr(S.wsUrl, sizeof(S.wsUrl), WS_URL);
  S.bleMode = BLE_ENABLE ? 1 : 0;
  S.sdEnable = true;
  S.calEnable = CAL_ENABLE;
  S.recOnUsb = START_REC_ON_USB;
  S.idleMin = INACTIVITY_MIN;
  S.tap = TAP_THRESHOLD;
  S.led = LED_BRIGHTNESS;
  S.onboardLed = true;
  S.onboardBright = ONBOARD_LED_BRIGHTNESS;
  copyStr(S.tz, sizeof(S.tz), TZ_INFO);
  S.touch = TOUCH_THRESHOLD;
}

// Strings nur lesen, wenn vorhanden (sonst meldet Preferences einen Fehler im Log)
static void getS(Preferences& p, const char* key, char* buf, size_t len) {
  if (p.isKey(key)) p.getString(key, buf, len);
}

void settingsLoad() {
  settingsDefaults();
  Preferences p;
  if (!p.begin("cfg", true)) return;            // noch nie gespeichert -> Voreinstellungen
  getS(p, "name", S.name, sizeof(S.name));
  getS(p, "ssid", S.wifiSsid, sizeof(S.wifiSsid));
  getS(p, "wpass", S.wifiPass, sizeof(S.wifiPass));
  S.wsEnable = p.getBool("ws_en", S.wsEnable);
  getS(p, "ws_url", S.wsUrl, sizeof(S.wsUrl));
  getS(p, "ws_tok", S.wsToken, sizeof(S.wsToken));
  if (p.isKey("blemode")) S.bleMode = p.getUChar("blemode", S.bleMode);
  else if (p.isKey("ble")) S.bleMode = p.getBool("ble", true) ? 1 : 0;    // bis 2.4.0: an/aus -> an wird "automatisch"
  if (S.bleMode > 2) S.bleMode = 1;
  S.sdEnable = p.getBool("sd", S.sdEnable);
  S.calEnable = p.getBool("cal", S.calEnable);
  S.recOnUsb = p.getBool("recusb", S.recOnUsb);
  S.idleMin = p.getUShort("idle", S.idleMin);
  S.tap = p.getUChar("tap", S.tap);
  S.led = p.getUChar("led", S.led);
  S.onboardLed = p.getBool("obled", S.onboardLed);
  S.onboardBright = p.getUChar("obbr", S.onboardBright);
  getS(p, "tz", S.tz, sizeof(S.tz));
  getS(p, "admin", S.adminPass, sizeof(S.adminPass));
  S.bench = p.getBool("bench", S.bench);
  S.touch = p.getUChar("touch", S.touch);
  S.touchSeen = p.getBool("tseen", S.touchSeen);
  p.end();
}

void settingsSave() {
  Preferences p;
  p.begin("cfg", false);
  p.putString("name", S.name);
  p.putString("ssid", S.wifiSsid);
  p.putString("wpass", S.wifiPass);
  p.putBool("ws_en", S.wsEnable);
  p.putString("ws_url", S.wsUrl);
  p.putString("ws_tok", S.wsToken);
  p.putUChar("blemode", S.bleMode);
  p.putBool("sd", S.sdEnable);
  p.putBool("cal", S.calEnable);
  p.putBool("recusb", S.recOnUsb);
  p.putUShort("idle", S.idleMin);
  p.putUChar("tap", S.tap);
  p.putUChar("led", S.led);
  p.putBool("obled", S.onboardLed);
  p.putUChar("obbr", S.onboardBright);
  p.putString("tz", S.tz);
  p.putString("admin", S.adminPass);
  p.putBool("bench", S.bench);
  p.putUChar("touch", S.touch);
  p.putBool("tseen", S.touchSeen);
  p.end();
}

void settingsMarkTouchSeen() {
  S.touchSeen = true;
  Preferences p;
  if (!p.begin("cfg", false)) return;
  p.putBool("tseen", true);
  p.end();
}

void settingsFactoryReset() {
  Preferences p;
  p.begin("cfg", false);
  p.clear();
  p.end();
  settingsDefaults();
}

static bool toBool(const char* v) {
  return v && (!strcmp(v, "1") || !strcasecmp(v, "true") || !strcasecmp(v, "on") || !strcasecmp(v, "ja"));
}
static bool toInt(const char* v, long lo, long hi, long* out) {
  if (!v || !*v) return false;
  char* end; long x = strtol(v, &end, 10);
  if (*end || x < lo || x > hi) return false;
  *out = x; return true;
}

bool settingsSet(const char* k, const char* v, bool* restart) {
  long x;
  bool rs = false;
  if (!v) v = "";
  if      (!strcmp(k, "name"))      { copyStr(S.name, sizeof(S.name), v); }
  else if (!strcmp(k, "wifi_ssid")) { copyStr(S.wifiSsid, sizeof(S.wifiSsid), v); }
  else if (!strcmp(k, "wifi_pass")) { if (!*v) return true;            // leer = unverändert
                                      copyStr(S.wifiPass, sizeof(S.wifiPass), v); }
  else if (!strcmp(k, "ws_enable")) { S.wsEnable = toBool(v); }
  else if (!strcmp(k, "ws_url"))    { char h[64], pa[64]; uint16_t po; bool ssl;
                                      if (*v && !parseWsUrl(v, h, sizeof(h), &po, pa, sizeof(pa), &ssl)) return false;
                                      copyStr(S.wsUrl, sizeof(S.wsUrl), v); }
  else if (!strcmp(k, "ws_token"))  { copyStr(S.wsToken, sizeof(S.wsToken), v); }
  else if (!strcmp(k, "ble")) {                // 0 aus, 1 automatisch, 2 immer (alte Seiten schicken 1/0 bzw. true/false)
    long m;
    if (!strcasecmp(v, "immer")) m = 2;
    else if (!strcasecmp(v, "auto") || !strcasecmp(v, "automatisch")) m = 1;
    else if (!strcasecmp(v, "true") || !strcasecmp(v, "on") || !strcasecmp(v, "ja")) m = 1;
    else if (!strcasecmp(v, "false") || !strcasecmp(v, "off") || !strcasecmp(v, "nein") || !strcasecmp(v, "aus")) m = 0;
    else if (!toInt(v, 0, 2, &m)) return false;
    S.bleMode = (uint8_t)m;
    rs = bleWanted(S.bleMode) != (G.bleState == 1);   // nur das braucht einen Neustart – und nur, wenn sich etwas ändert
  }
  else if (!strcmp(k, "sd"))        { S.sdEnable = toBool(v); }
  else if (!strcmp(k, "cal"))       { S.calEnable = toBool(v); }
  else if (!strcmp(k, "rec_on_usb")){ S.recOnUsb = toBool(v); }
  else if (!strcmp(k, "idle_min"))  { if (!toInt(v, 0, 240, &x)) return false; S.idleMin = x; }
  else if (!strcmp(k, "tap"))       { if (!toInt(v, 4, 20, &x)) return false; S.tap = x; }
  else if (!strcmp(k, "led"))       { if (!toInt(v, 0, 255, &x)) return false; S.led = x; }
  else if (!strcmp(k, "onboard_led")) { S.onboardLed = toBool(v); }
  else if (!strcmp(k, "bench"))     { S.bench = toBool(v); }
  else if (!strcmp(k, "touch"))     { if (!toInt(v, 0, 20, &x)) return false; S.touch = x; }
  else if (!strcmp(k, "onboard_bright")) { if (!toInt(v, 0, 255, &x)) return false; S.onboardBright = x; }
  else if (!strcmp(k, "tz"))        { if (!*v) return false; copyStr(S.tz, sizeof(S.tz), v); }
  else if (!strcmp(k, "admin_pass")){ if (!*v) return true;            // leer = unverändert
                                      if (strlen(v) < 6) return false;
                                      copyStr(S.adminPass, sizeof(S.adminPass), v); }
  else return false;
  if (restart && rs) *restart = true;
  return true;
}

// JSON-String sicher ausgeben
size_t jstr(char* out, size_t len, const char* s) {
  size_t n = 0;
  auto put = [&](char c) { if (n + 1 < len) out[n] = c; n++; };
  put('"');
  for (const char* p = s; *p; p++) {
    unsigned char c = *p;
    if (c == '"' || c == '\\') { put('\\'); put(c); }
    else if (c < 0x20) { char e[8]; snprintf(e, sizeof(e), "\\u%04x", c); for (char* q = e; *q; q++) put(*q); }
    else put(c);
  }
  put('"');
  if (len) out[n < len ? n : len - 1] = 0;
  return n;
}

size_t settingsJson(char* out, size_t len) {
  char a[100], b[80], c[260], d[140], e[100];
  jstr(a, sizeof(a), S.name); jstr(b, sizeof(b), S.wifiSsid); jstr(c, sizeof(c), S.wsUrl);
  jstr(d, sizeof(d), S.wsToken); jstr(e, sizeof(e), S.tz);
  return snprintf(out, len,
    "{\"name\":%s,\"wifi_ssid\":%s,\"wifi_pass_set\":%s,\"ws_enable\":%s,\"ws_url\":%s,\"ws_token\":%s,"
    "\"ble\":%u,\"sd\":%s,\"cal\":%s,\"rec_on_usb\":%s,\"idle_min\":%u,\"tap\":%u,\"led\":%u,"
    "\"onboard_led\":%s,\"onboard_bright\":%u,\"tz\":%s,\"admin_pass_set\":%s,\"bench\":%s,\"touch\":%u}",
    a, b, S.wifiPass[0] ? "true" : "false", S.wsEnable ? "true" : "false", c, d,
    (unsigned)S.bleMode, S.sdEnable ? "true" : "false", S.calEnable ? "true" : "false",
    S.recOnUsb ? "true" : "false", (unsigned)S.idleMin, (unsigned)S.tap, (unsigned)S.led,
    S.onboardLed ? "true" : "false", (unsigned)S.onboardBright, e, S.adminPass[0] ? "true" : "false",
    S.bench ? "true" : "false", (unsigned)S.touch);
}

const char* setupCode() {
  static char code[12] = "";
  if (!code[0]) {
    uint64_t mac = ESP.getEfuseMac();
    uint32_t h = 2166136261u;                       // FNV-1a über MAC + Salz
    const char* salt = "MicArray-Einrichtung";
    for (int i = 0; i < 6; i++) { h ^= (uint8_t)(mac >> (8 * i)); h *= 16777619u; }
    for (const char* p = salt; *p; p++) { h ^= (uint8_t)*p; h *= 16777619u; }
    snprintf(code, sizeof(code), "%08lu", (unsigned long)(h % 100000000UL));
  }
  return code;
}

const char* adminPassword() { return S.adminPass[0] ? S.adminPass : setupCode(); }
bool wifiConfigured() { return S.wifiSsid[0] != 0; }

bool parseWsUrl(const char* url, char* host, size_t hostLen, uint16_t* port, char* path, size_t pathLen, bool* ssl) {
  const char* p = url;
  if (!strncmp(p, "wss://", 6)) { *ssl = true; p += 6; *port = 443; }
  else if (!strncmp(p, "ws://", 5)) { *ssl = false; p += 5; *port = 80; }
  else return false;
  const char* slash = strchr(p, '/');
  const char* hostEnd = slash ? slash : p + strlen(p);
  const char* colon = (const char*)memchr(p, ':', hostEnd - p);
  size_t hl = (colon ? colon : hostEnd) - p;
  if (hl == 0 || hl >= hostLen) return false;
  memcpy(host, p, hl); host[hl] = 0;
  if (colon) {
    long x = strtol(colon + 1, nullptr, 10);
    if (x <= 0 || x > 65535) return false;
    *port = (uint16_t)x;
  }
  const char* pth = slash ? slash : "/";
  if (strlen(pth) >= pathLen) return false;
  strcpy(path, pth);
  return true;
}
bool bleWanted(uint8_t mode) { return BLE_ENABLE && (mode == 2 || (mode == 1 && !wifiConfigured())); }

