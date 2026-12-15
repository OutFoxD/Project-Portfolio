#include <Arduino.h>
#include <Adafruit_NeoPixel.h>
#include "leds.h"
#include "pins.h"
#include "shared.h"
#include "settings.h"
#include "audio.h"
#include <math.h>

static Adafruit_NeoPixel strip(LED_COUNT, PIN_LED_DATA, NEO_GRB + NEO_KHZ800);
#if ONBOARD_LED_ENABLE
static Adafruit_NeoPixel onboard(1, PIN_LED_ONBOARD, NEO_GRB + NEO_KHZ800);
#endif
static volatile bool enabled = false;
static SemaphoreHandle_t ledMutex;

static uint8_t scale8(uint8_t v, float f) { return (uint8_t)(v * f); }
static volatile uint32_t rejectUntil = 0;
static volatile uint32_t flashUntil = 0, flashColor = 0;
static volatile uint32_t testStart = 0;
static const uint32_t TEST_STEP_MS = 500, TEST_STEPS = (LED_COUNT + 1) * 3;
void ledsTest() { uint32_t t = millis(); testStart = t ? t : 1; }
bool ledsTestState(int* led, int* color) {
  if (!testStart) return false;
  uint32_t step = (millis() - testStart) / TEST_STEP_MS;
  if (step >= TEST_STEPS) { testStart = 0; return false; }
  *led = step / 3; *color = step % 3;
  return true;
}
void ledsCalRejected() { rejectUntil = millis() + 600; }

// Blau = WLAN. Eine Stelle für LED und Diagnose.
enum BlueMode { B_OFF, B_BLINK, B_ON, B_FLASH, B_DIM };
static BlueMode blueMode() {
  if (!G.active) return B_OFF;
  if (G.apUp) return B_BLINK;               // Einrichtungs-WLAN offen
  if (G.wifiUp) return B_ON;                // verbunden
  if (G.wifiSearching) return B_FLASH;      // sucht das gespeicherte WLAN
  return B_DIM;                             // ohne WLAN (aus, gesperrt): schwach = Gerät läuft
}
const char* ledsBlueMode() {
  static const char* const N[] = {"aus", "blinkt", "an", "blitzt", "schwach"};
  return N[blueMode()];
}

static void ledTask(void*) {
  uint32_t t0 = millis(), last = millis();
  float blend = 0;                       // 0 = pulsieren, 1 = Dauerlicht
  for (;;) {
    uint32_t now = millis();
    float dt = (now - last) / (float)CAL_FADE_MS; last = now;
    // REC pulsiert nur, solange die Aufnahme wirklich auf einen Klatscher wartet (Klatsch-Kalibrierung an, noch nicht
    // kalibriert, oder „Neu kalibrieren“). Danach weich ins Dauerlicht – mit Kalibrierung aus gleich Dauerlicht.
    if (!(G.recording && audioCalibrationArmed())) blend = blend + dt > 1.0f ? 1.0f : blend + dt;
    else blend = 0;
    if (enabled && xSemaphoreTake(ledMutex, pdMS_TO_TICKS(20))) {
      float br = S.led / 255.0f;
      float fr = 0, fg = 0, fb = 0;      // Zustand je Farbe 0..1 (für die Board-LED)
      strip.clear();
      switch (blueMode()) {                                // blau = WLAN
        case B_OFF:   fb = 0; break;
        case B_BLINK: fb = ((now / 400) % 2) ? 1.0f : 0.15f; break;
        case B_ON:    fb = 1; break;
        case B_FLASH: fb = (now % 2000) < 120 ? 1.0f : 0.0f; break;   // kurz alle 2 s
        case B_DIM:   fb = 0.12f; break;
      }
      if (fb > 0) strip.setPixelColor(LED_IDX_ACTIVE, strip.Color(0, 0, scale8(255, br * fb)));
      if (G.recording) {
        // vor der Kalibrierung: weiches Pulsieren ~1 Hz, nie ganz aus
        float ph = (now - t0) / 1000.0f * 2.0f * PI;
        float pulse = 0.25f + 0.75f * (0.5f + 0.5f * sinf(ph));
        float e = 0.5f - 0.5f * cosf(PI * blend);          // sanfter Übergang (S-Kurve)
        float f = pulse * (1.0f - e) + 1.0f * e;
        if (now < rejectUntil) f = ((now / 70) % 2) ? 1.0f : 0.1f;   // abgelehnt: kurz flackern
        fr = f;
        strip.setPixelColor(LED_IDX_REC, strip.Color(scale8(255, br * f), 0, 0));
      }
      if (G.cloud) { fg = 1; strip.setPixelColor(LED_IDX_CLOUD, strip.Color(0, scale8(255, br), 0)); }
      if ((int32_t)(flashUntil - now) > 0) {               // Quittieren / "Gerät finden"
        bool on = ((flashUntil - now) / 120) % 2;
        float k = on ? (S.led < 80 ? 80 : S.led) / 255.0f : 0.0f;
        uint8_t r = (flashColor >> 16) * k, g = ((flashColor >> 8) & 0xFF) * k, b = (flashColor & 0xFF) * k;
        for (int i = 0; i < LED_COUNT; i++) strip.setPixelColor(i, strip.Color(r, g, b));
        fr = fg = fb = on ? 1.0f : 0.0f;
      }
      int tl, tc;
      bool test = ledsTestState(&tl, &tc);
      if (test) {                                          // Diagnose: eine LED, eine Farbe
        strip.clear();
        uint8_t v = S.led < 80 ? 80 : S.led;
        if (tl < LED_COUNT) strip.setPixelColor(tl, strip.Color(tc == 0 ? v : 0, tc == 1 ? v : 0, tc == 2 ? v : 0));
      }
      strip.show();
#if ONBOARD_LED_ENABLE
      const float bo = S.onboardLed ? S.onboardBright / 255.0f : 0.0f;
      if (test) {
        uint8_t v = tl == LED_COUNT ? 60 : 0;
        onboard.setPixelColor(0, onboard.Color(tc == 0 ? v : 0, tc == 1 ? v : 0, tc == 2 ? v : 0));
      } else
        onboard.setPixelColor(0, onboard.Color(scale8(255, bo * fr), scale8(255, bo * fg), scale8(255, bo * fb)));
      onboard.show();
#endif
      xSemaphoreGive(ledMutex);
    }
    vTaskDelay(pdMS_TO_TICKS(30));
  }
}

void ledsBegin() {
  if (ledMutex) return;
  ledMutex = xSemaphoreCreateMutex();
  if (!ledMutex) return;
  strip.begin();
  strip.clear();
  strip.show();
#if ONBOARD_LED_ENABLE
  onboard.begin();
  onboard.clear();
  onboard.show();
#endif
  enabled = true;
  xTaskCreatePinnedToCore(ledTask, "leds", STACK_LEDS, nullptr, 2, nullptr, 1);
}

void ledsOff() {
  enabled = false;
  if (!ledMutex) return;                 // nie gestartet (gesperrt / Sicherheitsmodus)
  if (xSemaphoreTake(ledMutex, pdMS_TO_TICKS(100))) {
    strip.clear(); strip.show();
#if ONBOARD_LED_ENABLE
    onboard.clear(); onboard.show();
#endif
    xSemaphoreGive(ledMutex);
  }
}

void ledsFlash(uint8_t r, uint8_t g, uint8_t b, int times) {   // blockiert nicht, die LED-Task blinkt
  flashColor = ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
  flashUntil = millis() + times * 240;
}
