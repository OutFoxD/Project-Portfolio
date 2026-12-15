#include <Arduino.h>
#include <Wire.h>
#include "imu_bmi160.h"
#include "pins.h"
#include "config.h"
#include "shared.h"
#include "settings.h"

// Register (BMI160-Datenblatt)
static const uint8_t ADDR          = 0x68;   // SAO an GND
static const uint8_t R_CHIP_ID     = 0x00;   // = 0xD1
static const uint8_t R_ACC_X       = 0x12;   // 6 Byte: x, y, z (int16, little endian)
static const uint8_t R_INT_STATUS0 = 0x1C;   // bit2 anymotion, bit4 double tap
static const uint8_t R_ACC_CONF    = 0x40;
static const uint8_t R_ACC_RANGE   = 0x41;
static const uint8_t R_INT_EN0     = 0x50;
static const uint8_t R_INT_OUT     = 0x53;
static const uint8_t R_INT_LATCH   = 0x54;
static const uint8_t R_INT_MAP0    = 0x55;
static const uint8_t R_INT_MOTION0 = 0x5F;
static const uint8_t R_INT_MOTION1 = 0x60;
static const uint8_t R_INT_TAP0    = 0x63;
static const uint8_t R_INT_TAP1    = 0x64;
static const uint8_t R_CMD         = 0x7E;

static bool busUp = false;     // I2C gestartet (sonst wird der Bus gar nicht angefasst)
static bool present = false;   // BMI160 hat sich gemeldet – nur dann arbeiten die Funktionen unten
bool imuPresent() { return present; }
bool imuBusUp() { return busUp; }

// Der Bus wird aus mehreren Tasks benutzt: Hauptschleife (Tipps, Lage), USB/WLAN (Diagnose, Einstellungen).
// Wire sperrt nur die Übertragung selbst, nicht das Abholen der Bytes danach – ohne eigene Sperre liest ein Task
// die Antwort des anderen. Jeder Zugriff unten hält deshalb diese Sperre, wartet aber höchstens 100 ms:
// ein hängender Bus darf keinen zweiten Task mitnehmen (der hängende Task selbst fällt dem Watchdog auf).
static SemaphoreHandle_t busMx = nullptr;
struct BusLock {
  bool ok;
  BusLock() : ok(busMx && xSemaphoreTake(busMx, pdMS_TO_TICKS(100)) == pdTRUE) {}
  ~BusLock() { if (ok) xSemaphoreGive(busMx); }
};

static bool wr(uint8_t reg, uint8_t val) {
  BusLock l; if (!l.ok) return false;
  Wire.beginTransmission(ADDR);
  Wire.write(reg); Wire.write(val);
  return Wire.endTransmission() == 0;
}
// n Register ab reg lesen; false, wenn nicht alle kamen
static bool rdn(uint8_t reg, uint8_t* buf, int n) {
  BusLock l; if (!l.ok) return false;
  Wire.beginTransmission(ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)ADDR, n) != n) { while (Wire.available()) Wire.read(); return false; }
  for (int i = 0; i < n; i++) buf[i] = Wire.read();
  return true;
}
static uint8_t rd(uint8_t reg) { uint8_t v; return rdn(reg, &v, 1) ? v : 0xFF; }
static bool rdAcc(int16_t v[3]) {
  uint8_t b[6];
  if (!rdn(R_ACC_X, b, 6)) return false;
  for (int i = 0; i < 3; i++) v[i] = (int16_t)(b[2 * i] | (b[2 * i + 1] << 8));
  return true;
}

void imuClearLatch() { if (present) wr(R_CMD, 0xB1); }   // int_reset

