// =====================================================================
//  Start-Simulator: die ganze Firmware läuft auf dem PC, Bauteile fehlen oder versagen auf Wunsch.
//
//  Ein Aufruf = ein Start des Geräts. setup() und loop() laufen wie auf dem ESP, die Aufgaben (FreeRTOS)
//  als Threads, die Zeit läuft SIM_SPEED-mal schneller. Am Ende steht eine Zeile
//     SIM-RESULT: ran|crash|restart|sleep …
//  Der RTC-Speicher (Startwächter) wird zwischen den Starts in SIM_RTC gerettet, die Einstellungen in SIM_NVS.
//  Die Abläufe mit mehreren Starts stehen in run.py.
//
//  Umgebung:
//   SIM_FAIL   kommagetrennt, z. B. "no_imu,ble_fail,batt:3300"   (siehe mock/*.h und unten)
//   SIM_RESET  poweron|panic|task_wdt|brownout|sw|deepsleep|ext|usb   (Grund des Starts)
//   SIM_WAKE   none|tap|vbus|timer|touch                               (nach Tiefschlaf)
//   SIM_RUN_MS so lange (virtuell, ab Ende von setup) laufen, dann "ran"   (Standard 4000)
//   SIM_CMDS   Befehle an die COM-Buchse, ms ab Ende von setup: "1500:@diag full|3000:GUARD_CLEAR"
//              "WSRX <text>" = Nachricht vom WebSocket-Server (Antworten des Geräts: "@wstx <text>")
//   SIM_FW     Firmware-Kennung (ELF-SHA256), Standard 5e1f…
// =====================================================================
#include <Arduino.h>
#include "config.h"
#include <Wire.h>
#include <WiFi.h>
#include <BLEDevice.h>
#include <Preferences.h>
#include <SD.h>
#include <Update.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <esp_sleep.h>
#include <esp_app_desc.h>
#include <driver/i2s_std.h>
#include <WebServer.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>
#include <unistd.h>

void setup();
void loop();

// ---------------- Einstellungen des Laufs ----------------
static std::map<std::string, std::string> fails;
static double SPEED = 50;
static uint32_t runMs = 4000;
static std::string rtcFile, nvsFile, resetName = "poweron", wakeName = "none", fwId;
static auto t0 = std::chrono::steady_clock::now();
static std::mutex endMx;
static std::atomic<bool> ending{false};

static const char* envOr(const char* k, const char* d) { const char* v = getenv(k); return v && *v ? v : d; }
bool sim_fail(const char* w) { return fails.count(w) > 0; }
long sim_param(const char* w, long d) { auto it = fails.find(w); return it == fails.end() || it->second.empty() ? d : atol(it->second.c_str()); }
static std::string sim_str(const char* w) { auto it = fails.find(w); return it == fails.end() ? std::string() : it->second; }

uint64_t sim_micros() {
  auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
  return (uint64_t)(us * SPEED);
}
uint32_t sim_millis() { return (uint32_t)(sim_micros() / 1000); }
void sim_sleep_ms(uint32_t ms) {
  if (!ms) { std::this_thread::yield(); return; }
  std::this_thread::sleep_for(std::chrono::microseconds((long)(ms * 1000.0 / SPEED) + 1));
}

// ---------------- RTC-Speicher ----------------
static char rtcAnchor1 RTC_NOINIT_ATTR;                // Abschnitte gibt es so immer (auch ohne RTC-Variablen)
static char rtcAnchor2 RTC_DATA_ATTR = 0;
extern "C" char __start_rtcmem[], __stop_rtcmem[];      // RTC_NOINIT_ATTR: beim Einschalten Zufall
extern "C" char __start_rtcdata[], __stop_rtcdata[];    // RTC_DATA_ATTR: beim Einschalten Anfangswerte
__attribute__((no_sanitize_address)) static void rtcCopy(char* dst, const char* src, size_t n) {
  for (size_t i = 0; i < n; i++) dst[i] = src[i];
}
static size_t rtcN1() { return __stop_rtcmem - __start_rtcmem; }
static size_t rtcN2() { return __stop_rtcdata - __start_rtcdata; }
static void rtcLoad() {
  size_t n1 = rtcN1(), n2 = rtcN2();
  std::vector<char> b(n1 + n2);
  FILE* f = rtcFile.empty() ? nullptr : fopen(rtcFile.c_str(), "rb");
  bool have = f && fread(b.data(), 1, n1 + n2, f) == n1 + n2;
  if (f) fclose(f);
  if (resetName == "poweron" || !have) {        // Einschalten: RTC-Speicher enthält Zufall, RTC_DATA die Anfangswerte
    for (size_t i = 0; i < n1; i++) b[i] = (char)rand();
    rtcCopy(__start_rtcmem, b.data(), n1);
    return;
  }
  rtcCopy(__start_rtcmem, b.data(), n1);
  rtcCopy(__start_rtcdata, b.data() + n1, n2);
}
static void rtcSave() {
  if (rtcFile.empty()) return;
  size_t n1 = rtcN1(), n2 = rtcN2();
  std::vector<char> b(n1 + n2);
  rtcCopy(b.data(), __start_rtcmem, n1);
  rtcCopy(b.data() + n1, __start_rtcdata, n2);
  FILE* f = fopen(rtcFile.c_str(), "wb");
  if (f) { fwrite(b.data(), 1, n1 + n2, f); fclose(f); }
}

