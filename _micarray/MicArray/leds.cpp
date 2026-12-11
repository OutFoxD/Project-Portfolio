#include <Arduino.h>
#include <Adafruit_NeoPixel.h>
#include "leds.h"
#include "pins.h"
#include "shared.h"
#include "settings.h"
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
void ledsCalRejected() { rejectUntil = millis() + 600; }

static void ledTask(void*) {
  uint32_t t0 = millis(), last = millis();
  float blend = 0;                       // 0 = pulsieren, 1 = Dauerlicht
  for (;;) {
    uint32_t now = millis();
    float dt = (now - last) / (float)CAL_FADE_MS; last = now;
    // nach der Kalibrierung weich vom Pulsieren ins Dauerlicht überblenden
    if (G.calibrated) blend = blend + dt > 1.0f ? 1.0f : blend + dt;
    else blend = 0;
    if (enabled && xSemaphoreTake(ledMutex, pdMS_TO_TICKS(20))) {
      float br = S.led / 255.0f;
      float fr = 0, fg = 0, fb = 0;      // Zustand je Farbe 0..1 (für die Board-LED)
      strip.clear();
      if (G.active) {
        fb = 1;
        if (G.setupMode) fb = ((now / 400) % 2) ? 1.0f : 0.15f;     // Einrichtungs-WLAN offen: blinkt
        strip.setPixelColor(LED_IDX_ACTIVE, strip.Color(0, 0, scale8(255, br * fb)));
      }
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
      strip.show();
#if ONBOARD_LED_ENABLE
      const float bo = S.onboardLed ? S.onboardBright / 255.0f : 0.0f;
      onboard.setPixelColor(0, onboard.Color(scale8(255, bo * fr), scale8(255, bo * fg), scale8(255, bo * fb)));
      onboard.show();
#endif
      xSemaphoreGive(ledMutex);
    }
    vTaskDelay(pdMS_TO_TICKS(30));
  }
}

void ledsBegin() {
  ledMutex = xSemaphoreCreateMutex();
  strip.begin();
  strip.clear();
  strip.show();
#if ONBOARD_LED_ENABLE
  onboard.begin();
  onboard.clear();
  onboard.show();
#endif
  enabled = true;
  xTaskCreatePinnedToCore(ledTask, "leds", 3072, nullptr, 2, nullptr, 1);
}

void ledsOff() {
  enabled = false;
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
