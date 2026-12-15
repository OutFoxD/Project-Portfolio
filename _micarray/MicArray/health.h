#pragma once
#include <stdint.h>
#include <stddef.h>

// ---------------------------------------------------------------------
//  Gesundheit der Bauteile + Startwächter
//
//  Jedes Bauteil ist optional: fehlt es oder startet es nicht, läuft das Gerät ohne es weiter.
//  Vor dem Start eines Moduls merkt sich der Wächter in einem Speicher, der einen Neustart übersteht
//  (RTC), welches Modul gerade startet. Stürzt das Gerät dabei ab (Absturz, Watchdog, Unterspannung),
//  wird genau dieses Modul beim nächsten Start übersprungen ("gesperrt"). Nach 3 Abstürzen ohne
//  10 min stabilen Betrieb (oder sauberes Schlafen nach ≥ 2 min) dazwischen startet das Gerät im Sicherheitsmodus: nur USB/COM,
//  Einstellungen und Diagnose. Eine Neustart-Schleife ist so nicht möglich.
//  Aufgehoben wird alles durch Strom weg, die RESET-Taste, neue Firmware oder den Befehl "guard_clear".
// ---------------------------------------------------------------------
enum Mod : uint8_t { M_NVS, M_AUDIO, M_IMU, M_LEDS, M_BLE, M_WIFI, M_BATT, M_TOUCH, M_BOOT, M_TEMP, M_CLIPS, M_COUNT };

enum class ModState : uint8_t {
  Off,       // nicht gestartet: abgeschaltet, Sicherheitsmodus oder (noch) nicht nötig
  Ok,
  Missing,   // nicht angeschlossen / nicht gefunden
  Failed,    // Start fehlgeschlagen, das Gerät läuft ohne dieses Modul
  Blocked,   // beim letzten Start dabei abgestürzt -> diesmal übersprungen
  Starting,  // startet gerade
  Unverified // läuft, meldet aber nichts zurück (WS2812-LEDs): ob es wirklich geht, zeigt nur ein Test
};

void healthBegin();                    // ganz am Anfang von setup()
bool healthMayStart(Mod m);            // false: gesperrt oder Sicherheitsmodus (Zustand ist dann gesetzt)
// Darf dieser Start länger als die üblichen 20 s dauern (z. B. Flash beim ersten Mal formatieren)? Nach healthEnter aufrufen.
uint16_t healthStarting();             // Bitmaske der Module, die gerade starten (healthEnter … healthLeave)
void healthAllowLongStart(Mod m, uint32_t ms);
void healthEnter(Mod m);               // "Modul m startet jetzt" (übersteht einen Absturz)
void healthLeave(Mod m, ModState s, const char* note = "");   // Start beendet
void healthSet(Mod m, ModState s, const char* note = "");
ModState healthState(Mod m);
inline bool healthOk(Mod m) { return healthState(m) == ModState::Ok; }
const char* healthName(Mod m);
const char* healthKey(Mod m);          // kurz, für JSON: "audio", "imu", …
const char* healthStateName(ModState s);
const char* healthNote(Mod m);
bool healthSafeMode();
void healthLoop(uint32_t nowMs);       // stabil: Absturzzähler zurücksetzen; hängende Starts melden
void healthCleanSleep(uint32_t nowMs);   // vor dem Schlafen: nach ≥ 2 min Laufzeit Absturzzähler zurück
void healthClear();                    // Sperren, Zähler und Sicherheitsmodus löschen (danach neu starten)
const char* healthFirmwareId();        // Anfang der ELF-SHA256 der laufenden Firmware (wie im Startprotokoll)

struct HealthInfo {
  uint8_t  crashes;          // Abstürze in Folge
  uint16_t blocked;          // gesperrte Module (Bitmaske 1 << Mod)
  uint16_t lastCrashMods;    // beim letzten Absturz gerade startende Module
  const char* lastReset;     // Grund des letzten Neustarts
  bool     lastWasCrash;
  bool     safe;
  uint32_t boots;            // Starts seit dem Einschalten
};
void healthInfo(HealthInfo* h);
size_t healthModList(uint16_t mask, char* out, size_t len);   // "Bluetooth, WLAN"