// ---------------- Tödliche Signale ----------------
// Stürzt das Programm wirklich ab (Speicherfehler), darf der Lauf nicht noch als "ran" enden, während der
// Sanitizer seinen Bericht schreibt.
#include <signal.h>
static std::atomic<bool> dying{false};
static struct sigaction oldAct[32];
static void preHandler(int sig, siginfo_t* si, void* uc) {
  dying = true;
  struct sigaction& o = oldAct[sig];
  if (o.sa_flags & SA_SIGINFO) o.sa_sigaction(sig, si, uc);
  else if (o.sa_handler != SIG_DFL && o.sa_handler != SIG_IGN) o.sa_handler(sig);
  else { signal(sig, SIG_DFL); raise(sig); }
}
static void hookSignals() {
  for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT}) {
    struct sigaction a = {}; a.sa_sigaction = preHandler; a.sa_flags = SA_SIGINFO | SA_ONSTACK; sigemptyset(&a.sa_mask);
    sigaction(sig, &a, &oldAct[sig]);
  }
}

// ---------------- Ende eines Starts ----------------
static const char* RESET_NAMES[] = {"unknown", "poweron", "ext", "sw", "panic", "int_wdt", "task_wdt", "wdt", "deepsleep", "brownout", "sdio", "usb"};
static void finish(const char* line) {
  if (dying) for (;;) pause();
  std::lock_guard<std::mutex> l(endMx);
  if (ending.exchange(true)) { for (;;) pause(); }
  rtcSave();
  fflush(stdout);
  printf("\nSIM-RESULT: %s t=%u\n", line, sim_millis());
  fflush(stdout);
  _exit(0);
}
void sim_crash(int reason, const char* why) {
  char b[200]; snprintf(b, sizeof(b), "crash %s (%s)", RESET_NAMES[reason], why);
  finish(b);
  for (;;) {}
}
static uint64_t sleepMask = 0; static bool sleepTimer = false, sleepTouch = false;
void sim_end(const char* how) {
  char b[160];
  if (!strcmp(how, "sleep")) snprintf(b, sizeof(b), "sleep wake_mask=0x%llx timer=%d touch=%d", (unsigned long long)sleepMask, sleepTimer, sleepTouch);
  else snprintf(b, sizeof(b), "%s", how);
  finish(b);
  for (;;) {}
}

// ---------------- Watchdog + Laufzeit ----------------
// Der Watchdog schlägt nur zu, wenn loop() 5 s (virtuell) UND 0,4 s echte Zeit nicht vorbeikam – ein kurz
// ausgebremster Rechner (Test auf GitHub) löst so keinen falschen Neustart aus, ein echter Hänger schon.
static std::atomic<bool> wdtOn{false};
static std::atomic<uint32_t> wdtFeed{0};
static std::atomic<int64_t> wdtFeedReal{0};
static int64_t realMs() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
void sim_wdt_enable(bool on) { wdtOn = on; wdtFeed = sim_millis(); wdtFeedReal = realMs(); }
void sim_wdt_feed() { wdtFeed = sim_millis(); wdtFeedReal = realMs(); }
void enableLoopWDT() { sim_wdt_enable(true); }
void disableLoopWDT() { sim_wdt_enable(false); }
void feedLoopWDT() { sim_wdt_feed(); }
// Ende erst, wenn alle Befehle gelesen sind und die Antwort Zeit hatte (auch auf einem langsamen Rechner)
static std::atomic<int64_t> lastCmdReal{0};
static std::atomic<int64_t> setupDone{-1};          // virtuelle Zeit, zu der setup() fertig war
static bool cmdsDone();
static void monitor() {
  long crashAt = sim_param("crash_at", -1);
  for (;;) {
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    uint32_t now = sim_millis();
    if (wdtOn && now - wdtFeed > 5000 && realMs() - wdtFeedReal > 400) sim_crash(ESP_RST_TASK_WDT, "Watchdog: loopTask hängt");
    if (crashAt >= 0 && now >= (uint32_t)crashAt) sim_crash(ESP_RST_PANIC, "Absturz zur Laufzeit");
    // Laufzeit und Befehle zählen ab dem Ende von setup() – so hängt nichts davon ab, wie schnell der Rechner ist
    if (setupDone >= 0 && now >= setupDone + runMs && cmdsDone()) sim_end("ran");
  }
}

// ---------------- Aufgaben ----------------
struct TaskExit {};
struct SimTask {
  std::string name; std::mutex m; std::condition_variable cv; uint32_t notify = 0; std::atomic<bool> alive{true};
};
static thread_local SimTask* self = nullptr;
static SimTask loopTask{"loopTask"};
static std::mutex tasksMx;
static std::vector<SimTask*> tasks;
void* sim_task_self() { return self ? self : &loopTask; }
void* sim_task_find(const char* name) {
  if (!strcmp(name, "loopTask")) return &loopTask;
  std::lock_guard<std::mutex> l(tasksMx);
  for (SimTask* t : tasks) if (t->alive && t->name == name) return t;
  return nullptr;
}
void* sim_task_create(void (*fn)(void*), void* arg, const char* name) {
  SimTask* t = new SimTask(); t->name = name ? name : "?";
  { std::lock_guard<std::mutex> l(tasksMx); tasks.push_back(t); }
  std::thread([t, fn, arg]() {
    self = t;
    try { fn(arg); } catch (TaskExit&) { t->alive = false; return; }
    char b[80]; snprintf(b, sizeof(b), "Task \"%s\" kehrte zurück", t->name.c_str());
    sim_crash(ESP_RST_PANIC, b);                 // auf dem ESP ein Absturz
  }).detach();
  return t;
}
void sim_task_exit() { throw TaskExit{}; }
void sim_notify_give(void* h) {
  SimTask* t = (SimTask*)h; if (!t) return;
  { std::lock_guard<std::mutex> l(t->m); t->notify++; } t->cv.notify_all();
}
uint32_t sim_notify_take(bool clear, uint32_t ticks) {
  SimTask* t = (SimTask*)sim_task_self();
  std::unique_lock<std::mutex> l(t->m);
  auto ok = [&] { return t->notify > 0; };
  if (ticks == portMAX_DELAY) t->cv.wait(l, ok);
  else t->cv.wait_for(l, std::chrono::microseconds((long)(ticks * 1000.0 / SPEED) + 1), ok);
  uint32_t v = t->notify;
  if (v) t->notify = clear ? 0 : v - 1;
  return v;
}
void* sim_mutex_create() { return new std::timed_mutex(); }
bool sim_mutex_take(void* m, uint32_t ticks) {
  auto* x = (std::timed_mutex*)m;
  if (!x) sim_crash(ESP_RST_PANIC, "xSemaphoreTake(NULL)");     // auf dem ESP: assert -> Absturz
  if (ticks == portMAX_DELAY) { x->lock(); return true; }
  return x->try_lock_for(std::chrono::microseconds((long)(ticks * 1000.0 / SPEED) + 1));
}
void sim_mutex_give(void* m) { if (m) ((std::timed_mutex*)m)->unlock(); }
static std::recursive_mutex critMx;
void sim_critical(bool enter) { if (enter) critMx.lock(); else critMx.unlock(); }

