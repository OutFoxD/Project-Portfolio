#pragma once
#include <cstdio>
// WLAN: SIM_FAIL=wifi_fail (Start scheitert), wifi_brownout (Unterspannung beim Start), wifi_hang (Start hängt),
//       net:<SSID> (dieses WLAN ist da), net_gone:<start+dauer>/… (dann weg), phone:<start+dauer>/… (Handy im Einrichtungs-WLAN),
//       net_badpass[:<Passwort>] (Passwort falsch – mit Wert: nur dieses passt), rssi:<dBm> (Signal, Standard -58)
#include <Arduino.h>
#include <functional>
typedef enum { WIFI_OFF = 0, WIFI_STA = 1, WIFI_AP = 2, WIFI_AP_STA = 3 } wifi_mode_t;
typedef enum { WIFI_POWER_19_5dBm = 78, WIFI_POWER_15dBm = 60, WIFI_POWER_11dBm = 44, WIFI_POWER_8_5dBm = 34, WIFI_POWER_2dBm = 8 } wifi_power_t;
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
// Ereignisse wie im Arduino-Kern 3.x (NetworkEvents.h) – nur, was die Firmware braucht
typedef enum { ARDUINO_EVENT_WIFI_STA_CONNECTED = 4, ARDUINO_EVENT_WIFI_STA_DISCONNECTED = 5, ARDUINO_EVENT_MAX = 200 } arduino_event_id_t;
typedef struct { uint8_t ssid[32]; uint8_t ssid_len; uint8_t bssid[6]; uint8_t reason; int8_t rssi; } wifi_event_sta_disconnected_t;
typedef union { wifi_event_sta_disconnected_t wifi_sta_disconnected; } arduino_event_info_t;
typedef arduino_event_id_t WiFiEvent_t;
typedef arduino_event_info_t WiFiEventInfo_t;
typedef std::function<void(arduino_event_id_t, arduino_event_info_t)> NetworkEventFuncCb;
// Funktionales Modell (sim.cpp): Netze kommen und gehen, ein Handy kann im Einrichtungs-WLAN sein,
// ein Verbindungsversuch dauert 3 s; mit automatischem Neuverbinden versucht es der "Treiber" gleich wieder.
// Jeder gescheiterte Versuch und jede Trennung meldet ARDUINO_EVENT_WIFI_STA_DISCONNECTED mit Grund wie der echte Treiber.
class WiFiClass {
public:
  bool mode(wifi_mode_t m);
  int getMode();
  void setSleep(bool on) { sleepOn = on; } bool getSleep() { return sleepOn; } bool sleepOn = true;
  bool setTxPower(wifi_power_t p) { txPower = p; printf("[sim] WLAN-Sendeleistung %.1f dBm\n", p / 4.0); return true; } wifi_power_t getTxPower() { return txPower; } wifi_power_t txPower = WIFI_POWER_19_5dBm;
  void persistent(bool) {} void setHostname(const char*) {}
  void begin(const char* ssid, const char* pass);
  int status();
  bool reconnect();
  void setAutoReconnect(bool on);
  bool getAutoReconnect();
  IPAddress localIP() { return IPAddress(10, 0, 0, 23); }
  IPAddress gatewayIP() { return IPAddress(10, 0, 0, 1); }
  String BSSIDstr() { return String("02:5A:11:C0:FF:EE"); }
  uint8_t channel() { return 6; }
  int onEvent(NetworkEventFuncCb cb, arduino_event_id_t ev = ARDUINO_EVENT_MAX);
  bool disconnect(bool = false);
  bool softAP(const char*, const char*);
  IPAddress softAPIP() { return IPAddress(192, 168, 4, 1); }
  bool softAPdisconnect(bool);
  uint8_t softAPgetStationNum();
  int16_t scanNetworks(bool = false, bool = false) { return 0; } String SSID(int) { return String(); } String SSID();
  int32_t RSSI(int) { return 0; } int32_t RSSI(); int encryptionType(int) { return 0; } void scanDelete() {}
};
extern WiFiClass WiFi;
