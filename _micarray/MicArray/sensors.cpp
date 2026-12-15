#include <Arduino.h>
#include <math.h>
#include "sensors.h"
#include "pins.h"
#include "config.h"
#include "settings.h"
#include "shared.h"

// ---------------- Taster-Logik (Touchfläche und BOOT-Taste gleich) ----------------
struct Btn {
  bool down = false;       // gerade gedrückt
  bool held = false;       // "gehalten" schon gemeldet
  bool stuck = false;      // zu lange gedrückt: zählt nicht, bis losgelassen
  bool ignore = false;     // dieser Druck zählt nicht (Weck-Berührung, beim Start gedrückt)
  uint32_t since = 0;
  Press step(bool pressed, uint32_t now) {
    if (pressed) {
      if (!down) { down = true; since = now; held = false; }
      uint32_t d = now - since;
      if (d > BTN_STUCK_MS) stuck = true;
      if (stuck || ignore) return Press::None;
      if (!held && d >= BTN_HOLD_MS) { held = true; return Press::Hold; }
      return Press::None;
    }
    if (!down) return Press::None;
    down = false;
    uint32_t d = now - since;
    bool skip = stuck || ignore || held;
    stuck = ignore = false;
    return !skip && d >= BTN_TAP_MIN_MS && d < BTN_TAP_MAX_MS ? Press::Tap : Press::None;
  }
};

// ---------------- Touchfläche ----------------
static Btn tBtn;
static bool touchRunning = false;     // Peripherie liefert Werte
static bool seen = false;             // schon einmal wirklich berührt
static float base = 0;                // Ruhewert ohne Finger
static uint32_t lastRaw = 0;
static bool tDown = false;            // über der Schwelle (mit Hysterese)
static uint32_t lastStuck = 0;
// Übersteht den Tiefschlaf: womit eingeschlafen wurde und wie oft Touch ohne Finger geweckt hat
static RTC_DATA_ATTR uint32_t sleepBase = 0, sleepDelta = 0;
static RTC_DATA_ATTR uint8_t  falseWakes = 0;

static uint32_t readAvg(int n, int gapMs) {
  uint32_t s = 0; int k = 0;
  for (int i = 0; i < n; i++) {
    uint32_t v = touchRead(PIN_TOUCH);
    if (v) { s += v; k++; }
    if (gapMs) delay(gapMs);
  }
  return k ? s / k : 0;
}

bool touchBegin() {
  touchRead(PIN_TOUCH);                // richtet den Kanal ein; die ersten Werte sind noch nicht gefiltert
  delay(20);
  uint32_t r = readAvg(6, 4);
  touchRunning = r > 0;
  lastRaw = r; base = (float)r;
  seen = S.touchSeen;
  return touchRunning;
}

bool touchConfirmWake() {
  bool ok = false;
  if (touchRunning && sleepBase && sleepDelta) {
    // Der Finger liegt noch auf, wenn der Wert innerhalb von 300 ms über dem Ruhewert vom Einschlafen liegt.
    uint32_t t0 = millis();
    do {
      uint32_t r = touchRead(PIN_TOUCH);
      if (r > sleepBase + sleepDelta) { ok = true; break; }
      delay(10);
    } while (millis() - t0 < 300);
  }
  if (ok) {
    falseWakes = 0;
    base = (float)sleepBase;           // gemessen wurde eben mit Finger – der alte Ruhewert stimmt
    tBtn.down = true; tBtn.since = millis(); tBtn.ignore = true;   // Loslassen schaltet die Aufnahme nicht gleich aus
    tDown = true;
  } else if (falseWakes < 255) falseWakes++;
  return ok;
}

uint8_t touchFalseWakes() { return falseWakes; }

bool touchCanWake() { return touchRunning && S.touch > 0 && seen && falseWakes < TOUCH_FALSE_WAKES; }

bool touchArmStored() {
  if (!sleepBase || !sleepDelta || falseWakes >= TOUCH_FALSE_WAKES) return false;
  touchSleepWakeUpEnable(PIN_TOUCH, sleepDelta);   // Schwelle relativ zum Ruhewert der Touch-Hardware
  return true;
}

bool touchPrepareSleep() {
  if (!touchCanWake() || base < 1) { sleepBase = sleepDelta = 0; return false; }
  sleepBase = (uint32_t)base;
  sleepDelta = (uint32_t)(base * S.touch / 100.0f);
  if (!sleepDelta) sleepDelta = 1;
  return true;
}

static Press touchPoll(uint32_t now) {
  if (!touchRunning) return Press::None;
  uint32_t r = touchRead(PIN_TOUCH);
  if (!r) return Press::None;                                  // Lesefehler: nichts ändern
  lastRaw = r;
  if (!S.touch) { tDown = false; tBtn = Btn(); base += (r - base) * 0.25f; return Press::None; }
  float on = base * (1 + S.touch / 100.0f), off = base * (1 + S.touch / 200.0f);
  bool pressed = tDown ? r > off : r > on;
  tDown = pressed;
  // Ruhewert nachführen (Feuchte, Temperatur): nach unten schnell, nach oben langsam
  if (!pressed) base += (r - base) * (r < base ? 0.25f : 1.0f / 64);
  Press p = tBtn.step(pressed, now);
  if (tBtn.stuck) {                                            // dauernd "berührt": Wasser, Metall, Drift
    base = (float)r; tDown = false; lastStuck = now ? now : 1;
  }
  if (p != Press::None) {
    falseWakes = 0;
    if (!seen) { seen = true; settingsMarkTouchSeen(); }       // jetzt ist sicher: die Fläche ist angeschlossen
  }
  return p;
}

void touchView(TouchView* v) {
  v->running = touchRunning; v->on = S.touch > 0; v->pressed = tDown; v->seen = seen; v->canWake = touchCanWake();
  v->raw = lastRaw; v->base = (uint32_t)base;
  v->deltaPct = base > 0 ? (lastRaw - base) * 100.0f / base : 0;
  v->lastStuckMs = lastStuck;
}

// ---------------- BOOT-Taste ----------------
static Btn bBtn;
static bool bootRunning = false;

bool bootBegin() {
  pinMode(PIN_BOOT, INPUT_PULLUP);
  bootRunning = true;
  if (digitalRead(PIN_BOOT) == LOW) {      // beim Start schon unten: zählt erst nach dem Loslassen
    bBtn.down = true; bBtn.since = millis(); bBtn.ignore = true;
    return false;
  }
  return true;
}
bool bootPressed() { return bootRunning && digitalRead(PIN_BOOT) == LOW; }
bool bootStuck() { return bBtn.stuck || (bBtn.ignore && bBtn.down); }

ButtonEvents sensorsPoll(uint32_t now) {
  ButtonEvents e{Press::None, Press::None};
  e.touch = touchPoll(now);
  if (bootRunning) e.boot = bBtn.step(digitalRead(PIN_BOOT) == LOW, now);
  return e;
}

// ---------------- Chip-Temperatur ----------------
static bool tempRunning = false;
bool tempBegin(float* c) {
  float t = temperatureRead();
  tempRunning = !isnan(t);
  if (c) *c = t;
  return tempRunning;
}
float chipTempC() { return tempRunning ? temperatureRead() : NAN; }
