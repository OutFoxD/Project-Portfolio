#pragma once
#include <Arduino.h>

// ---------------------------------------------------------------------
//  Einstellungen zur Laufzeit (Flash/NVS, Namensraum "cfg").
//  Voreinstellungen kommen aus config.h; geändert wird über das Web-Interface,
//  per USB (Befehl SET) oder per WebSocket nicht (absichtlich).
// ---------------------------------------------------------------------
struct Settings {
  char     name[40];            // Anzeigename, z. B. "Raum Donau – vorne"
  char     wifiSsid[33];
  char     wifiPass[65];
  bool     wsEnable;
  char     wsUrl[128];          // ws://host:port/pfad  oder  wss://…
  char     wsToken[65];         // optional, wird im hello + als Header mitgeschickt
  uint8_t  bleMode;             // Bluetooth: 0 aus, 1 automatisch (nur ohne eingetragenes WLAN), 2 immer
  bool     sdEnable;
  bool     calEnable;
  bool     recOnUsb;
  uint16_t idleMin;             // Abschalten nach so vielen Minuten Stille (0 = nie)
  uint8_t  tap;                 // Doppeltipp-Schwelle 4..20
  uint8_t  led;                 // Helligkeit Status-LEDs 0..255
  bool     onboardLed;
  uint8_t  onboardBright;
  char     tz[48];
  char     adminPass[33];       // leer = Einrichtungscode
  bool     bench;               // Prüfplatz: nie schlafen, nie wegen Akku abschalten
  uint8_t  touch;               // Touchfläche: Schwelle in % über dem Ruhewert (0 = aus)
  bool     touchSeen;           // intern: Touchfläche wurde schon einmal berührt (taugt dann zum Wecken)
};
extern Settings S;

void        settingsLoad();
void        settingsDefaults();              // nur Voreinstellungen (Einstellungsspeicher gesperrt)
void        settingsSave();
void        settingsFactoryReset();          // löscht "cfg" (Kalibrierung bleibt)
void        settingsMarkTouchSeen();         // merkt sich nur diesen einen Wert (ohne alles neu zu schreiben)
// Setzt einen Wert (Schlüssel wie im JSON). restart=true, wenn erst nach Neustart wirksam.
// Gibt false zurück, wenn Schlüssel unbekannt oder Wert ungültig.
bool        settingsSet(const char* key, const char* value, bool* restart);
size_t      settingsJson(char* out, size_t len);   // ohne Passwörter
const char* setupCode();                     // 8 Ziffern, aus der MAC abgeleitet (WLAN- und Admin-Passwort ab Werk)
const char* adminPassword();                 // S.adminPass oder setupCode()
bool        wifiConfigured();
// Soll Bluetooth laufen? BLE und WLAN zusammen brauchen fast den ganzen internen Arbeitsspeicher – dann fehlt er
// für die Verbindungen (Seite im Einrichtungs-WLAN bricht ab). Deshalb "automatisch": nur, wenn kein WLAN eingetragen ist.
bool        bleWanted(uint8_t mode);
inline bool bleWanted() { return bleWanted(S.bleMode); }
size_t      jstr(char* out, size_t len, const char* s);   // "…" mit JSON-Escapes
// ws://host:port/pfad zerlegen
bool        parseWsUrl(const char* url, char* host, size_t hostLen, uint16_t* port, char* path, size_t pathLen, bool* ssl);
