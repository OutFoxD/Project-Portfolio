#pragma once
#include "config.h"

// ---------------------------------------------------------------------
//  Klatsch-Kalibrierung
//  Ein Klatscher ungefähr mittig über dem Gerät (30–50 cm über den LEDs, bis ~15°
//  daneben ist ok) erreicht alle vier Mics fast gleichzeitig und gleich laut. Die
//  Schräglage wird aus den Diagonalen herausgerechnet, der Rest ist ein Fehler des
//  Geräts und wird ausgeglichen:
//   • Zeitversatz zwischen den beiden I2S-Blöcken (Mic 1/3 gegen Mic 2/4)
//   • Empfindlichkeit der vier Mics (INMP441/MS3625 streuen bis ±3 dB)
//   • Grundrauschen des Raums vor dem Klatscher (für die Stille-Erkennung)
// ---------------------------------------------------------------------
bool   calibBegin();               // false: kein Speicher – dann ohne Klatsch-Kalibrierung
bool   calibReady();
float* calibBuffer(int ch);        // Fenster rund um den Klatscher (vom Audio-Task befüllt)
bool   calibBusy();
void   calibSignal(float bgRms);   // Audio-Task: Fenster ist voll -> auswerten
bool   calibLoadStored();          // letzte gute Kalibrierung aus dem Flash anwenden
void   calibForget();              // gespeicherte Kalibrierung verwerfen
