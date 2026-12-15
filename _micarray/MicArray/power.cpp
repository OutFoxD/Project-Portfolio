#include <Arduino.h>
#include "esp_sleep.h"
#include "driver/rtc_io.h"
#include "driver/gpio.h"
#include "power.h"
#include "pins.h"
#include "config.h"
#include "sensors.h"

// Rechner an der USB-Buchse des ESP. Die Buchse hat keinen eigenen Spannungs-Pin zum ESP.
#if defined(ARDUINO_USB_MODE) && ARDUINO_USB_MODE == 1
// Eingebaute USB-Seriell-Schnittstelle des Chips (gleicher Port für Firmware und Flashen):
// angesteckt = der Rechner schickt Start-of-Frame-Pakete; Terminal offen = Serial ist "verbunden".
static void usbWatchBegin() {}
bool powerUsbHost() { return HWCDC::isPlugged() || (bool)Serial; }
#elif defined(ARDUINO_USB_MODE) && ARDUINO_USB_MODE == 0
// TinyUSB: über die USB-Ereignisse (angemeldet / Bus im Ruhezustand – Abstecken zeigt sich als Ruhezustand)
#include "USB.h"
static volatile bool usbUp = false;
static void usbEvent(void*, esp_event_base_t base, int32_t id, void*) {
  if (base != ARDUINO_USB_EVENTS) return;
  if (id == ARDUINO_USB_STARTED_EVENT || id == ARDUINO_USB_RESUME_EVENT) usbUp = true;
  else if (id == ARDUINO_USB_STOPPED_EVENT || id == ARDUINO_USB_SUSPEND_EVENT) usbUp = false;
}
static void usbWatchBegin() { usbUp = (bool)USB; USB.onEvent(usbEvent); }
bool powerUsbHost() { return usbUp; }
#else
static void usbWatchBegin() {}
bool powerUsbHost() { return false; }
#endif

// Weckt der Doppeltipp? Nur wenn der BMI160 lief. Übersteht den Tiefschlaf (für den Prüf-Weckruf).
static RTC_DATA_ATTR bool sleepWithTap = false;
static RTC_DATA_ATTR bool sleepWithTouch = false;
bool powerSleptWithTap() { return sleepWithTap; }

WakeReason powerWakeReason() {
  switch (esp_sleep_get_wakeup_cause()) {
    case ESP_SLEEP_WAKEUP_EXT1: {
      uint64_t st = esp_sleep_get_ext1_wakeup_status();
      if (st & (1ULL << PIN_IMU_INT)) return WakeReason::DoubleTap;
      if (st & (1ULL << PIN_VBUS_DET)) return WakeReason::UsbPlugged;
      return WakeReason::Other;
    }
    case ESP_SLEEP_WAKEUP_TIMER: return WakeReason::TimerCheck;
    case ESP_SLEEP_WAKEUP_TOUCHPAD: return WakeReason::Touch;
    case ESP_SLEEP_WAKEUP_UNDEFINED: return WakeReason::PowerOn;
    default: return WakeReason::Other;
  }
}

bool powerTapPending() { return sleepWithTap && digitalRead(PIN_IMU_INT) == HIGH; }

void powerBegin() {
  pinMode(PIN_VBUS_DET, INPUT);
  // INT1 des BMI160 ist Gegentakt (treibt selbst). Fehlt der Sensor, hält der Pull-down den Pin
  // auf LOW – sonst würde ein offener Pin Doppeltipps vortäuschen und das Gerät ständig wecken.
  pinMode(PIN_IMU_INT, INPUT_PULLDOWN);
  usbWatchBegin();
  analogReadResolution(12);
  analogSetPinAttenuation(PIN_VBAT_ADC, ADC_11db);
}

static uint16_t adcPinMv() {
  uint32_t s = 0;
  for (int i = 0; i < 8; i++) s += analogReadMilliVolts(PIN_VBAT_ADC);
  return (uint16_t)(s / 8);
}
uint16_t powerAdcPinMv() { return adcPinMv(); }
uint16_t powerBatteryMv() { return (uint16_t)(adcPinMv() * BATT_DIVIDER); }

BattProbe powerProbeBattery(uint16_t* mv) {
  // Mit Teiler (R4/R5) am Pin zieht der interne Pull-down (~45 kΩ) die Spannung nur etwa auf die Hälfte;
  // ist der Pin offen (Teiler fehlt), fällt sie auf fast 0. Danach Pull-down wieder aus.
  uint16_t a = adcPinMv();
  gpio_pulldown_en((gpio_num_t)PIN_VBAT_ADC);
  delay(3);
  uint16_t pd = adcPinMv();
  gpio_pulldown_dis((gpio_num_t)PIN_VBAT_ADC);
  delay(3);
  uint16_t b = adcPinMv();
  uint16_t pin = (a + b) / 2;
  *mv = (uint16_t)(pin * BATT_DIVIDER);
  if (pin < 150) return BattProbe::NoBattery;                     // Teiler da, aber 0 V: kein Akku
  if (pd < 60) return BattProbe::Floating;                         // Pin offen: Messung unbrauchbar
  int d = (int)a - (int)b; if (d < 0) d = -d;
  if (d > 120) return BattProbe::Floating;                         // springt: Wackelkontakt / offen
  if (*mv < BATT_MIN_PLAUSIBLE_MV || *mv > BATT_MAX_PLAUSIBLE_MV) return BattProbe::Implausible;
  return BattProbe::Ok;
}

bool powerVbus() { return digitalRead(PIN_VBUS_DET) == HIGH; }

static void armAndSleep(bool tap, bool touch) {
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
  sleepWithTap = tap;
  sleepWithTouch = touch && touchArmStored();        // Touch-Treiber schaltet das Wecken und die RTC-Domäne selbst ein
  uint64_t mask = 0;
  if (tap) {
    mask |= 1ULL << PIN_IMU_INT;                       // Doppeltipp weckt
    rtc_gpio_pulldown_en((gpio_num_t)PIN_IMU_INT);     // offener Pin darf nicht wecken
    rtc_gpio_pullup_dis((gpio_num_t)PIN_IMU_INT);
    esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);   // sonst ist der Pull-down im Schlaf aus
  }
  if (powerVbus()) {
    // USB steckt schon: nicht auf "USB da" wecken (würde sofort wieder auslösen),
    // sondern regelmäßig prüfen, ob es abgesteckt wurde.
    esp_sleep_enable_timer_wakeup((uint64_t)VBUS_RECHECK_S * 1000000ULL);
  } else {
    mask |= 1ULL << PIN_VBUS_DET;                      // Einstecken weckt
  }
  if (mask) esp_sleep_enable_ext1_wakeup(mask, ESP_EXT1_WAKEUP_ANY_HIGH);
  esp_deep_sleep_start();
}

void powerDeepSleep(bool tapWake, bool touchWake) {
  if (touchWake) touchWake = touchPrepareSleep();    // Ruhewert jetzt merken
  armAndSleep(tapWake, touchWake);
  for (;;) {}
}

void powerQuickSleep() {
  armAndSleep(sleepWithTap, sleepWithTouch);
  for (;;) {}
}
