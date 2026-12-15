#pragma once
// WLAN: SIM_FAIL=wifi_fail (Start scheitert), wifi_brownout (Unterspannung beim Start), wifi_hang (Start hängt),
//       net:<SSID> (dieses WLAN ist da), net_gone:<start+dauer>/… (dann weg), phone:<start+dauer>/… (Handy im Einrichtungs-WLAN)
#include <Arduino.h>
typedef enum { WIFI_OFF = 0, WIFI_STA = 1, WIFI_AP = 2, WIFI_AP_STA = 3 } wifi_mode_t;
#define WL_IDLE_STATUS 0
#define WL_NO_SSID_AVAIL 1
#define WL_CONNECTED 3
#define WL_CONNECT_FAILED 4
#define WL_CONNECTION_LOST 5
#define WL_DISCONNECTED 6
#define WIFI_AUTH_OPEN 0
class IPAddress {
  uint8_t b_[4] = {0, 0, 0, 0};
public:
  IPAddress() {} IPAddress(int a, int b, int c, int d) { b_[0] = a; b_[1] = b; b_[2] = c; b_[3] = d; }
  String toString() const { char t[16]; snprintf(t, sizeof(t), "%u.%u.%u.%u", b_[0], b_[1], b_[2], b_[3]); return String(t); }
  bool operator==(const IPAddress& o) const { return !memcmp(b_, o.b_, 4); }
};
bool sim_http_is_ap();                  // läuft gerade eine simulierte Anfrage über das Einrichtungs-WLAN? (sim.cpp)
// Adresse, unter der der Browser das Gerät erreicht hat: Einrichtungs-WLAN 192.168.4.1, sonst die im Heimnetz
class NetworkClient { public: IPAddress localIP() { return sim_http_is_ap() ? IPAddress(192, 168, 4, 1) : IPAddress(10, 0, 0, 23); } };
// Funktionales Modell (sim.cpp): Netze kommen und gehen, ein Handy kann im Einrichtungs-WLAN sein,
// ein Verbindungsversuch dauert 3 s; mit automatischem Neuverbinden versucht es der "Treiber" gleich wieder.
class WiFiClass {
public:
  bool mode(wifi_mode_t m);
  int getMode();
  void setSleep(bool) {} void persistent(bool) {} void setHostname(const char*) {}
  void begin(const char* ssid, const char* pass);
  int status();
  bool reconnect();
  void setAutoReconnect(bool on);
  bool getAutoReconnect();
  IPAddress localIP() { return IPAddress(10, 0, 0, 23); }
  bool disconnect(bool = false);
  bool softAP(const char*, const char*);
  IPAddress softAPIP() { return IPAddress(192, 168, 4, 1); }
  bool softAPdisconnect(bool);
  uint8_t softAPgetStationNum();
  int16_t scanNetworks(bool = false, bool = false) { return 0; } String SSID(int) { return String(); } String SSID() { return String(); }
  int32_t RSSI(int) { return 0; } int32_t RSSI() { return 0; } int encryptionType(int) { return 0; } void scanDelete() {}
};
extern WiFiClass WiFi;
