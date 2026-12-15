#pragma once
#include <stdint.h>
void ledsBegin();   // Task: blau = an, rot pulsiert = Aufnahme, grün = Cloud
void ledsOff();     // alle aus (vor dem Schlafen)
void ledsFlash(uint8_t r, uint8_t g, uint8_t b, int times);   // kurzes Quittieren
void ledsCalRejected();   // Klatscher nicht brauchbar: rote LED flackert kurz
// Diagnose: jede LED nacheinander rot, grün, blau (je 0,5 s), danach die Board-LED
void ledsTest();
// Läuft der Test? Dann: welche LED (0..LED_COUNT-1, LED_COUNT = Board-LED) und Farbe (0 rot, 1 grün, 2 blau)
bool ledsTestState(int* led, int* color);
const char* ledsBlueMode();          // was die blaue LED gerade zeigt: aus / blinkt / an / blitzt / schwach
