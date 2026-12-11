#pragma once
#include <stdint.h>
void ledsBegin();   // Task: blau = an, rot pulsiert = Aufnahme, grün = Cloud
void ledsOff();     // alle aus (vor dem Schlafen)
void ledsFlash(uint8_t r, uint8_t g, uint8_t b, int times);   // kurzes Quittieren
void ledsCalRejected();   // Klatscher nicht brauchbar: rote LED flackert kurz
