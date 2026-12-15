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
// Arduino-ESP32 3.3+: auf dem S3 läuft die BLE-Bibliothek mit NimBLE. Dort legt die Bibliothek den
// Abo-Deskriptor (0x2902) selbst an und meldet Abos über onSubscribe; mit Bluedroid wie früher über BLE2902.
#if !defined(CONFIG_NIMBLE_ENABLED)
#include <BLE2902.h>
#endif

#define SVC_UUID    "8e7f0001-4d41-4b45-9b51-4d4943415252"
#define AUDIO_UUID  "8e7f0002-4d41-4b45-9b51-4d4943415252"
#define CMD_UUID    "8e7f0003-4d41-4b45-9b51-4d4943415252"
#define STATUS_UUID "8e7f0004-4d41-4b45-9b51-4d4943415252"

static BLEServer* server = nullptr;
static BLECharacteristic* chAudio = nullptr;
static BLECharacteristic* chStatus = nullptr;
static volatile bool connected = false;
static volatile uint16_t connId = 0;
#if defined(CONFIG_NIMBLE_ENABLED)
static volatile bool audioSub = false;
class AudioCb : public BLECharacteristicCallbacks {
  void onSubscribe(BLECharacteristic*, ble_gap_conn_desc*, uint16_t subValue) override {
    audioSub = (subValue & 1) != 0;               // Bit 0 = Benachrichtigungen an
    noteActivity();
  }
};
static bool audioSubscribed() { return audioSub; }
#else
static BLE2902* audioCccd = nullptr;
static bool audioSubscribed() { return audioCccd && audioCccd->getNotifications(); }
#endif

class ServerCb : public BLEServerCallbacks {
  void onConnect(BLEServer* s) override {
    connected = true; connId = s->getConnId();
    noteActivity();
  }
  void onDisconnect(BLEServer*) override {
    connected = false; G.bleLinked = false;
#if defined(CONFIG_NIMBLE_ENABLED)
    audioSub = false;
#endif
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
  int16_t* pcm = (int16_t*)bigAlloc(BLOCK_FRAMES * NUM_CH * sizeof(int16_t));
  AdpcmState st[NUM_CH];
  uint64_t pos = 0; uint32_t seq = 0; bool wasSending = false;
  for (;;) {
    bool subscribed = connected && audioSubscribed();
    G.bleLinked = subscribed;
    if (subscribed && G.recording && pcm) {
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
        while (burst++ < 4 && (n = gLog.read(pos, pcm, frames, AR_BLE)) > 0) {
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
  if (!bleWanted()) return;                       // in den Einstellungen aus (Voreinstellung)
  // Schlägt der Start fehl (z. B. zu wenig Speicher), läuft das Gerät ohne Bluetooth weiter
  if (!BLEDevice::init(deviceId())) {
    G.bleState = -1;
    dlog("# Bluetooth startet nicht – das Gerät läuft ohne BLE weiter\n");
    return;
  }
  BLEDevice::setMTU(517);
  server = BLEDevice::createServer();
  BLEService* svc = server ? server->createService(SVC_UUID) : nullptr;
  if (!svc) { G.bleState = -1; dlog("# Bluetooth: Dienst lässt sich nicht anlegen – ohne BLE weiter\n"); return; }
  server->setCallbacks(new ServerCb());
  chAudio = svc->createCharacteristic(AUDIO_UUID, BLECharacteristic::PROPERTY_NOTIFY);
#if defined(CONFIG_NIMBLE_ENABLED)
  chAudio->setCallbacks(new AudioCb());
#else
  audioCccd = new BLE2902();
  chAudio->addDescriptor(audioCccd);
#endif
  BLECharacteristic* chCmd = svc->createCharacteristic(CMD_UUID, BLECharacteristic::PROPERTY_WRITE);
  chCmd->setCallbacks(new CmdCb());
  chStatus = svc->createCharacteristic(STATUS_UUID, BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
#if !defined(CONFIG_NIMBLE_ENABLED)
  chStatus->addDescriptor(new BLE2902());
#endif
  svc->start();
  BLEAdvertising* adv = BLEDevice::getAdvertising();
  adv->addServiceUUID(SVC_UUID);
  adv->setScanResponse(true);
  BLEDevice::startAdvertising();
  G.bleState = 1;
  xTaskCreatePinnedToCore(bleTask, "ble", STACK_BLE, nullptr, 3, nullptr, 0);
}
#else
void bleLinkBegin() {}
#endif
