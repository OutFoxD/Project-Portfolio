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
  bool     wifiOn;              // „Mit WLAN verbinden“: aus = Station getrennt, Zugangsdaten bleiben (ab 2.6)
  bool     wsEnable;
  char     wsUrl[128];          // ws://host:port/pfad  oder  wss://…
  char     wsToken[65];         // optional, wird im hello + als Header mitgeschickt
  uint8_t  bleMode;             // Bluetooth: 0 aus (Voreinstellung), 2 an. (1 = "automatisch" aus 2.4.1–2.4.2 wird zu aus)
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
// Einrichtungscode: 8 Ziffern = Passwort des Einrichtungs-WLANs und Admin-Passwort ab Werk. Bis 2.4.3 wurde er aus der
// MAC berechnet – die sendet das Einrichtungs-WLAN aber offen (BSSID), und die Rechnung steht im öffentlichen Code: jeder
// in Funkreichweite hätte ihn ausrechnen können. Ab 2.4.4 ist er zufällig, wird einmal erzeugt (beim ersten Start des
// Funks: dann liefert esp_random() echten Zufall) und bleibt im Flash, auch bei Werkseinstellungen (Bereich "ident").
void        identBegin(bool load);           // beim Start; load: gespeicherten Code lesen (nicht, wenn der Speicher gesperrt ist)
const char* setupCode();                     // erzeugt ihn beim ersten Aufruf – nur mit laufendem Funk aufrufen
const char* setupCodeShown();                // nur anzeigen: "" solange noch keiner erzeugt wurde
const char* adminPassword();                 // S.adminPass oder setupCode()
bool        wifiConfigured();                // WLAN eingetragen (auch wenn ausgeschaltet)
bool        wifiStationOn();                 // eingetragen und „Mit WLAN verbinden“ an: die Station soll verbinden
// Soll Bluetooth laufen? Nur, wenn es in den Einstellungen an ist. BLE braucht fast den ganzen internen Arbeitsspeicher
// (am Gerät gemessen: mit BLE 0 kB frei, ohne 82 kB) – dann fehlt er für WLAN-Verbindungen, das Handy kommt nicht ins
// Einrichtungs-WLAN ("Verbindungsfehler"). "Automatisch" (nur ohne eingetragenes WLAN) half dabei nicht: genau ohne
// eingetragenes WLAN braucht das Einrichtungs-WLAN den Speicher am dringendsten. Deshalb ab 2.4.3 aus ab Werk.
bool        bleWanted(uint8_t mode);
inline bool bleWanted() { return bleWanted(S.bleMode); }
size_t      jstr(char* out, size_t len, const char* s);   // "…" mit JSON-Escapes
// ws://host:port/pfad zerlegen
bool        parseWsUrl(const char* url, char* host, size_t hostLen, uint16_t* port, char* path, size_t pathLen, bool* ssl);
