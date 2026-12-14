#pragma once
// WLAN: SIM_FAIL=wifi_fail (Start scheitert), wifi_brownout (Unterspannung beim Start), wifi_hang (Start hängt)
#include <Arduino.h>
typedef enum { WIFI_OFF = 0, WIFI_STA = 1, WIFI_AP = 2, WIFI_AP_STA = 3 } wifi_mode_t;
#define WL_CONNECTED 3
#define WL_DISCONNECTED 6
#define WIFI_AUTH_OPEN 0
class IPAddress { public: IPAddress() {} IPAddress(int, int, int, int) {} String toString() const { return String("192.168.4.1"); } bool operator==(const IPAddress&) const { return true; } };
class NetworkClient { public: IPAddress localIP() { return IPAddress(); } };
class WiFiClass {
public:
  bool mode(wifi_mode_t m);
  int getMode() { return 0; } void setSleep(bool) {} void persistent(bool) {} void setHostname(const char*) {}
  void begin(const char*, const char*) {} int status() { return WL_DISCONNECTED; } IPAddress localIP() { return IPAddress(); }
  bool disconnect(bool = false) { return true; }
  bool softAP(const char*, const char*) { return true; } IPAddress softAPIP() { return IPAddress(); } bool softAPdisconnect(bool) { return true; }
  int16_t scanNetworks(bool = false, bool = false) { return 0; } String SSID(int) { return String(); } String SSID() { return String(); }
  int32_t RSSI(int) { return 0; } int32_t RSSI() { return 0; } int encryptionType(int) { return 0; } void scanDelete() {}
};
extern WiFiClass WiFi;
