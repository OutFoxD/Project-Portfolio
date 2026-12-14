#pragma once
#include <stdint.h>

enum class WakeReason : uint8_t { PowerOn, DoubleTap, UsbPlugged, TimerCheck, Other };

WakeReason powerWakeReason();   // warum sind wir aufgewacht?
void powerBegin();
uint16_t powerBatteryMv();
uint16_t powerAdcPinMv();   // Spannung direkt am GPIO1 (Akku/2), für die Diagnose
bool powerVbus();        // Ladegerät an der Ladebuchse (TP4056)
bool powerUsbHost();     // Rechner an der USB-Buchse des ESP angemeldet (und nicht im Ruhezustand)
// Strom von außen da? (dann kein Abschalten wegen leerem Akku)
inline bool powerExternal() { return powerVbus() || powerUsbHost(); }
// Alles herunterfahren und in den Tiefschlaf. Weckt bei Doppeltipp und beim Einstecken von USB.
[[noreturn]] void powerDeepSleep();
// Schneller Weg, wenn wir nur zum Prüfen aufgewacht sind (USB noch dran?)
[[noreturn]] void powerQuickSleep();
