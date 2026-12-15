#pragma once
#include <stdint.h>

enum class WakeReason : uint8_t { PowerOn, DoubleTap, UsbPlugged, TimerCheck, Other, Touch };

WakeReason powerWakeReason();   // warum sind wir aufgewacht?
void powerBegin();
uint16_t powerBatteryMv();
uint16_t powerAdcPinMv();   // Spannung direkt am GPIO1 (Akku/2), für die Diagnose
// Ist die Akkumessung brauchbar? (Teiler angeschlossen, Wert plausibel) – nur dann wird wegen Akku abgeschaltet
enum class BattProbe : uint8_t { Ok, NoBattery, Floating, Implausible };
BattProbe powerProbeBattery(uint16_t* mv);
bool powerTapPending();  // beim Prüf-Weckruf: wird gerade getippt? (nur wenn der Doppeltipp scharf war)
bool powerVbus();        // Ladegerät an der Ladebuchse (TP4056)
bool powerUsbHost();     // Rechner an der USB-Buchse des ESP angemeldet (und nicht im Ruhezustand)
// Strom von außen da? (dann kein Abschalten wegen leerem Akku)
inline bool powerExternal() { return powerVbus() || powerUsbHost(); }
// In den Tiefschlaf. Weckt beim Einstecken des Ladegeräts, bei Doppeltipp (tapWake: BMI160 läuft) und
// bei Berührung der Touchfläche (touchWake: sie wurde schon einmal berührt, siehe sensors.h).
[[noreturn]] void powerDeepSleep(bool tapWake, bool touchWake);
bool powerSleptWithTap();   // nach dem Aufwachen: war der Doppeltipp beim Einschlafen scharf?
// Schneller Weg, wenn wir nur zum Prüfen aufgewacht sind (USB noch dran?)
[[noreturn]] void powerQuickSleep();
