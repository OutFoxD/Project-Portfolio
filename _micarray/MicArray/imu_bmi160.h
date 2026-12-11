#pragma once
#include <stdint.h>

// Minimaler BMI160-Treiber: Doppeltipp (weckt über INT1) + Bewegungserkennung
bool imuBegin(bool coldStart);  // coldStart=false nach Aufwachen: Einstellungen bleiben erhalten
void imuSetAwake(bool awake);   // wach: Doppeltipp + Bewegung; Schlaf: nur Doppeltipp
// Fragt die Interrupt-Flags ab und setzt sie zurück
struct ImuEvents { bool doubleTap; bool motion; };
ImuEvents imuPoll();
void imuClearLatch();
void imuSetTapThreshold(uint8_t th);   // 4..20 (x 62,5 mg), sofort wirksam
// Liegt das Gerät auf dem Kopf? (z-Achse zeigt nach unten, kaum Bewegung)
bool imuUpsideDown();
