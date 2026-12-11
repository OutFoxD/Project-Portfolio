#pragma once
#include <stdint.h>
// Web-Interface (Port 80): Status, Einstellungen, Aufnahmen auf der SD-Karte, Firmware-Update.
// Im Einrichtungs-WLAN zusätzlich Captive Portal (Seite öffnet sich beim Verbinden von selbst).
void     webBegin();       // vom WLAN-Task aufgerufen, sobald WLAN oder Einrichtungs-WLAN läuft
void     webStop();
uint32_t webLastRequestMs();
