#include <Arduino.h>
#include <esp_system.h>
#include <esp_attr.h>
#include <esp_app_desc.h>
#include "health.h"

static const uint32_t MAGIC = 0x4D414732;          // "MAG2"
static const uint8_t  SAFE_AFTER_CRASHES = 3;
static const uint32_t STABLE_MS = 10UL * 60000UL;  // so lange ohne Absturz -> Zähler zurück
static const uint32_t CLEAN_SLEEP_MS = 2UL * 60000UL;   // sauber schlafen gelegt nach so langer Laufzeit -> auch
static const uint32_t HANG_MS   = 20000;           // Start dauert länger -> als hängend melden
static uint32_t hangMs[M_COUNT];                     // je Bauteil, Voreinstellung HANG_MS

struct GuardMem {
  uint32_t magic;
  char     fw[12];         // Firmware, zu der die Sperren gehören
  uint16_t inProgress;     // Module, die gerade starten
  uint16_t blocked;        // nach Absturz gesperrt
  uint16_t lastCrashMods;
  uint8_t  crashes;
  uint8_t  safe;
  uint32_t boots;
  uint32_t check;
};
static RTC_NOINIT_ATTR GuardMem gm;

static ModState    st[M_COUNT];
static char        note[M_COUNT][56];
static uint32_t    enterMs[M_COUNT];
static const char* resetText = "";
static bool        lastWasCrash = false;
static bool        stableDone = false;
static char        fwId[12] = "";

static uint32_t checksum(const GuardMem& m) {
  const uint8_t* p = (const uint8_t*)&m;
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < offsetof(GuardMem, check); i++) { h ^= p[i]; h *= 16777619u; }
  return h;
}
static void save() { gm.check = checksum(gm); }

static const char* resetName(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON:   return "Einschalten";
    case ESP_RST_SW:        return "Neustart (Software)";
    case ESP_RST_PANIC:     return "Absturz";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:       return "Watchdog (hing fest)";
    case ESP_RST_DEEPSLEEP: return "Aufwachen";
    case ESP_RST_BROWNOUT:  return "Unterspannung";
    case ESP_RST_EXT:       return "RESET-Taste";
    case ESP_RST_USB:       return "USB";
    default:                return "anderer";
  }
}

const char* healthFirmwareId() {
  if (!fwId[0]) {
    char full[65] = "";
    esp_app_get_elf_sha256(full, sizeof(full));
    strncpy(fwId, full, 9); fwId[9] = 0;            // 9 Zeichen wie "ELF file SHA256:" im Startprotokoll
  }
  return fwId;
}

void healthBegin() {
  esp_reset_reason_t r = esp_reset_reason();
  resetText = resetName(r);
  bool valid = gm.magic == MAGIC && gm.check == checksum(gm) && !strcmp(gm.fw, healthFirmwareId());
  if (!valid || r == ESP_RST_POWERON || r == ESP_RST_EXT) {
    memset(&gm, 0, sizeof(gm));
    gm.magic = MAGIC;
    strncpy(gm.fw, healthFirmwareId(), sizeof(gm.fw) - 1);
  }
  lastWasCrash = r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT ||
                 r == ESP_RST_WDT || r == ESP_RST_BROWNOUT;
  if (lastWasCrash) {
    gm.lastCrashMods = gm.inProgress;
    gm.blocked |= gm.inProgress;            // dieses Modul hat den Absturz beim Start ausgelöst
    // Unterspannung: der Funk braucht den meisten Strom. Auch wenn der RTC-Speicher die Unterspannung
    // nicht überlebt hat, startet der Funk deshalb diesmal nicht.
    if (r == ESP_RST_BROWNOUT) gm.blocked |= (1u << M_WIFI) | (1u << M_BLE);
    if (gm.crashes < 255) gm.crashes++;
    if (gm.crashes >= SAFE_AFTER_CRASHES) gm.safe = 1;
  }
  gm.inProgress = 0;
  gm.boots++;
  save();
  for (int m = 0; m < M_COUNT; m++) { st[m] = ModState::Off; note[m][0] = 0; enterMs[m] = 0; }
}

bool healthMayStart(Mod m) {
  if (m >= M_COUNT) return false;
  if (gm.blocked & (1u << m)) {
    healthSet(m, ModState::Blocked, (gm.lastCrashMods & (1u << m)) ? "beim letzten Start abgestürzt" :
                                    "Unterspannung beim letzten Start");
    return false;
  }
  if (gm.safe) { healthSet(m, ModState::Off, "Sicherheitsmodus"); return false; }
  return true;
}

// Module starten auch in eigenen Tasks (WLAN-Funk, Kurzaufnahmen): die Bitmaske nur gesperrt ändern
static portMUX_TYPE gmMux = portMUX_INITIALIZER_UNLOCKED;
uint16_t healthStarting() { return gm.inProgress; }

