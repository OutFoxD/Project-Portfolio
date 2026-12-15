#pragma once
// Nachbau des Arduino-ESP32-Kerns (3.3) für den Start-Test auf dem PC
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>
#include <math.h>
#include <time.h>
#include <stdlib.h>
#include <stdarg.h>
#include <strings.h>
#include <string>
#include <algorithm>
#include "sim.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_attr.h"
#include "driver/gpio.h"

#define ARDUINO_USB_MODE 1
#define ARDUINO_USB_CDC_ON_BOOT 1
#define PI 3.14159265f
#define HIGH 1
#define LOW 0
#define INPUT 0x01
#define OUTPUT 0x03
#define INPUT_PULLUP 0x05
#define INPUT_PULLDOWN 0x09
#define FSPI 0

// ---- FreeRTOS ----
typedef void* TaskHandle_t; typedef void* SemaphoreHandle_t; typedef int BaseType_t; typedef uint32_t TickType_t;
typedef unsigned UBaseType_t;
struct portMUX_TYPE { uint32_t owner; uint32_t count; };
#define portMUX_INITIALIZER_UNLOCKED { 0, 0 }
#define portENTER_CRITICAL(m) sim_critical(true)
#define portEXIT_CRITICAL(m) sim_critical(false)
#define portENTER_CRITICAL_ISR(m) sim_critical(true)
#define portEXIT_CRITICAL_ISR(m) sim_critical(false)
#define pdMS_TO_TICKS(x) (x)
#define portTICK_PERIOD_MS 1
#define portMAX_DELAY 0xffffffffu
#define pdTRUE 1
#define pdFALSE 0
#define pdPASS 1
#define pdFAIL 0
inline BaseType_t xTaskCreatePinnedToCore(void (*fn)(void*), const char* name, uint32_t, void* arg, int, TaskHandle_t* h, int) {
  void* t = sim_task_create(fn, arg, name); if (h) *h = t; return t ? pdPASS : pdFAIL;
}
inline BaseType_t xTaskCreate(void (*fn)(void*), const char* name, uint32_t s, void* arg, int p, TaskHandle_t* h) {
  return xTaskCreatePinnedToCore(fn, name, s, arg, p, h, 0);
}
inline void vTaskDelay(TickType_t t) { sim_sleep_ms(t ? t : 1); }
inline void vTaskDelete(TaskHandle_t h) { if (!h || h == sim_task_self()) sim_task_exit(); }
inline TaskHandle_t xTaskGetCurrentTaskHandle() { return sim_task_self(); }
inline TaskHandle_t xTaskGetHandle(const char* name) { return sim_task_find(name); }
inline uint32_t uxTaskGetStackHighWaterMark(TaskHandle_t h) { return h ? 1800 : 0; }   // Bytes (wie ESP-IDF)
inline SemaphoreHandle_t xSemaphoreCreateMutex() { return sim_mutex_create(); }
inline BaseType_t xSemaphoreTake(SemaphoreHandle_t m, TickType_t t) { return sim_mutex_take(m, t); }
inline BaseType_t xSemaphoreGive(SemaphoreHandle_t m) { sim_mutex_give(m); return pdTRUE; }
inline void xTaskNotifyGive(TaskHandle_t t) { sim_notify_give(t); }
inline uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t t) { return sim_notify_take(clear, t); }

// ---- Zeit, Pins, ADC ----
inline uint32_t millis() { return sim_millis(); }
inline uint64_t micros() { return sim_micros(); }
inline void delay(uint32_t ms) { sim_sleep_ms(ms); }
inline void delayMicroseconds(uint32_t) {}
inline void yield() { sim_sleep_ms(0); }
inline void pinMode(int pin, int mode) { sim_pull(pin, mode == INPUT_PULLUP ? 1 : mode == INPUT_PULLDOWN ? 2 : 0); }
inline int digitalRead(int pin) { return sim_digital(pin); }
inline void digitalWrite(int, int) {}
enum adc_attenuation_t { ADC_0db, ADC_2_5db, ADC_6db, ADC_11db };
inline void analogReadResolution(int) {}
inline void analogSetPinAttenuation(int, adc_attenuation_t) {}
inline uint32_t analogReadMilliVolts(int pin) { return sim_adc_mv(pin); }
// Touch (Kern 3.3, ESP32-S3: Wert steigt beim Berühren) und Chip-Temperatur – Modell in sim.cpp
typedef uint32_t touch_value_t;
touch_value_t touchRead(uint8_t pin);
void touchSleepWakeUpEnable(uint8_t pin, touch_value_t threshold);
float temperatureRead();
inline uint16_t analogRead(int pin) { return sim_adc_mv(pin) * 4095 / 3100; }
inline void* ps_malloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }
inline void configTzTime(const char*, const char*, const char* = nullptr, const char* = nullptr) {}
inline bool getLocalTime(struct tm*, uint32_t = 5000) { return false; }
inline uint32_t esp_random() { return (uint32_t)rand(); }
void enableLoopWDT(); void disableLoopWDT(); void feedLoopWDT();
#define log_e(...) do {} while (0)
#define log_w(...) do {} while (0)
#define log_i(...) do {} while (0)

