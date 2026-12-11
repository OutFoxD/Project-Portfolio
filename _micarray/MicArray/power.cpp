#include <Arduino.h>
#include "esp_sleep.h"
#include "power.h"
#include "pins.h"
#include "config.h"

WakeReason powerWakeReason() {
  switch (esp_sleep_get_wakeup_cause()) {
    case ESP_SLEEP_WAKEUP_EXT1: {
      uint64_t st = esp_sleep_get_ext1_wakeup_status();
      if (st & (1ULL << PIN_IMU_INT)) return WakeReason::DoubleTap;
      if (st & (1ULL << PIN_VBUS_DET)) return WakeReason::UsbPlugged;
      return WakeReason::Other;
    }
    case ESP_SLEEP_WAKEUP_TIMER: return WakeReason::TimerCheck;
    case ESP_SLEEP_WAKEUP_UNDEFINED: return WakeReason::PowerOn;
    default: return WakeReason::Other;
  }
}

void powerBegin() {
  pinMode(PIN_VBUS_DET, INPUT);
  analogReadResolution(12);
  analogSetPinAttenuation(PIN_VBAT_ADC, ADC_11db);
}

uint16_t powerBatteryMv() {
  uint32_t s = 0;
  for (int i = 0; i < 8; i++) s += analogReadMilliVolts(PIN_VBAT_ADC);
  return (uint16_t)((s / 8) * BATT_DIVIDER);
}

bool powerVbus() { return digitalRead(PIN_VBUS_DET) == HIGH; }

static void armAndSleep() {
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
  uint64_t mask = 1ULL << PIN_IMU_INT;                 // Doppeltipp weckt immer
  if (powerVbus()) {
    // USB steckt schon: nicht auf "USB da" wecken (würde sofort wieder auslösen),
    // sondern regelmäßig prüfen, ob es abgesteckt wurde.
    esp_sleep_enable_timer_wakeup((uint64_t)VBUS_RECHECK_S * 1000000ULL);
  } else {
    mask |= 1ULL << PIN_VBUS_DET;                      // Einstecken weckt
  }
  esp_sleep_enable_ext1_wakeup(mask, ESP_EXT1_WAKEUP_ANY_HIGH);
  esp_deep_sleep_start();
}

void powerDeepSleep() {
  armAndSleep();
  for (;;) {}
}

void powerQuickSleep() {
  armAndSleep();
  for (;;) {}
}