void healthEnter(Mod m) {
  if (m >= M_COUNT) return;
  portENTER_CRITICAL(&gmMux); gm.inProgress |= (1u << m); save(); portEXIT_CRITICAL(&gmMux);
  uint32_t t = millis(); enterMs[m] = t ? t : 1;
  hangMs[m] = HANG_MS;
  healthSet(m, ModState::Starting);
}

void healthAllowLongStart(Mod m, uint32_t ms) { if (m < M_COUNT) hangMs[m] = ms; }

void healthLeave(Mod m, ModState s, const char* n) {
  if (m >= M_COUNT) return;
  portENTER_CRITICAL(&gmMux); gm.inProgress &= ~(1u << m); save(); portEXIT_CRITICAL(&gmMux);
  enterMs[m] = 0;
  healthSet(m, s, n);
}

void healthSet(Mod m, ModState s, const char* n) {
  if (m >= M_COUNT) return;
  st[m] = s;
  strncpy(note[m], n ? n : "", sizeof(note[m]) - 1);
  note[m][sizeof(note[m]) - 1] = 0;
}

ModState healthState(Mod m) { return m < M_COUNT ? st[m] : ModState::Off; }
const char* healthNote(Mod m) { return m < M_COUNT ? note[m] : ""; }
bool healthSafeMode() { return gm.safe; }

const char* healthName(Mod m) {
  static const char* const N[M_COUNT] = {"Einstellungsspeicher", "Mikrofone (I2S)", "BMI160", "LEDs",
                                         "Bluetooth", "WLAN", "Akkumessung", "Touchfläche", "BOOT-Taste",
                                         "Chip-Temperatur", "Kurzaufnahmen"};
  return m < M_COUNT ? N[m] : "?";
}
const char* healthKey(Mod m) {
  static const char* const K[M_COUNT] = {"nvs", "audio", "imu", "leds", "ble", "wifi", "batt", "touch", "boot", "temp", "clips"};
  return m < M_COUNT ? K[m] : "?";
}
const char* healthStateName(ModState s) {
  switch (s) {
    case ModState::Ok:       return "ok";
    case ModState::Missing:  return "fehlt";
    case ModState::Failed:   return "Fehler";
    case ModState::Blocked:  return "gesperrt";
    case ModState::Starting: return "startet";
    case ModState::Unverified: return "ungeprüft";
    default:                 return "aus";
  }
}

void healthLoop(uint32_t nowMs) {
  if (!stableDone && nowMs > STABLE_MS) {
    stableDone = true;
    if (gm.crashes) { gm.crashes = 0; save(); }
  }
  for (int m = 0; m < M_COUNT; m++)          // Start hängt (ohne Absturz): melden, nicht sperren
    // vorzeichenbehaftet: der WLAN-Task kann seinen Start einen Augenblick nach nowMs eintragen
    if (enterMs[m] && (int32_t)(nowMs - enterMs[m]) > (int32_t)hangMs[m] && st[m] == ModState::Starting)
      healthSet((Mod)m, ModState::Failed, "Start hängt");
}

// Sauber schlafen gelegt (Knopf, Stille, Akku) nach ≥ 2 min Laufzeit: der Absturzzähler beginnt neu. Sonst summierten
// sich seltene Abstürze über viele kurze Sitzungen (antippen – aufnehmen – schlafen) bis zum Sicherheitsmodus.
// Gesperrte Bauteile bleiben gesperrt: die hob schon bisher nur Strom weg, neue Firmware oder guard_clear auf.
void healthCleanSleep(uint32_t nowMs) {
  if (nowMs >= CLEAN_SLEEP_MS && gm.crashes) { gm.crashes = 0; save(); }
}

void healthClear() {
  memset(&gm, 0, sizeof(gm));
  gm.magic = MAGIC;
  strncpy(gm.fw, healthFirmwareId(), sizeof(gm.fw) - 1);
  save();
}

void healthInfo(HealthInfo* h) {
  h->crashes = gm.crashes; h->blocked = gm.blocked; h->lastCrashMods = gm.lastCrashMods;
  h->lastReset = resetText; h->lastWasCrash = lastWasCrash; h->safe = gm.safe; h->boots = gm.boots;
}

size_t healthModList(uint16_t mask, char* out, size_t len) {
  size_t n = 0;
  if (!len) return 0;
  out[0] = 0;
  for (int m = 0; m < M_COUNT; m++)
    if (mask & (1u << m)) {
      int w = snprintf(out + n, len - n, "%s%s", n ? ", " : "", healthName((Mod)m));
      if (w > 0 && (size_t)w < len - n) n += w;
    }
  return n;
}