// ---- String (das Nötigste) ----
class String {
  std::string s_;
public:
  String() {} String(const char* c) : s_(c ? c : "") {} String(const char* c, unsigned n) : s_(c, n) {}
  String(const std::string& x) : s_(x) {} String(int v) : s_(std::to_string(v)) {} String(unsigned v) : s_(std::to_string(v)) {}
  String(long v) : s_(std::to_string(v)) {} String(unsigned long v) : s_(std::to_string(v)) {}
  String(float v, int d = 2) { char b[32]; snprintf(b, sizeof(b), "%.*f", d, v); s_ = b; }
  const char* c_str() const { return s_.c_str(); }
  unsigned length() const { return (unsigned)s_.size(); }
  int indexOf(const char* x) const { auto p = s_.find(x); return p == std::string::npos ? -1 : (int)p; }
  int indexOf(char x) const { auto p = s_.find(x); return p == std::string::npos ? -1 : (int)p; }
  void trim() { while (!s_.empty() && isspace((unsigned char)s_.back())) s_.pop_back(); while (!s_.empty() && isspace((unsigned char)s_[0])) s_.erase(0, 1); }
  void toUpperCase() { for (auto& c : s_) c = toupper(c); }
  void toLowerCase() { for (auto& c : s_) c = tolower(c); }
  bool endsWith(const char* x) const { size_t n = strlen(x); return s_.size() >= n && s_.compare(s_.size() - n, n, x) == 0; }
  bool startsWith(const char* x) const { return s_.rfind(x, 0) == 0; }
  String substring(unsigned a, unsigned b) const { return a < s_.size() ? String(s_.substr(a, b > a ? b - a : 0)) : String(); }
  String substring(unsigned a) const { return a < s_.size() ? String(s_.substr(a)) : String(); }
  long toInt() const { return atol(s_.c_str()); }
  float toFloat() const { return atof(s_.c_str()); }
  bool operator==(const char* x) const { return s_ == (x ? x : ""); }
  bool operator==(const String& x) const { return s_ == x.s_; }
  bool operator!=(const String& x) const { return s_ != x.s_; }
  String operator+(const char* x) const { return String(s_ + (x ? x : "")); }
  String operator+(const String& x) const { return String(s_ + x.s_); }
  String& operator+=(const char* x) { s_ += x ? x : ""; return *this; }
  String& operator+=(const String& x) { s_ += x.s_; return *this; }
  String& operator+=(char c) { s_ += c; return *this; }
  char operator[](unsigned i) const { return i < s_.size() ? s_[i] : 0; }
  bool isEmpty() const { return s_.empty(); }
};
inline String operator+(const char* a, const String& b) { return String(a) + b; }

// ---- Print / Stream / Serial ----
class Print {
public:
  virtual ~Print() {}
  virtual size_t write(uint8_t c) { return write(&c, 1); }
  virtual size_t write(const uint8_t* b, size_t n) = 0;
  size_t write(const char* s) { return write((const uint8_t*)s, strlen(s)); }
  size_t print(const char* s) { return write((const uint8_t*)s, strlen(s)); }
  size_t print(const String& s) { return print(s.c_str()); }
  size_t println(const char* s = "") { size_t n = print(s); return n + print("\n"); }
  size_t printf(const char* fmt, ...) __attribute__((format(printf, 2, 3))) {
    char buf[4200]; va_list ap; va_start(ap, fmt); int n = vsnprintf(buf, sizeof(buf), fmt, ap); va_end(ap);
    if (n < 0) return 0;
    if ((size_t)n >= sizeof(buf)) n = sizeof(buf) - 1;
    return write((const uint8_t*)buf, n);
  }
  virtual void flush() {}
};
class Stream : public Print {
public:
  virtual int available() = 0;
  virtual int read() = 0;
  virtual int peek() { return -1; }
};
class SimSerial : public Stream {
  int port_;
public:
  explicit SimSerial(int p) : port_(p) {}
  void begin(unsigned long = 115200) {}
  void end() {}
  int available() override;
  int read() override;
  using Print::write;
  size_t write(const uint8_t* b, size_t n) override { sim_out(port_, (const char*)b, n); return n; }
  void setTxTimeoutMs(uint32_t) {}
  size_t setTxBufferSize(size_t n) { return n; }
  size_t setRxBufferSize(size_t n) { return n; }
  explicit operator bool() const { return port_ == 0 || sim_usb_host(); }
};
class HWCDC : public SimSerial {
public:
  HWCDC() : SimSerial(1) {}
  static bool isPlugged() { return sim_usb_host(); }
  static bool isConnected() { return sim_usb_host(); }
};
class HardwareSerial : public SimSerial { public: HardwareSerial() : SimSerial(0) {} };
extern HWCDC Serial;
extern HardwareSerial Serial0;

class EspClass {
public:
  uint64_t getEfuseMac() { return 0x3F2A00000000ull << 0 | 0x0000F2A3ull; }
  [[noreturn]] void restart() { sim_end("restart"); }
  const char* getChipModel() { return "ESP32-S3"; }
  uint8_t getChipRevision() { return 2; }
  uint32_t getCpuFreqMHz() { return 240; }
  uint32_t getFlashChipSize() { return 16u << 20; }
  uint32_t getPsramSize() { return sim_fail("no_psram") ? 0 : 8u << 20; }
  uint32_t getFreePsram() { return sim_fail("no_psram") ? 0 : 7u << 20; }
  uint32_t getFreeHeap() { return (uint32_t)sim_param("heap", 180000); }       // SIM_FAIL=heap:<Bytes>: knapper Speicher
  uint32_t getMinFreeHeap() { uint32_t f = getFreeHeap(); return f < 150000 ? f : 150000; }
};
extern EspClass ESP;
