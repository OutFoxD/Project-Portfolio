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
// Eine Änderung = apiSetOne (ein- oder mehrmals) + apiFinishSettings, immer im selben Task. Der erste apiSetOne sperrt
// die Einstellungen für andere Tasks (Web und USB gleichzeitig), apiFinishSettings gibt sie wieder frei.
bool   apiSetOne(const char* key, const char* value, bool* restart);
size_t apiFinishSettings(bool ok, bool restart, const char* badKey, char* out, size_t len);
void   apiBegin();                                // einmal in setup(), bevor die Tasks laufen
// Befehle: rec_on rec_off recal forget_cal identify sleep restart setup_on setup_off factory
size_t apiCommand(const char* name, char* out, size_t len);
size_t apiScan(char* out, size_t len);       // WLAN-Netze in der Nähe (dauert 2–4 s)
// Selbsttest: Mics (Pegel, stumm/klemmt/übersteuert), I2S-Busse, BMI160, LEDs, Strom, System, Hinweise.
// full = zusätzlich I2C-Bus absuchen (~30 ms). Braucht ~3 kB Puffer.
size_t apiDiag(char* out, size_t len, bool full);
size_t apiLevels(char* out, size_t len);      // Pegel je Mic (letzte ~250 ms) – für die Live-Anzeige
// Dasselbe als lesbarer Text für jedes Terminal (Befehl DIAG)
size_t apiDiagText(char* out, size_t len);
void   urlDecode(char* s);                   // in place
// Befehl einer Server-Nachricht (WebSocket): Wert von "cmd" (sonst "type") auf oberster Ebene eines JSON-Objekts,
// oder die ganze Nachricht als JSON-Text ("start"). false = kein Befehl. Andere Felder zählen nicht – früher startete
// jede Nachricht, in der irgendwo "start" stand, eine Aufnahme.
bool   wsCommand(const char* msg, size_t len, char* out, size_t outLen);
const char* hostName();                      // "micarray-3f2a" -> http://micarray-3f2a.local
// Warum die Verbindung zum WLAN abriss / nicht zustande kam (wifi_err_reason_t), kurz auf Deutsch; 0 = "".
// Unbekannte Codes: "Getrennt (Code n)" in buf.
const char* wifiReasonText(uint16_t reason, char* buf, size_t n);