// ---------------- Serielle Schnittstellen ----------------
HWCDC Serial; HardwareSerial Serial0; EspClass ESP;
static std::mutex outMx;
void sim_out(int port, const char* s, size_t n) {
  if (port == 1 && !getenv("SIM_USBLOG")) return;          // dlog schreibt an beide Buchsen – COM genügt
  std::lock_guard<std::mutex> l(outMx);
  fwrite(s, 1, n, stdout);
}
struct Cmd { uint32_t at; std::string text; };
static std::vector<Cmd> cmds; static size_t cmdIdx = 0; static std::string inBuf; static std::mutex inMx;
// Eine Zeile gilt erst als erledigt, wenn die Firmware danach wieder nach Eingaben fragt (available()): dann hat sie
// die Zeile ausgeführt. Nur "alles gelesen" reichte nicht – auf einem langsamen Rechner (GitHub) endete der Lauf
// manchmal, bevor ein gelesener Befehl ausgeführt war (z. B. "@set ble=0" ohne Neustart, seit 2.4.1 gelegentlich).
static bool lineOpen = false;
// Simulierte HTTP-Anfragen (siehe mock/WebServer.h): kommen aus SIM_CMDS, der Web-Task holt sie ab
static std::vector<SimHttpReq> httpQ; static int httpPending = 0; static std::atomic<bool> httpAp{false};
static std::string urlDec(const std::string& x) {
  std::string o;
  for (size_t i = 0; i < x.size(); i++) {
    if (x[i] == '+') o += ' ';
    else if (x[i] == '%' && i + 2 < x.size()) { o += (char)strtol(x.substr(i + 1, 2).c_str(), nullptr, 16); i += 2; }
    else o += x[i];
  }
  return o;
}
// Simulierte Nachrichten vom WebSocket-Server ("WSRX <text>" in SIM_CMDS), zugestellt in WebSocketsClient::loop()
static std::vector<std::string> wsQ; static std::mutex wsMx;
bool simWsTake(std::string& out) {
  std::lock_guard<std::mutex> l(wsMx);
  if (wsQ.empty()) return false;
  out = wsQ.front(); wsQ.erase(wsQ.begin()); return true;
}
void simWsSent(const char* t) {
  std::lock_guard<std::mutex> l(outMx);
  fprintf(stdout, "@wstx %s\n", t);
}
static void queueCmd(const std::string& t) {           // inMx gehalten
  if (t.rfind("WSRX ", 0) == 0) { std::lock_guard<std::mutex> l(wsMx); wsQ.push_back(t.substr(5)); return; }
  if (t.rfind("HTTP ", 0) != 0) { inBuf += t + "\n"; return; }
  SimHttpReq r; std::vector<std::string> w; size_t a = 5;
  while (a < t.size()) { size_t b = t.find(' ', a); if (b == std::string::npos) b = t.size(); if (b > a) w.push_back(t.substr(a, b - a)); a = b + 1; }
  if (w.size() < 2) return;
  r.method = w[0];
  std::string p = w[1]; size_t q = p.find('?');
  r.path = p.substr(0, q);
  if (q != std::string::npos)
    for (size_t i = q + 1; i < p.size();) {
      size_t e = p.find('&', i); if (e == std::string::npos) e = p.size();
      std::string kv = p.substr(i, e - i); size_t eq = kv.find('=');
      if (!kv.empty()) r.args.push_back({urlDec(kv.substr(0, eq)), eq == std::string::npos ? "" : urlDec(kv.substr(eq + 1))});
      i = e + 1;
    }
  for (size_t i = 2; i < w.size(); i++) {
    if (w[i] == "hdr") r.hdr = true; else if (w[i] == "ap") r.ap = true;
    else if (w[i] == "noauth") r.auth = false; else if (w[i] == "upload") r.upload = true;
  }
  httpQ.push_back(r); httpPending++;
}
bool sim_http_take(SimHttpReq& r) {
  std::lock_guard<std::mutex> l(inMx);
  while (setupDone >= 0 && cmdIdx < cmds.size() && sim_millis() >= setupDone + cmds[cmdIdx].at) queueCmd(cmds[cmdIdx++].text);
  if (httpQ.empty()) return false;
  r = httpQ.front(); httpQ.erase(httpQ.begin());
  return true;
}
void sim_http_done() { std::lock_guard<std::mutex> l(inMx); httpPending--; lastCmdReal = realMs(); }
void sim_http_via_ap(bool on) { httpAp = on; }
bool sim_http_is_ap() { return httpAp; }
int sim_in(int port) {
  if (port != 0) return -1;
  std::lock_guard<std::mutex> l(inMx);
  while (setupDone >= 0 && cmdIdx < cmds.size() && sim_millis() >= setupDone + cmds[cmdIdx].at) queueCmd(cmds[cmdIdx++].text);
  if (inBuf.empty()) return -1;
  int c = (unsigned char)inBuf[0]; inBuf.erase(0, 1);
  if (c == '\n') lineOpen = true;
  lastCmdReal = realMs();
  return c;
}
static bool cmdsDone() {
  std::lock_guard<std::mutex> l(inMx);
  return cmdIdx == cmds.size() && inBuf.empty() && !lineOpen && httpPending == 0 && realMs() - lastCmdReal > 250;
}
int SimSerial::available() { if (port_ != 0) return 0; std::lock_guard<std::mutex> l(inMx);
  while (setupDone >= 0 && cmdIdx < cmds.size() && sim_millis() >= setupDone + cmds[cmdIdx].at) queueCmd(cmds[cmdIdx++].text);
  if (lineOpen) { lineOpen = false; lastCmdReal = realMs(); }   // Zeile ausgeführt: ab jetzt zählen die 250 ms
  return (int)inBuf.size(); }
