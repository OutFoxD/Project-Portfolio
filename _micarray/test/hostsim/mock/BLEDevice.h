#pragma once
// Arduino-ESP32-3.3-BLE mit NimBLE (wie auf dem ESP32-S3). SIM_FAIL=ble_fail: init() scheitert,
// ble_crash: Absturz in init(), ble_noserver: createServer() liefert nullptr
#include <Arduino.h>
#define CONFIG_NIMBLE_ENABLED 1
struct ble_gap_conn_desc { uint16_t conn_handle; };
class BLEDescriptor {};
class BLE2902 : public BLEDescriptor {};
class BLECharacteristic;
class BLECharacteristicCallbacks { public: virtual ~BLECharacteristicCallbacks() {} virtual void onWrite(BLECharacteristic*) {} virtual void onWrite(BLECharacteristic*, ble_gap_conn_desc*) {} virtual void onSubscribe(BLECharacteristic*, ble_gap_conn_desc*, uint16_t) {} };
class BLECharacteristic { BLECharacteristicCallbacks* cb_ = nullptr; BLEDescriptor* d_ = nullptr;
public: static const uint32_t PROPERTY_READ = 1, PROPERTY_WRITE = 2, PROPERTY_NOTIFY = 4; void addDescriptor(BLEDescriptor* d) { d_ = d; } void setCallbacks(BLECharacteristicCallbacks* c) { cb_ = c; } String getValue() const { return String(); } void setValue(const uint8_t*, size_t) {} void setValue(const char*) {} void notify(bool = true) {} };
class BLEService { int n_ = 0; bool on_ = false;
public: BLECharacteristic* createCharacteristic(const char*, uint32_t) { n_++; return new BLECharacteristic(); } void start() { on_ = true; } };
class BLEServer;
class BLEServerCallbacks { public: virtual ~BLEServerCallbacks() {} virtual void onConnect(BLEServer*) {} virtual void onDisconnect(BLEServer*) {} virtual void onConnect(BLEServer*, ble_gap_conn_desc*) {} virtual void onDisconnect(BLEServer*, ble_gap_conn_desc*) {} };
// Methoden greifen auf Felder zu wie die echte Bibliothek: ein Aufruf über nullptr stürzt ab wie auf dem ESP
class BLEServer { BLEServerCallbacks* cb_ = nullptr; int services_ = 0;
public: void setCallbacks(BLEServerCallbacks* c) { cb_ = c; } BLEService* createService(const char*) { services_++; return new BLEService(); }
  uint16_t getPeerMTU(uint16_t) { return cb_ ? 23 : 23; } uint16_t getConnId() { return 0; } void startAdvertising() {} };
class BLEAdvertising { public: void addServiceUUID(const char*) {} void setScanResponse(bool) {} void start() {} };
class BLEDevice {
  static bool up();
public:
  static bool init(String);
  static void setMTU(uint16_t) {}
  static BLEServer* createServer() { return (!up() || sim_fail("ble_noserver")) ? nullptr : new BLEServer(); }
  static BLEAdvertising* getAdvertising() { static BLEAdvertising a; return &a; }
  static void startAdvertising() {}
};
