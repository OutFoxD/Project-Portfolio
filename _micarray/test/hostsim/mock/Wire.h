#pragma once
#include <stdint.h>
#include <stddef.h>
// I2C mit nachgebautem BMI160 an 0x68 (fehlt bei SIM_FAIL=no_imu)
class TwoWire {
  uint8_t addr_ = 0, reg_ = 0, n_ = 0, rx_[8] = {}, rxLen_ = 0, rxPos_ = 0; bool begun_ = false;
public:
  bool begin(int sda, int scl, uint32_t freq);
  void setTimeOut(uint16_t) {}
  void beginTransmission(uint8_t a) { addr_ = a; n_ = 0; }
  size_t write(uint8_t v);
  uint8_t endTransmission(bool stop = true);
  uint8_t requestFrom(int a, int n);
  int available() { return rxLen_ - rxPos_; }
  int read() { return rxPos_ < rxLen_ ? rx_[rxPos_++] : -1; }
};
extern TwoWire Wire;