int SimSerial::read() { return sim_in(port_); }
bool sim_usb_host() { return sim_param("usbhost", 1) != 0; }

// ---------------- Pins und ADC ----------------
static int pulls[64];
void sim_pull(int pin, int mode) { if (pin >= 0 && pin < 64) pulls[pin] = mode; }
int gpio_pulldown_en(gpio_num_t p) { sim_pull(p, 2); return 0; }
int gpio_pulldown_dis(gpio_num_t p) { if (pulls[p] == 2) sim_pull(p, 0); return 0; }
int gpio_pullup_en(gpio_num_t p) { sim_pull(p, 1); return 0; }
int gpio_pullup_dis(gpio_num_t p) { if (pulls[p] == 1) sim_pull(p, 0); return 0; }
// Zeit ab Ende von setup (während des Starts: -1) und Zeitfenster "start+dauer/start+dauer…"
static long relMs() { return setupDone >= 0 ? (long)sim_millis() - (long)setupDone : -1; }
static bool inWindows(const char* key) {
  std::string v = sim_str(key); long r = relMs();
  for (size_t a = 0; a < v.size();) {
    size_t b = v.find('/', a); if (b == std::string::npos) b = v.size();
    std::string e = v.substr(a, b - a); size_t p = e.find('+');
    if (p != std::string::npos) { long s = atol(e.substr(0, p).c_str()), d = atol(e.substr(p + 1).c_str()); if (r >= s && r < s + d) return true; }
    a = b + 1;
  }
  return false;
}
int sim_digital(int pin) {
  if (pin == 0) return sim_fail("boot_stuck") || inWindows("boot") ? 0 : 1;   // BOOT-Taste (Pull-up auf dem Board)
  if (pin == 2) return sim_fail("vbus") ? 1 : 0;                     // Ladegerät (TP4056 IN+/2)
  if (pin == 10) {                                                   // INT1 des BMI160
    if (sim_fail("tap_now")) return 1;
    if (sim_fail("no_imu") && pulls[pin] != 2) return rand() & 1;    // offen
    return 0;
  }
  return 0;
}
uint32_t sim_adc_mv(int pin) {
  if (sim_fail("adc_hang")) for (;;) sim_sleep_ms(100);              // ADC antwortet nie (z. B. im Emulator)
  if (pin != 1) return 0;
  bool pd = pulls[1] == 2;
  if (sim_fail("adc_float")) return pd ? 4 : 1500 + rand() % 300;    // offener Pin: rauscht, Pull-down zieht auf 0
  if (sim_fail("nobatt")) return 0;
  long mv = sim_param("batt", 3900);
  uint32_t pin_mv = (uint32_t)(mv / 2);
  return pd ? pin_mv * 47 / 100 : pin_mv;                           // 100k/100k gegen ~45k Pull-down
}

// ---------------- Touch und Temperatur ----------------
// SIM_FAIL: touch:<start+dauer>/… (Finger drauf, ms ab Ende von setup; Start < 0 = schon beim Start),
// no_touchpad (keine Kupferfläche angeschlossen), touch_fail (Peripherie liefert 0), touch_hang,
// touch_wet:<ms> (ab da dauernd +10 %: Wasser auf dem Deckel), temp:<°C>, temp_fail, temp_hang
touch_value_t touchRead(uint8_t pin) {
  if (pin != 14) return 0;
  if (sim_fail("touch_hang")) for (;;) sim_sleep_ms(100);
  if (sim_fail("touch_fail")) return 0;
  bool pad = !sim_fail("no_touchpad");
  uint32_t v = (pad ? 30000 : 18000) + rand() % 60;
  long wet = sim_param("touch_wet", -1);
  if (pad && wet >= 0 && relMs() >= wet) v += v / 10;
  if (pad && inWindows("touch")) v += v * 8 / 100;                   // Finger: +8 %
  return v;
}
void touchSleepWakeUpEnable(uint8_t pin, touch_value_t thr) { if (pin == 14 && thr > 0) sleepTouch = true; }
float temperatureRead() {
  if (sim_fail("temp_hang")) for (;;) sim_sleep_ms(100);
  if (sim_fail("temp_fail")) return NAN;
  return (float)sim_param("temp", 45) + (rand() % 10) / 10.0f;
}

