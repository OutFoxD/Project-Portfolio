#pragma once
#include <Arduino.h>
#include "config.h"

// ---------------------------------------------------------------------
//  AudioLog: Ringpuffer im PSRAM mit NUM_CH-Kanal-Frames (int16, interleaved, Mic 1..4)
//  Ein Schreiber (Aufnahme-Task), beliebig viele Leser (SD, WLAN, BLE, USB),
//  jeder Leser merkt sich seine eigene Position.
// ---------------------------------------------------------------------
class AudioLog {
 public:
  bool begin(uint32_t capacityFrames);
  void push(const int16_t* frames, uint32_t n);
  // Liest ab pos bis zu maxFrames. Ist der Leser zu weit zurück, springt er nach vorn.
  uint32_t read(uint64_t& pos, int16_t* out, uint32_t maxFrames);
  uint64_t head();
 private:
  int16_t*     buf_ = nullptr;
  uint32_t     cap_ = 0;
  uint64_t     wr_  = 0;
  portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
};
extern AudioLog gLog;

bool audioBegin();          // I2S0 (Master, Mic 1+3) + I2S1 (Slave, Mic 2+4) starten, Aufnahme-Task anlegen
void audioStop();           // Takt aus -> Mics schlafen
float audioLevelDbfs();     // aktueller Pegel (für Anzeige/Debug)

// Klatsch-Kalibrierung
void audioArmCalibration(bool on);        // auf Klatscher warten
// Versatz von I2S1 (Mic 2/4) gegenüber I2S0 (Mic 1/3) in Samples (+ = I2S1 kommt später)
// und Pegelabgleich je Mic in dB
void audioSetCalibration(int offset, const float trimDb[NUM_CH]);
uint64_t audioCalAppliedFrame();          // ab diesem Frame im AudioLog gilt die Kalibrierung
uint32_t audioLastVoiceMs();
