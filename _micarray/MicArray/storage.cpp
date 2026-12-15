#include "storage.h"
#include "shared.h"
#include "pins.h"
#include "audio.h"
#include <SD.h>
#include <SPI.h>
#include <Preferences.h>
#include <time.h>
#include "settings.h"

static SPIClass sdSpi(FSPI);
static volatile bool wantOpen = false, wantClose = false, isOpen = false;
static File wav;
static uint64_t readPos = 0;
static uint64_t fileStartFrame = 0;
static uint32_t dataBytes = 0;
static volatile uint32_t freeMb = 0, totalMb = 0;
static void measureSpace() {
  totalMb = (uint32_t)(SD.totalBytes() / (1024ULL * 1024ULL));
  freeMb  = (uint32_t)((SD.totalBytes() - SD.usedBytes()) / (1024ULL * 1024ULL));
}

static void writeHeader(File& f, uint32_t dataLen) {
  const uint32_t byteRate = SAMPLE_RATE * NUM_CH * 2;
  const uint16_t blockAlign = NUM_CH * 2;
  uint8_t h[44];
  auto u32 = [&](int o, uint32_t v) { h[o] = v; h[o + 1] = v >> 8; h[o + 2] = v >> 16; h[o + 3] = v >> 24; };
  auto u16 = [&](int o, uint16_t v) { h[o] = v; h[o + 1] = v >> 8; };
  memcpy(h, "RIFF", 4); u32(4, 36 + dataLen); memcpy(h + 8, "WAVEfmt ", 8);
  u32(16, 16); u16(20, 1); u16(22, NUM_CH); u32(24, SAMPLE_RATE); u32(28, byteRate);
  u16(32, blockAlign); u16(34, 16); memcpy(h + 36, "data", 4); u32(40, dataLen);
  f.seek(0);
  f.write(h, sizeof(h));
}

static void makeName(char* out, size_t len) {
  struct tm t;
  if (getLocalTime(&t, 10) && t.tm_year + 1900 >= 2025) {
    strftime(out, len, "/rec/%Y-%m-%d_%H-%M-%S.wav", &t);
  } else {
    Preferences p; p.begin("micarray", false);
    uint32_t n = p.getUInt("filenr", 0) + 1; p.putUInt("filenr", n); p.end();
    snprintf(out, len, "/rec/aufnahme_%05lu.wav", (unsigned long)n);
  }
}

static void storageTask(void*) {
  const uint32_t chunk = SAMPLE_RATE / 10;                    // 100 ms
  int16_t* buf = (int16_t*)bigAlloc(chunk * NUM_CH * sizeof(int16_t));
  if (!buf) { dlog("# SD: kein Speicher – ohne SD-Aufnahme\n"); G.sdOk = false; vTaskDelete(nullptr); }
  uint32_t lastHeaderMs = 0;
  for (;;) {
    if (wantOpen && !isOpen) {
      wantOpen = false;
      makeName(G.fileName, sizeof(G.fileName));
      wav = SD.open(G.fileName, FILE_WRITE);
      if (wav) {
        writeHeader(wav, 0);
        dataBytes = 0;
        readPos = gLog.head();
        fileStartFrame = readPos;
        isOpen = true;
        lastHeaderMs = millis();
        dlog("# SD: schreibe %s\n", G.fileName);
      } else {
        dlog("# SD: Datei konnte nicht angelegt werden\n");
      }
    }
    if (isOpen) {
      uint32_t n;
      while ((n = gLog.read(readPos, buf, chunk, AR_SD)) > 0) {
        size_t bytes = (size_t)n * NUM_CH * sizeof(int16_t);
        wav.write((uint8_t*)buf, bytes);
        dataBytes += bytes;
        if (n < chunk) break;
      }
      // alle 5 s Kopf aktualisieren -> Datei bleibt auch bei Stromausfall lesbar
      if (millis() - lastHeaderMs > 5000) {
        uint32_t end = wav.position();
        writeHeader(wav, dataBytes);
        wav.seek(end);
        wav.flush();
        lastHeaderMs = millis();
      }
      if (wantClose) {
        wantClose = false;
        writeHeader(wav, dataBytes);
        wav.close();
        isOpen = false;
        // Begleitdatei mit der Kalibrierung: /rec/<name>.json
        if (G.calibrated) {
          char jpath[56]; strncpy(jpath, G.fileName, sizeof(jpath));
          char* dot = strrchr(jpath, '.'); if (dot) strcpy(dot, ".json");
          File j = SD.open(jpath, FILE_WRITE);
          if (j) {
            char js[360]; calibrationJson(js, sizeof(js));
            uint64_t from = audioCalAppliedFrame();
            j.printf("{\"calibration\":%s,\"file_start_frame\":%llu,\"applied_from_sample_in_file\":%lld}\n",
                     js, (unsigned long long)fileStartFrame,
                     (long long)(from > fileStartFrame ? (long long)(from - fileStartFrame) : 0LL));
            j.close();
          }
        }
        dlog("# SD: %s fertig (%lu s)\n", G.fileName, (unsigned long)(dataBytes / (SAMPLE_RATE * NUM_CH * 2)));
        measureSpace();
      }
    } else {
      wantClose = false;
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}

bool storageBegin() {
#if !SD_ENABLE
  G.sdOk = false;                                // kein Modul verbaut: Pins bleiben frei
  return false;
#endif
  sdSpi.begin(PIN_SD_SCK, PIN_SD_MISO, PIN_SD_MOSI, PIN_SD_CS);
  bool ok = SD.begin(PIN_SD_CS, sdSpi, 20000000);
  if (ok && SD.cardType() != CARD_NONE) {
    if (!SD.exists("/rec")) SD.mkdir("/rec");
    G.sdOk = true;
    measureSpace();
    dlog("# SD: %lu MB frei\n", (unsigned long)freeMb);
  } else {
    G.sdOk = false;
    dlog("# SD: keine Karte – Aufnahme nur per WLAN/BLE/USB\n");
  }
  xTaskCreatePinnedToCore(storageTask, "storage", STACK_STORAGE, nullptr, 5, nullptr, 1);
  return G.sdOk;
}

void storageStart() { if (G.sdOk && S.sdEnable) wantOpen = true; }
uint32_t storageFreeMb()  { return freeMb; }
uint32_t storageTotalMb() { return totalMb; }
const char* storageOpenFile() { return isOpen ? G.fileName : ""; }
void storageStop()  { if (isOpen) wantClose = true; }
bool storageBusy()  { return isOpen || wantOpen; }