// ---------------- Tiefschlaf / Reset ----------------
esp_reset_reason_t esp_reset_reason() {
  for (int i = 0; i < 12; i++) if (resetName == RESET_NAMES[i]) return (esp_reset_reason_t)i;
  return ESP_RST_UNKNOWN;
}
esp_sleep_wakeup_cause_t esp_sleep_get_wakeup_cause() {
  if (resetName != "deepsleep") return ESP_SLEEP_WAKEUP_UNDEFINED;
  if (wakeName == "timer") return ESP_SLEEP_WAKEUP_TIMER;
  if (wakeName == "tap" || wakeName == "vbus") return ESP_SLEEP_WAKEUP_EXT1;
  if (wakeName == "touch") return ESP_SLEEP_WAKEUP_TOUCHPAD;
  return ESP_SLEEP_WAKEUP_UNDEFINED;
}
uint64_t esp_sleep_get_ext1_wakeup_status() { return wakeName == "tap" ? 1ULL << 10 : wakeName == "vbus" ? 1ULL << 2 : 0; }
int esp_sleep_disable_wakeup_source(esp_sleep_source_t) { sleepMask = 0; sleepTimer = false; sleepTouch = false; return 0; }
int esp_sleep_enable_timer_wakeup(uint64_t) { sleepTimer = true; return 0; }
int esp_sleep_enable_ext1_wakeup(uint64_t m, esp_sleep_ext1_wakeup_mode_t) { sleepMask = m; return 0; }
int esp_sleep_pd_config(esp_sleep_pd_domain_t, esp_sleep_pd_option_t) { return 0; }
void esp_deep_sleep_start() { sim_end("sleep"); }
int esp_app_get_elf_sha256(char* dst, size_t n) {
  std::string s = fwId; while (s.size() < 64) s += "0";
  snprintf(dst, n, "%s", s.c_str()); return (int)strlen(dst);
}

// ---------------- I2C mit BMI160 ----------------
TwoWire Wire;
static uint8_t imuReg[128];
bool TwoWire::begin(int, int, uint32_t) {
  if (sim_fail("i2c_hang")) for (;;) sim_sleep_ms(100);              // hängender Bus
  if (sim_fail("imu_crash")) sim_crash(ESP_RST_PANIC, "I2C");
  begun_ = true; imuReg[0x00] = 0xD1; return true;
}
static std::mutex wireMx;                                            // schützt nur den Mock selbst
void TwoWire::enter() {
  std::this_thread::yield();                                         // wie die Buszeit: anderen Tasks Gelegenheit geben
  void* me = sim_task_self();
  std::lock_guard<std::mutex> l(wireMx);
  if (owner_ && owner_ != me) sim_crash(ESP_RST_PANIC, "I2C gleichzeitig aus zwei Tasks (Sperre fehlt)");
  owner_ = me;
}
void TwoWire::leaveIfDone() { std::lock_guard<std::mutex> l(wireMx); if (rxPos_ >= rxLen_) owner_ = nullptr; }
void TwoWire::beginTransmission(uint8_t a) { enter(); addr_ = a; n_ = 0; rxLen_ = rxPos_ = 0; }
size_t TwoWire::write(uint8_t v) {
  enter();
  if (n_ == 0) reg_ = v; else if (addr_ == 0x68 && reg_ + n_ - 1 < 128) imuReg[reg_ + n_ - 1] = v;
  if (n_ < 255) n_++;
  return 1;
}
uint8_t TwoWire::endTransmission(bool stop) {
  enter();
  uint8_t r = !begun_ ? 4 : (addr_ == 0x68 && !sim_fail("no_imu")) ? 0 : 2;   // 2 = NACK an der Adresse
  if (stop || r) leaveIfDone();                                      // ohne Stop folgt requestFrom
  return r;
}
int TwoWire::available() { enter(); int n = rxLen_ - rxPos_; if (!n) leaveIfDone(); return n; }
int TwoWire::read() { enter(); int v = rxPos_ < rxLen_ ? rx_[rxPos_++] : -1; leaveIfDone(); return v; }
uint8_t TwoWire::requestFrom(int a, int n) {
  enter();
  rxLen_ = rxPos_ = 0;
  if (!begun_ || a != 0x68 || sim_fail("no_imu") || n < 1 || n > (int)sizeof(rx_)) { leaveIfDone(); return 0; }
  for (int i = 0; i < n; i++) {
    uint8_t r = reg_ + i, v = imuReg[r & 127];
    if (r == 0x00) v = 0xD1;
    // Gerät liegt normal: der Sensor sitzt umgedreht im Deckel, misst also z = -1 g
    if (r >= 0x12 && r <= 0x17) { const uint8_t acc[6] = {0x10, 0x00, 0xF0, 0xFF, 0x00, 0xC0}; v = acc[r - 0x12]; }
    if (r == 0x1C) v = 0;                                            // keine Interrupts
    rx_[rxLen_++] = v;
  }
  return rxLen_;                                                     // Bus bleibt belegt, bis alles gelesen ist
}

// ---------------- I2S ----------------
struct i2s_chan_t { int port; bool on; uint64_t due; uint32_t desc; i2s_isr_callback_t ovf; void* ctx; uint64_t smp = 0; };

