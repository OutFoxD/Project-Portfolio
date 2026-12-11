#include <Arduino.h>
#include "link_ble.h"
#include "shared.h"
#include "audio.h"
#include "adpcm.h"
#include "settings.h"
#include <algorithm>

#if BLE_ENABLE
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLE2902.h>

#define SVC_UUID    "8e7f0001-4d41-4b45-9b51-4d4943415252"
#define AUDIO_UUID  "8e7f0002-4d41-4b45-9b51-4d4943415252"
#define CMD_UUID    "8e7f0003-4d41-4b45-9b51-4d4943415252"
#define STATUS_UUID "8e7f0004-4d41-4b45-9b51-4d4943415252"

static BLEServer* server = nullptr;
static BLECharacteristic* chAudio = nullptr;
static BLECharacteristic* chStatus = nullptr;
static BLE2902* audioCccd = nullptr;
static volatile bool connected = false;
static volatile uint16_t connId = 0;

class ServerCb : public BLEServerCallbacks {
  void onConnect(BLEServer* s, esp_ble_gatts_cb_param_t* param) override {
    connected = true; connId = param->connect.conn_id;
    noteActivity();
  }
  void onDisconnect(BLEServer* s) override {
    connected = false; G.bleLinked = false;
    BLEDevice::startAdvertising();
  }
};

class CmdCb : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic* c) override {
    String v = c->getValue();
    v.trim(); v.toUpperCase();
    noteActivity();
    if (v == "REC ON") requestRecording(true, "ble");
    else if (v == "REC OFF") requestRecording(false, "ble");
    else if (v == "SLEEP") requestSleep("ble");
    else if (v == "STATUS" && chStatus) {
      char js[200]; size_t n = statusJson(js, sizeof(js));
      chStatus->setValue((uint8_t*)js, n); chStatus->notify();
    }
  }
};

static void bleTask(void*) {
  uint8_t pkt[520];
  int16_t* pcm = (int16_t*)ps_malloc(BLOCK_FRAMES * NUM_CH * sizeof(int16_t));
  AdpcmState st[NUM_CH];
  uint64_t pos = 0; uint32_t seq = 0; bool wasSending = false;
  for (;;) {
    bool subscribed = connected && audioCccd && audioCccd->getNotifications();
    G.bleLinked = subscribed;
    if (subscribed && G.recording) {
      // Paketgröße an die ausgehandelte MTU anpassen
      uint16_t mtu = server->getPeerMTU(connId);
      int payload = std::min<int>(mtu, 517) - 3 - (int)sizeof(PacketHeader);
      int frames = ((payload / NUM_CH) - 4) * 2;        // 2 Samples pro Byte
      if (frames > BLOCK_FRAMES) frames = BLOCK_FRAMES;
      frames &= ~1;
      if (frames >= 16) {
        if (!wasSending) { pos = gLog.head(); seq = 0; wasSending = true; for (auto& s : st) s = AdpcmState(); }
        uint32_t n;
        int burst = 0;
        while (burst++ < 4 && (n = gLog.read(pos, pcm, frames)) > 0) {
          fillHeader(*(PacketHeader*)pkt, seq++, (uint32_t)(pos - n), (uint16_t)n, 1);
          int len = sizeof(PacketHeader);
          for (int c = 0; c < NUM_CH; c++) len += adpcmEncodeChannel(st[c], pcm, n, c, NUM_CH, pkt + len);
          chAudio->setValue(pkt, len);
          chAudio->notify();
          if ((int)n < frames) break;
        }
      }
    } else {
      wasSending = false;
    }
    vTaskDelay(pdMS_TO_TICKS(8));
  }
}

void bleLinkBegin() {
  if (!S.bleEnable) return;                       // im Web-Interface abgeschaltet
  BLEDevice::init(deviceId());
  BLEDevice::setMTU(517);
  server = BLEDevice::createServer();
  server->setCallbacks(new ServerCb());
  BLEService* svc = server->createService(SVC_UUID);
  chAudio = svc->createCharacteristic(AUDIO_UUID, BLECharacteristic::PROPERTY_NOTIFY);
  audioCccd = new BLE2902();
  chAudio->addDescriptor(audioCccd);
  BLECharacteristic* chCmd = svc->createCharacteristic(CMD_UUID, BLECharacteristic::PROPERTY_WRITE);
  chCmd->setCallbacks(new CmdCb());
  chStatus = svc->createCharacteristic(STATUS_UUID, BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
  chStatus->addDescriptor(new BLE2902());
  svc->start();
  BLEAdvertising* adv = BLEDevice::getAdvertising();
  adv->addServiceUUID(SVC_UUID);
  adv->setScanResponse(true);
  BLEDevice::startAdvertising();
  xTaskCreatePinnedToCore(bleTask, "ble", 6144, nullptr, 3, nullptr, 0);
}
#else
void bleLinkBegin() {}
#endif