bool imuBegin(bool coldStart, uint8_t* idOut) {
  if (!busMx) busMx = xSemaphoreCreateMutex();
  busUp = busMx && Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, 400000);
  if (busUp) Wire.setTimeOut(20);              // hängender Bus: nicht lange warten
  pinMode(PIN_IMU_INT, INPUT_PULLDOWN);        // Gegentakt-Ausgang; ohne Sensor bleibt der Pin LOW
  uint8_t id = busUp ? rd(R_CHIP_ID) : 0xFF;
  if (idOut) *idOut = id;
  present = id == 0xD1;
  if (!present) { dlog("# BMI160 nicht gefunden (ID 0x%02X) – ohne Doppeltipp, Bewegung und Wecken per Tipp\n", id); return false; }
  if (!coldStart) { imuClearLatch(); return true; }   // nach dem Aufwachen läuft er schon richtig

  wr(R_CMD, 0xB6); delay(60);                  // Soft-Reset
  wr(R_CMD, 0x11); delay(10);                  // Beschleunigung: normal mode (Gyro bleibt aus)
  wr(R_ACC_CONF, 0x29);                        // 200 Hz, normaler Filter (nötig für Tipp-Erkennung)
  wr(R_ACC_RANGE, 0x03);                       // ±2 g
  wr(R_INT_TAP0, 0x04);                        // Doppeltipp-Fenster 250 ms, quiet 30 ms, shock 50 ms
  wr(R_INT_TAP1, S.tap & 0x1F);                // Schwelle (Web-Interface)
  wr(R_INT_MOTION0, 0x01);                     // Bewegung: 2 Messungen in Folge
  wr(R_INT_MOTION1, MOTION_THRESHOLD);         // Bewegung: Schwelle
  wr(R_INT_OUT, 0x0A);                         // INT1: an, push-pull, high-aktiv, Pegel
  wr(R_INT_LATCH, 0x0F);                       // gespeichert, bis int_reset
  wr(R_INT_MAP0, 0x10);                        // nur Doppeltipp auf INT1 (= Weckleitung)
  imuSetAwake(true);
  imuClearLatch();
  return true;
}

void imuSetAwake(bool awake) {
  if (!present) return;
  // Doppeltipp immer, Bewegung nur im Wachzustand (setzt dann nur das Status-Bit)
  wr(R_INT_EN0, awake ? (0x10 | 0x07) : 0x10);
}

ImuEvents imuPoll() {
  ImuEvents e{false, false};
  if (!present) return e;
  uint8_t s = rd(R_INT_STATUS0);
  if (s == 0xFF) return e;
  e.doubleTap = s & 0x10;
  e.motion = s & 0x04;
  if (s & 0x14) imuClearLatch();
  return e;
}

void imuSetTapThreshold(uint8_t th) {
  if (!present) return;
  if (th < 4) th = 4;
  if (th > 20) th = 20;
  wr(R_INT_TAP1, th & 0x1F);
}

bool imuProbe(uint8_t* chipId, float acc[3], bool* intPin) {
  *intPin = digitalRead(PIN_IMU_INT) == HIGH;
  acc[0] = acc[1] = acc[2] = 0;
  *chipId = 0;
  if (!busUp) return false;
  *chipId = rd(R_CHIP_ID);
  if (*chipId != 0xD1) return false;
  int16_t v[3];
  if (!rdAcc(v)) return true;
  for (int i = 0; i < 3; i++) acc[i] = v[i] / 16384.0f;
  if (IMU_IN_LID) { acc[1] = -acc[1]; acc[2] = -acc[2]; }   // im Deckel um die x-Achse gedreht
  return true;
}

int i2cScan(uint8_t* found, int max) {
  int n = 0;
  if (!busUp) return 0;
  for (uint8_t a = 0x08; a < 0x78 && n < max; a++) {
    BusLock l; if (!l.ok) break;                // je Adresse sperren: andere warten nie auf den ganzen Suchlauf
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) found[n++] = a;
  }
  return n;
}

bool imuUpsideDown() {
  if (!present) return false;
  int16_t v[3];
  if (!rdAcc(v)) return false;
  // ±2 g: 16384 = 1 g. Auf dem Kopf: z < -0,8 g, x/y < 0,3 g. Im Deckel liegt der Sensor umgedreht.
  int32_t z = IMU_IN_LID ? -(int32_t)v[2] : (int32_t)v[2];
  return z < -13000 && abs(v[0]) < 5000 && abs(v[1]) < 5000;
}