// Schallquelle aus einer Richtung – für Lokalisierung und Kurzaufnahmen. SIM_FAIL=src_deg:<Grad> (wie MIC_ANGLES_DEG,
// Draufsicht), src_db:<dBFS> (Effektivwert, Voreinstellung -26), src_on:<start+dauer>/… (ms ab Ende von setup; ohne:
// immer). Signal: sprachähnliches Bandrauschen (24 Töne 300–3000 Hz, ganzzahlige Hz -> nahtlos 1 s lang), als ebene
// Welle: jedes Mic hört es um (Mic-Position · Richtung) / Schallgeschwindigkeit früher oder später.
static const int SRC_OS = 16, SRC_N = 16000 * SRC_OS;             // Tabelle mit 256 kHz: Verzögerung auf 4 µs genau
static std::vector<float> srcTab;
static int srcShift[4];
static std::once_flag srcOnce;
static bool srcActive() { return sim_param("src_deg", -1000) > -1000; }
static void srcSetup() {
  srcTab.assign(SRC_N, 0.0f);
  std::mt19937 rng(1234);
  const int K = 24;
  float rms = 32768.0f * powf(10.0f, sim_param("src_db", -26) / 20.0f), a = rms / sqrtf(K / 2.0f);
  for (int k = 0; k < K; k++) {
    int f = 300 + (int)(rng() % 2700); float ph = (rng() % 6283) / 1000.0f;
    for (int i = 0; i < SRC_N; i++) srcTab[i] += a * sinf(2 * (float)M_PI * f * i / (16000.0f * SRC_OS) + ph);
  }
  const float ang[4] = MIC_ANGLES_DEG, th = sim_param("src_deg", 0) * (float)M_PI / 180.0f;
  for (int m = 0; m < 4; m++) {
    float pm = cosf(ang[m] * (float)M_PI / 180.0f) * cosf(th) + sinf(ang[m] * (float)M_PI / 180.0f) * sinf(th);
    float t = -MIC_RADIUS_M * pm / 343.0f;                           // näher an der Quelle -> früher
    srcShift[m] = (int)lroundf(t * 16000.0f * SRC_OS);
  }
}
static inline float srcAt(int mic, uint64_t frame) {
  long i = (long)((frame * SRC_OS) % SRC_N) - srcShift[mic];
  i %= SRC_N; if (i < 0) i += SRC_N;
  return srcTab[i];
}
esp_err_t i2s_new_channel(const i2s_chan_config_t* c, i2s_chan_handle_t*, i2s_chan_handle_t* rx) {
  if (sim_fail("i2s_fail")) return ESP_FAIL;
  *rx = new i2s_chan_t{(int)c->id, false, 0, c->dma_desc_num, nullptr, nullptr}; return ESP_OK;
}
esp_err_t i2s_channel_register_event_callback(i2s_chan_handle_t h, const i2s_event_callbacks_t* cb, void* ctx) {
  if (h->on) return ESP_FAIL;                                        // wie ESP-IDF: nur vor i2s_channel_enable
  h->ovf = cb ? cb->on_recv_q_ovf : nullptr; h->ctx = ctx; return ESP_OK;
}
esp_err_t i2s_channel_init_std_mode(i2s_chan_handle_t, const i2s_std_config_t*) { return ESP_OK; }
esp_err_t i2s_channel_enable(i2s_chan_handle_t h) { h->on = true; h->due = sim_micros(); return ESP_OK; }
esp_err_t i2s_channel_disable(i2s_chan_handle_t h) { h->on = false; return ESP_OK; }
esp_err_t i2s_del_channel(i2s_chan_handle_t h) { delete h; return ESP_OK; }
esp_err_t i2s_channel_read(i2s_chan_handle_t h, void* buf, size_t n, size_t* got, uint32_t timeoutMs) {
  *got = 0;
  if (!h || !h->on) { sim_sleep_ms(timeoutMs); return ESP_ERR_TIMEOUT; }
  if (h->port == 1 && sim_fail("bus1_noclk")) { sim_sleep_ms(timeoutMs); return ESP_ERR_TIMEOUT; }
  long crashAt = sim_param("i2s_crash_at", -1);                     // Absturz im Audio-Task zur Laufzeit
  if (crashAt >= 0 && sim_millis() >= (uint32_t)crashAt) sim_crash(ESP_RST_PANIC, "im Audio-Task");
  // Audio-Task hängt einmal (z. B. Flash wird geschrieben): SIM_FAIL=i2s_stall_at:<ms>,i2s_stall_ms:<ms>
  static std::atomic<bool> stalled{false};
  long stallAt = sim_param("i2s_stall_at", -1);
  if (stallAt >= 0 && h->port == 0 && sim_millis() >= (uint32_t)stallAt && !stalled.exchange(true))
    sim_sleep_ms((uint32_t)sim_param("i2s_stall_ms", 300));
  // Wie der DMA: ein Block ist fertig, wenn seine Zeit (16 kHz) um ist. Hinkt der Leser hinterher, liegen bis zu
  // dma_desc_num Blöcke bereit – so passt die Datenmenge zur virtuellen Zeit, auch auf einem langsamen Rechner.
  size_t frames = n / 8;                                             // 2 Kanäle x 32 bit
  uint64_t dur = frames * 1000000ULL / 16000, now = sim_micros();
  if (h->due > now) sim_sleep_ms((uint32_t)((h->due - now) / 1000) + 1);
  else if (now > h->due + h->desc * dur) {                           // DMA übergelaufen: Älteres fehlt
    uint64_t lost = (now - h->due) / dur - h->desc;
    for (uint64_t i = 0; i < lost && h->ovf; i++) h->ovf(h, nullptr, h->ctx);
    h->due = now - h->desc * dur;
  }
  h->due += dur;
  int32_t* p = (int32_t*)buf;
  for (size_t i = 0; i < n / 4; i++) p[i] = sim_fail("no_mics") ? 0 : (int32_t)((rand() % 4001 - 2000) * 256);
  if (srcActive() && !sim_fail("no_mics")) {
    std::call_once(srcOnce, srcSetup);
    std::string on = sim_str("src_on");
    if (on.empty() || inWindows("src_on")) {
      static const int bus[4] = MIC_BUS, slot[4] = MIC_SLOT;
      for (int m = 0; m < 4; m++) {
        if (bus[m] != h->port) continue;
        for (size_t f = 0; f < frames; f++) p[2 * f + slot[m]] += (int32_t)(srcAt(m, h->smp + f) * 8192.0f);   // 16 bit -> Rohwert (>> 13)
      }
    }
  }
  h->smp += frames;
  *got = n; return ESP_OK;
}

