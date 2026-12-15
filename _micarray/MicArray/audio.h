#pragma once
#include <Arduino.h>
#include "config.h"
#include "shared.h"

// ---------------------------------------------------------------------
//  AudioLog: Ringpuffer im PSRAM mit NUM_CH-Kanal-Frames (int16, interleaved, Mic 1..4)
//  Ein Schreiber (Aufnahme-Task), beliebig viele Leser (SD, WLAN, BLE, USB),
//  jeder Leser merkt sich seine eigene Position.
// ---------------------------------------------------------------------
class AudioLog {
 public:
  bool begin(uint32_t capacityFrames);
  bool ready() const { return buf_ != nullptr; }
  void push(const int16_t* frames, uint32_t n);
  // Liest ab pos bis zu maxFrames. Ist der Leser zu weit zurück, springt er nach vorn; who: die übersprungenen
  // Frames zählen in G.audioSkip[who] (und einmal ins Protokoll).
  uint32_t read(uint64_t& pos, int16_t* out, uint32_t maxFrames, AudioReader who = AR_NONE);
  uint64_t head();
 private:
  int16_t*     buf_ = nullptr;
  uint32_t     cap_ = 0;
  uint64_t     wr_  = 0;
  portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
};
extern AudioLog gLog;

// I2S0 (Master, Mic 1+3) + I2S1 (Slave, Mic 2+4) starten, Aufnahme-Task anlegen. false: why sagt warum.
bool audioBegin(const char** why = nullptr);
void audioStop();           // Takt aus -> Mics schlafen
float audioLevelDbfs();     // aktueller Pegel (für Anzeige/Debug)

// Diagnose: Rohwerte je Mic über ~250 ms (vor Laufzeitausgleich und Pegelabgleich) und Zustand der I2S-Busse
struct AudioDiag {
  uint32_t seq;               // zählt hoch, solange gemessen wird (0 = noch nie)
  uint32_t ms;                // millis() der letzten Messung
  float    rmsDb[NUM_CH];     // Effektivwert nach dem Hochpass, dBFS (16-bit-Skala)
  float    peakDb[NUM_CH];    // Spitze nach dem Hochpass, dBFS
  float    dc[NUM_CH];        // Gleichanteil der Rohwerte (16-bit-Skala)
  float    zeroFrac[NUM_CH];  // Anteil der Rohwerte, die exakt 0 sind
  bool     stuck[NUM_CH];     // alle Rohwerte gleich (Mic liefert nichts oder hängt)
  uint32_t clips[NUM_CH];     // Samples, die in der Aufnahme am Anschlag wären
  float    corr[6];           // Korrelation der Paare 1-2, 1-3, 1-4, 2-3, 2-4, 3-4
  uint32_t winFails[2];       // Zeitüberschreitungen je Bus im Messfenster
  uint32_t reads[2], fails[2];   // je Bus seit dem Start: Blöcke gelesen / Zeitüberschreitungen
  uint32_t overruns[2];       // je Bus seit dem Start: DMA-Blöcke verloren, weil der Audio-Task zu spät las
  bool     running;
  // Lokalisierung: Richtung der Schallquelle in diesem Fenster (auf den abgeglichenen Daten, wie sie aufgenommen werden)
  bool     doaValid;          // nur wenn deutlich über dem Grundrauschen und die 6 Paare zusammenpassen
  float    doaDeg;            // 0..360, gleiche Winkel wie MIC_ANGLES_DEG (Draufsicht)
  float    doaConf;           // 0..1
  float    doaLagSmp[6];      // gemessener Versatz je Paar 1-2, 1-3, 1-4, 2-3, 2-4, 3-4 (Samples, + = zweites Mic später)
};
bool audioDiag(AudioDiag* d);     // false, solange noch keine Messung vorliegt

// Klatsch-Kalibrierung
void audioArmCalibration(bool on);        // auf Klatscher warten
bool audioCalibrationArmed();             // wartet gerade auf einen Klatscher
// Versatz von I2S1 (Mic 2/4) gegenüber I2S0 (Mic 1/3) in Samples (+ = I2S1 kommt später)
// und Pegelabgleich je Mic in dB
void audioSetCalibration(int offset, const float trimDb[NUM_CH]);
uint64_t audioCalAppliedFrame();          // ab diesem Frame im AudioLog gilt die Kalibrierung
uint32_t audioLastVoiceMs();
