#pragma once
#include <Arduino.h>
#include <FS.h>

// ---------------------------------------------------------------------
//  Kurzaufnahmen im internen Flash – ohne SD-Karte.
//  Speicher: der FAT-Bereich "ffat" der Partitionstabelle (app3M_fat9M_16MB, ~9 MB), sonst ungenutzt.
//   • Start/Stopp (höchstens CLIP_MAX_S) oder rückwirkend die letzten CLIP_BACK_S Sekunden aus dem AudioLog
//   • Format: RIFF/WAVE-Container mit IMA-ADPCM (4 bit, 4:1, Format 0x11) – aber 4 Kanäle, und die lesen ffmpeg und
//     libsndfile (Audacity) bei IMA-ADPCM nicht (nur 1–2). Deshalb Endung ".ima": die Web-Seite entpackt die Datei
//     selbst zum Abspielen und bietet sie als normales 4-Kanal-WAV (16 bit) zum Download an.
//   • Platz: Vor jeder Aufnahme werden die ältesten Clips gelöscht, bis die neue sicher passt UND danach noch
//     CLIP_FLASH_RESERVE_KB frei bleiben – die neueste überschreibt also immer die älteste, der Flash läuft nie voll.
//   • PSRAM: nur 10 kB Puffer, und nur, wenn danach noch CLIP_PSRAM_RESERVE_KB frei sind.
//   • Geschrieben wird blockweise (2 kB), solange die Aufnahme läuft; ein Stromausfall kostet höchstens den letzten
//     Block – beim nächsten Start wird der Dateikopf repariert.
// ---------------------------------------------------------------------
bool clipsBegin();                               // Task starten; Einbinden (beim ersten Mal formatieren) läuft dort
enum class ClipStart : uint8_t { Ok, Busy, NotReady, NoSpace };
ClipStart clipsStart(uint16_t backSeconds);      // 0 = ab jetzt bis Stopp (höchstens CLIP_MAX_S), sonst die letzten n s
void clipsStop();
bool clipsBusy();
void clipsFinish(uint32_t waitMs);               // vor dem Schlafen: laufende Aufnahme sauber abschließen
const char* clipStartText(ClipStart r);

struct ClipsInfo { bool ready, busy; uint32_t recMs; uint16_t count; uint32_t totalKb, freeKb; };
void clipsInfo(ClipsInfo* i);

size_t clipsListJson(char* out, size_t len);     // {"ready":…,"busy":…,"rec_s":…,"free_kb":…,"total_kb":…,"clips":[…]}
// Ein Stück einer Datei als Base64 in JSON (für USB, Zeile für Zeile): {"f":…,"off":…,"n":…,"total":…,"b64":"…"}
size_t clipsReadJson(const char* name, uint32_t off, uint32_t len, char* out, size_t outLen);
bool clipsDelete(const char* name);
bool clipsValidName(const char* name);           // nur "clip_NNNN.ima" – keine Pfade
bool clipsOpen(const char* name, File* f);       // zum Streamen über HTTP (nicht die gerade geschriebene)