// ---------------- Funk ----------------
WiFiClass WiFi; MDNSResponder MDNS; ArduinoOTAClass ArduinoOTA; SDFS SD; UpdateClass Update;
static std::recursive_mutex wifiMx;
static int wMode = 0, wTries = 0;
static bool wAp = false, wAuto = true, wConn = false, wTrying = false;
static std::string wSsid, wPass; static uint32_t wTryEnd = 0, wDisturb = 0; static bool wFlagged = false;
static std::vector<std::pair<int, NetworkEventFuncCb>> wHandlers;
// Wie der echte Treiber: jeder gescheiterte Versuch und jede Trennung meldet ARDUINO_EVENT_WIFI_STA_DISCONNECTED mit Grund
// (ESP-IDF: 8 ASSOC_LEAVE = selbst getrennt, 15 4WAY_HANDSHAKE_TIMEOUT = Passwort falsch, 200 BEACON_TIMEOUT = Verbindung
// abgerissen, 201 NO_AP_FOUND). Der echte meldet im eigenen Ereignis-Task; hier gleich – der Handler merkt sich ohnehin nur Zahlen.
static void wEvent(uint8_t reason) {
  arduino_event_info_t info{};
  info.wifi_sta_disconnected.reason = reason;
  info.wifi_sta_disconnected.ssid_len = (uint8_t)std::min<size_t>(wSsid.size(), 32);
  memcpy(info.wifi_sta_disconnected.ssid, wSsid.data(), info.wifi_sta_disconnected.ssid_len);
  char b[120]; snprintf(b, sizeof(b), "# [sim] WLAN-Ereignis: getrennt, Grund %u\n", (unsigned)reason);
  sim_out(0, b, strlen(b));
  for (auto& h : wHandlers)
    if (h.first == ARDUINO_EVENT_WIFI_STA_DISCONNECTED || h.first == ARDUINO_EVENT_MAX) h.second(ARDUINO_EVENT_WIFI_STA_DISCONNECTED, info);
}
bool WiFiClass::mode(wifi_mode_t m) {
  static bool started = false;
  if (m != WIFI_OFF && !started) {
    if (sim_fail("wifi_brownout")) sim_crash(ESP_RST_BROWNOUT, "Unterspannung beim WLAN-Start");
    if (sim_fail("wifi_hang")) for (;;) sim_sleep_ms(100);
    if (sim_fail("wifi_fail")) return false;
    started = true;
  }
  std::lock_guard<std::recursive_mutex> l(wifiMx);
  wMode = m; if (!(m & WIFI_AP)) wAp = false;
  if (!(m & WIFI_STA)) { bool was = wConn; wConn = wTrying = false; if (was) wEvent(8); }
  return true;
}
int WiFiClass::getMode() { std::lock_guard<std::recursive_mutex> l(wifiMx); return wMode | (wAp ? WIFI_AP : 0); }
static uint8_t phones() { return wAp && inWindows("phone") ? 1 : 0; }
static bool netThere() {
  std::string n = sim_str("net");
  return !n.empty() && n == wSsid && !inWindows("net_gone");
}
static bool passOk() {                        // net_badpass: Passwort falsch; net_badpass:<pw>: nur <pw> passt
  if (!sim_fail("net_badpass")) return true;
  std::string p = sim_str("net_badpass");
  return !p.empty() && p == wPass;
}
static void wTry() {                         // ein Verbindungsversuch: der Funk sucht ~3 s auf allen Kanälen
  wTrying = true; wTryEnd = sim_millis() + 3000; wTries++; wFlagged = false; wDisturb = 0;
  char b[200];
  snprintf(b, sizeof(b), "# [sim] WLAN-Suche nach \"%s\"%s\n", wSsid.c_str(), phones() ? " – STÖRT das Handy im Einrichtungs-WLAN" : "");
  sim_out(0, b, strlen(b));
}
static void wStep() {
  // Sucht der Funk weiter, obwohl ein Handy im Einrichtungs-WLAN ist (länger als 1 s), stört das dessen Verbindung
  if (wTrying && phones()) {
    if (!wDisturb) wDisturb = sim_millis() | 1;
    else if (!wFlagged && sim_millis() - wDisturb > 1000) {
      wFlagged = true;
      const char* m = "# [sim] WLAN-Suche läuft weiter – STÖRT das Handy im Einrichtungs-WLAN\n"; sim_out(0, m, strlen(m));
    }
  } else wDisturb = 0;
  if (wConn && !netThere()) { wConn = false; wEvent(200); if (wAuto) wTry(); }
  if (wTrying && (int32_t)(sim_millis() - wTryEnd) >= 0) {
    wTrying = false;
    if (netThere() && passOk()) wConn = true;
    else {
      wEvent(netThere() ? 15 : 201);
      if (wAuto) wTry();                       // wie Arduino bei "AP nicht gefunden" / Handshake: gleich nochmal
    }
  }
}
void WiFiClass::begin(const char* s, const char* p) {
  std::lock_guard<std::recursive_mutex> l(wifiMx);
  bool was = wConn;
  wSsid = s ? s : ""; wPass = p ? p : ""; wConn = false;
  if (was) wEvent(8);
  wTry();
}
int WiFiClass::status() {
  std::lock_guard<std::recursive_mutex> l(wifiMx); wStep();
  return wConn ? WL_CONNECTED : wTrying ? WL_DISCONNECTED : wSsid.empty() ? WL_IDLE_STATUS : WL_NO_SSID_AVAIL;
}
bool WiFiClass::reconnect() {
  std::lock_guard<std::recursive_mutex> l(wifiMx);
  if (wSsid.empty()) return false;
  bool was = wConn; wConn = false;
  if (was) wEvent(8);
  wTry(); return true;
}
void WiFiClass::setAutoReconnect(bool on) { std::lock_guard<std::recursive_mutex> l(wifiMx); wAuto = on; }
bool WiFiClass::getAutoReconnect() { return wAuto; }
bool WiFiClass::disconnect(bool) {           // der echte meldet dann ASSOC_LEAVE (8) – hier auch mitten in der Suche (ungünstigster Fall)
  std::lock_guard<std::recursive_mutex> l(wifiMx);
  bool was = wConn || wTrying; wConn = wTrying = false;
  if (was) wEvent(8);
  return true;
}
int WiFiClass::onEvent(NetworkEventFuncCb cb, arduino_event_id_t ev) {
  std::lock_guard<std::recursive_mutex> l(wifiMx);
  wHandlers.push_back({(int)ev, cb});
  return (int)wHandlers.size();
}
String WiFiClass::SSID() { std::lock_guard<std::recursive_mutex> l(wifiMx); return String(wSsid.c_str()); }
int32_t WiFiClass::RSSI() { std::lock_guard<std::recursive_mutex> l(wifiMx); return wConn ? (int32_t)sim_param("rssi", -58) : 0; }
bool WiFiClass::softAP(const char*, const char*) { std::lock_guard<std::recursive_mutex> l(wifiMx); wAp = true; return true; }
bool WiFiClass::softAPdisconnect(bool) { std::lock_guard<std::recursive_mutex> l(wifiMx); wAp = false; return true; }
uint8_t WiFiClass::softAPgetStationNum() { std::lock_guard<std::recursive_mutex> l(wifiMx); return phones(); }
static bool bleUp = false;
bool BLEDevice::up() { return bleUp; }
bool BLEDevice::init(String) {
  long initMs = sim_param("ble_init_ms", 0);           // so lange braucht der Start (echt: ein paar hundert ms)
  if (initMs > 0) sim_sleep_ms((uint32_t)initMs);
  if (sim_fail("ble_crash")) sim_crash(ESP_RST_PANIC, "BLE: hci inits failed");
  if (sim_fail("ble_hang")) for (;;) sim_sleep_ms(100);
  if (sim_fail("ble_fail")) return false;
  bleUp = true; return true;
}

