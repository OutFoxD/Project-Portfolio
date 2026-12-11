#pragma once
#include <Arduino.h>

bool storageBegin();        // SD-Karte einbinden, Schreib-Task starten
void storageStart();        // neue WAV-Datei beginnen (ab aktueller Position im AudioLog)
void storageStop();         // Datei sauber abschließen
bool storageBusy();         // true, solange eine Datei offen ist
uint32_t storageFreeMb();    // zuletzt gemessen (beim Start und nach jeder Aufnahme)
uint32_t storageTotalMb();
const char* storageOpenFile(); // gerade geschriebene Datei ("" wenn keine)
