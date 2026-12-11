#pragma once
#include <Arduino.h>

// ---------------------------------------------------------------------
//  Gemeinsame Funktionen für das Web-Interface (HTTP) und die
//  Einstellungsseite über USB (Web Serial). Alle Antworten sind JSON.
// ---------------------------------------------------------------------
size_t apiStatus(char* out, size_t len);     // Zustand, Akku, WLAN, Server, SD, Kalibrierung
size_t apiInfo(char* out, size_t len);       // Kennung, Version, Einrichtungs-WLAN + Code
// Einstellungen aus "k=v&k2=v2" (URL-kodiert) übernehmen und speichern.
// Gibt JSON {"ok":..,"restart":..,"error":".."} zurück.
size_t apiApplySettings(const char* urlencoded, char* out, size_t len);
// Wert einzeln setzen (aus WebServer-Argumenten). Rückgabe wie settingsSet.
bool   apiSetOne(const char* key, const char* value, bool* restart);
size_t apiFinishSettings(bool ok, bool restart, const char* badKey, char* out, size_t len);
// Befehle: rec_on rec_off recal forget_cal identify sleep restart setup_on setup_off factory
size_t apiCommand(const char* name, char* out, size_t len);
size_t apiScan(char* out, size_t len);       // WLAN-Netze in der Nähe (dauert 2–4 s)
void   urlDecode(char* s);                   // in place
const char* hostName();                      // "micarray-3f2a" -> http://micarray-3f2a.local