// ---------------- Einstellungsspeicher (Datei) ----------------
static std::mutex nvsMx;
static std::map<std::string, std::string> nvsRead() {
  std::map<std::string, std::string> m;
  FILE* f = nvsFile.empty() ? nullptr : fopen(nvsFile.c_str(), "r");
  if (!f) return m;
  char line[512];
  while (fgets(line, sizeof(line), f)) {
    char* eq = strchr(line, '='); if (!eq) continue;
    *eq = 0; char* v = eq + 1; v[strcspn(v, "\n")] = 0; m[line] = v;
  }
  fclose(f); return m;
}
static void nvsWrite(const std::map<std::string, std::string>& m) {
  if (nvsFile.empty()) return;
  FILE* f = fopen(nvsFile.c_str(), "w"); if (!f) return;
  for (auto& kv : m) fprintf(f, "%s=%s\n", kv.first.c_str(), kv.second.c_str());
  fclose(f);
}
bool Preferences::begin(const char* ns, bool ro) {
  if (sim_fail("nvs_crash")) sim_crash(ESP_RST_PANIC, "NVS");
  snprintf(ns_, sizeof(ns_), "%s", ns); ro_ = ro; open_ = true;
  if (ro) {                                    // wie NVS: Namensraum fehlt -> begin() scheitert
    std::lock_guard<std::mutex> l(nvsMx);
    auto m = nvsRead(); std::string p = std::string(ns) + "/";
    for (auto& kv : m) if (kv.first.rfind(p, 0) == 0) return true;
    return false;
  }
  return true;
}
bool Preferences::clear() {
  std::lock_guard<std::mutex> l(nvsMx);
  auto m = nvsRead(); std::string p = std::string(ns_) + "/";
  for (auto it = m.begin(); it != m.end();) it = it->first.rfind(p, 0) == 0 ? m.erase(it) : std::next(it);
  nvsWrite(m);
  return true;
}
bool Preferences::get(const char* k, char* out, size_t n) {
  std::lock_guard<std::mutex> l(nvsMx);
  auto m = nvsRead(); auto it = m.find(std::string(ns_) + "/" + k);
  if (it == m.end()) return false;
  snprintf(out, n, "%s", it->second.c_str());
  return true;
}
void Preferences::put(const char* k, const char* v) {
  if (ro_) return;
  { std::lock_guard<std::mutex> l(nvsMx); auto m = nvsRead(); m[std::string(ns_) + "/" + k] = v; nvsWrite(m); }
  if (sim_fail("nvs_slow")) sim_sleep_ms(30);           // langsamer Flash: Speichern aller Einstellungen ≈ 0,6 s
}

// ---------------- Start ----------------
#ifndef SIM_NO_MAIN
int main() {
  setvbuf(stdout, nullptr, _IOLBF, 0);
  std::string f = envOr("SIM_FAIL", "");
  for (size_t a = 0; a < f.size();) {
    size_t b = f.find(',', a); if (b == std::string::npos) b = f.size();
    std::string e = f.substr(a, b - a); size_t c = e.find(':');
    if (!e.empty()) fails[c == std::string::npos ? e : e.substr(0, c)] = c == std::string::npos ? "" : e.substr(c + 1);
    a = b + 1;
  }
  SPEED = atof(envOr("SIM_SPEED", "50"));
  runMs = (uint32_t)atol(envOr("SIM_RUN_MS", "4000"));
  rtcFile = envOr("SIM_RTC", ""); nvsFile = envOr("SIM_NVS", "");
  resetName = envOr("SIM_RESET", "poweron"); wakeName = envOr("SIM_WAKE", "none");
  fwId = envOr("SIM_FW", "5e1f00c0f");
  srand((unsigned)atol(envOr("SIM_SEED", "1")));
  std::string cs = envOr("SIM_CMDS", "");
  for (size_t a = 0; a < cs.size();) {
    size_t b = cs.find('|', a); if (b == std::string::npos) b = cs.size();
    std::string e = cs.substr(a, b - a); size_t c = e.find(':');
    if (c != std::string::npos) cmds.push_back({(uint32_t)atol(e.substr(0, c).c_str()), e.substr(c + 1)});
    a = b + 1;
  }
  rtcLoad();
  hookSignals();
  t0 = std::chrono::steady_clock::now();
  std::thread(monitor).detach();
  setup();
  setupDone = sim_millis();
  for (;;) { if (wdtOn) sim_wdt_feed(); loop(); }       // wie loopTask im Arduino-Kern
}
#endif
