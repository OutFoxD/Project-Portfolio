#pragma once
// Einstellungsspeicher (NVS) – im Simulator eine Datei (SIM_NVS), damit Werte Neustarts überstehen
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
class Preferences {
  char ns_[16] = ""; bool ro_ = true, open_ = false;
  bool get(const char* k, char* out, size_t n);
  void put(const char* k, const char* v);
public:
  bool begin(const char* ns, bool ro);
  void end() { open_ = false; }
  bool clear();
  bool isKey(const char* k) { char b[4]; return get(k, b, sizeof(b)); }
  uint32_t getUInt(const char* k, uint32_t d) { char b[32]; return get(k, b, sizeof(b)) ? (uint32_t)strtoul(b, 0, 10) : d; }
  size_t putUInt(const char* k, uint32_t v) { char b[32]; snprintf(b, sizeof(b), "%u", v); put(k, b); return 4; }
  bool getBool(const char* k, bool d) { char b[8]; return get(k, b, sizeof(b)) ? b[0] == '1' : d; }
  size_t putBool(const char* k, bool v) { put(k, v ? "1" : "0"); return 1; }
  int32_t getInt(const char* k, int32_t d) { char b[32]; return get(k, b, sizeof(b)) ? atoi(b) : d; }
  size_t putInt(const char* k, int32_t v) { char b[32]; snprintf(b, sizeof(b), "%d", v); put(k, b); return 4; }
  float getFloat(const char* k, float d) { char b[32]; return get(k, b, sizeof(b)) ? atof(b) : d; }
  size_t putFloat(const char* k, float v) { char b[32]; snprintf(b, sizeof(b), "%g", v); put(k, b); return 4; }
  uint8_t getUChar(const char* k, uint8_t d) { return (uint8_t)getUInt(k, d); }
  size_t putUChar(const char* k, uint8_t v) { return putUInt(k, v) ? 1 : 0; }
  uint16_t getUShort(const char* k, uint16_t d) { return (uint16_t)getUInt(k, d); }
  size_t putUShort(const char* k, uint16_t v) { return putUInt(k, v) ? 2 : 0; }
  size_t getString(const char* k, char* out, size_t n) { return get(k, out, n) ? strlen(out) : 0; }
  size_t putString(const char* k, const char* v) { put(k, v); return strlen(v); }
};
