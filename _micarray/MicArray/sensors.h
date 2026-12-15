#pragma once
#include <stdint.h>

// ---------------------------------------------------------------------
//  Eingebaute Sensoren des ESP32-S3 – alle optional:
//   • Touchfläche: Kupferfolie innen unter dem Deckel, ein Draht an GPIO14. Geht durch den Kunststoff.
//   • BOOT-Taste auf dem Board (GPIO0) – erreichbar, wenn das Gehäuse offen ist.
//   • Chip-Temperatur (im ESP eingebaut).
//
//  Touchfläche und BOOT-Taste bedienen sich gleich:
//   kurz (60 ms – 1 s)  = wie Doppeltipp: Aufnahme an/aus
//   3 s halten          = Einrichtungs-WLAN öffnen
//   über 20 s gedrückt  = gilt als hängend und zählt nicht, bis losgelassen
//  Die Touchfläche weckt auch aus dem Tiefschlaf: berühren und halten, bis die LEDs angehen.
//  Wecken per Touch gibt es erst, wenn die Fläche einmal wirklich berührt wurde (sonst weiß niemand, ob
//  sie angeschlossen ist). Weckt sie 3-mal in Folge ohne Finger (Feuchte, Störung), weckt sie nicht mehr,
//  bis sie wieder berührt wird – so kann sie das Gerät nie in eine Schleife aus Wecken und Schlafen bringen.
// ---------------------------------------------------------------------
enum class Press : uint8_t { None, Tap, Hold };
struct ButtonEvents { Press touch, boot; };

// ---- Touchfläche ----
bool touchBegin();                 // false: die Touch-Peripherie liefert keine Werte
// Nach dem Wecken per Touch: liegt der Finger noch auf? false = Fehlalarm (wird gezählt)
bool touchConfirmWake();
bool touchCanWake();               // läuft, ist an, wurde schon berührt und hat nicht zu oft falsch geweckt
bool touchPrepareSleep();          // vor dem Tiefschlaf: Ruhewert und Schwelle merken (false: Touch weckt nicht)
bool touchArmStored();             // Wecken mit dem gemerkten Ruhewert einschalten (auch beim schnellen Weiterschlafen)
uint8_t touchFalseWakes();
struct TouchView {
  bool running, on, pressed, seen, canWake;
  uint32_t raw, base;
  float deltaPct;                  // aktuelle Änderung gegenüber dem Ruhewert
  uint32_t lastStuckMs;            // 0 = nie; sonst millis() beim letzten "hängt"
};
void touchView(TouchView* v);

// ---- BOOT-Taste ----
bool bootBegin();                  // false: beim Start schon gedrückt (Taste klemmt oder COM-Leitung hält GPIO0)
bool bootPressed();
bool bootStuck();

// ---- beide abfragen (aus loop(), etwa alle 50 ms) ----
ButtonEvents sensorsPoll(uint32_t nowMs);

// ---- Chip-Temperatur ----
bool  tempBegin(float* c);         // false: nicht messbar
float chipTempC();                 // NAN, wenn nicht messbar
