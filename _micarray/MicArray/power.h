#pragma once
#include <stdint.h>

enum class WakeReason : uint8_t { PowerOn, DoubleTap, UsbPlugged, TimerCheck, Other };

WakeReason powerWakeReason();   // warum sind wir aufgewacht?
void powerBegin();
uint16_t powerBatteryMv();
bool powerVbus();
// Alles herunterfahren und in den Tiefschlaf. Weckt bei Doppeltipp und beim Einstecken von USB.
[[noreturn]] void powerDeepSleep();
// Schneller Weg, wenn wir nur zum Prüfen aufgewacht sind (USB noch dran?)
[[noreturn]] void powerQuickSleep();
