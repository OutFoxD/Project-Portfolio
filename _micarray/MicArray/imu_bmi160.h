#pragma once
#include <stdint.h>

// Minimaler BMI160-Treiber: Doppeltipp (weckt über INT1) + Bewegungserkennung
// coldStart=false nach Aufwachen: Einstellungen bleiben erhalten. Fehlt der Sensor, tun alle Funktionen nichts.
bool imuBegin(bool coldStart, uint8_t* idOut = nullptr);
bool imuPresent();
bool imuBusUp();      // I2C gestartet (Diagnose kann den Bus abfragen)
void imuSetAwake(bool awake);   // wach: Doppeltipp + Bewegung; Schlaf: nur Doppeltipp
// Fragt die Interrupt-Flags ab und setzt sie zurück
struct ImuEvents { bool doubleTap; bool motion; };
ImuEvents imuPoll();
void imuClearLatch();
void imuSetTapThreshold(uint8_t th);   // 4..20 (x 62,5 mg), sofort wirksam
// Liegt das Gerät auf dem Kopf? (z-Achse zeigt nach unten, kaum Bewegung)
bool imuUpsideDown();
// Diagnose: Chip-ID (0xD1 = BMI160), Beschleunigung in g (Gehäuse-Achsen, z nach oben), Pegel an INT1
bool imuProbe(uint8_t* chipId, float acc[3], bool* intPin);
// Diagnose: welche I2C-Adressen antworten? (schreibt bis zu max Adressen, gibt die Anzahl zurück)
int i2cScan(uint8_t* found, int max);
