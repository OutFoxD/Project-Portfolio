#include <Arduino.h>
#include <Preferences.h>
#include <math.h>
#include <algorithm>
#include "calib.h"
#include "audio.h"
#include "shared.h"
#include "leds.h"

static float* buf[NUM_CH];
static float* dif[NUM_CH];
static volatile float bgRmsIn = 0;
static volatile bool busy = false;
static TaskHandle_t calHandle = nullptr;

float* calibBuffer(int c) { return buf[c]; }
bool calibReady() {                       // Speicher da und Task läuft? Sonst keine Klatsch-Kalibrierung
  if (!calHandle) return false;
  for (int c = 0; c < NUM_CH; c++) if (!buf[c] || !dif[c]) return false;
  return true;
}
bool calibBusy() { return busy; }

void calibSignal(float bgRms) {
  bgRmsIn = bgRms;
  busy = true;
  if (calHandle) xTaskNotifyGive(calHandle);
}

// Abgelehnter Klatscher: LED kurz, Grund für Seite und Diagnose (bis zum nächsten Erfolg)
static void calibReject(const char* why) {
  strncpy(G.calWhy, why, sizeof(G.calWhy) - 1);
  G.calRejects = G.calRejects + 1;
  ledsCalRejected();
}

// Kreuzkorrelation a[n]·b[n+k] für k = -maxLag..maxLag, normiert. Gibt die Verzögerung
// (mit Parabel-Feinwert) zurück; peak = Ähnlichkeit 0..1.
static float bestLag(const float* a, const float* b, int start, int len, int maxLag, float* peak) {
  static float r[2 * CAL_MAX_LAG + 1];
  double ea = 0, eb = 0;
  for (int n = start; n < start + len; n++) { ea += (double)a[n] * a[n]; eb += (double)b[n] * b[n]; }
  float norm = (float)sqrt(ea * eb) + 1e-9f;
  int bestI = 0; float best = -2.0f;
  for (int k = -maxLag; k <= maxLag; k++) {
    double s = 0;
    for (int n = start; n < start + len; n++) s += (double)a[n] * b[n + k];
    float v = (float)s / norm;
    r[k + maxLag] = v;
    if (v > best) { best = v; bestI = k + maxLag; }
  }
  *peak = best;
  float frac = 0;
  if (bestI > 0 && bestI < 2 * maxLag) {
    float ym1 = r[bestI - 1], y0 = r[bestI], yp1 = r[bestI + 1];
    float den = ym1 - 2 * y0 + yp1;
    if (fabsf(den) > 1e-9f) frac = 0.5f * (ym1 - yp1) / den;
  }
  return (float)(bestI - maxLag) + frac;
}

static void storeCal(int offset, const float* trim) {
  Preferences p; p.begin("micarray", false);
  p.putBool("cal_ok", true);
  p.putInt("cal_off", offset);
  p.putUChar("cal_n", NUM_CH);
  for (int c = 0; c < NUM_CH; c++) { char k[8]; snprintf(k, sizeof(k), "cal_t%d", c); p.putFloat(k, trim[c]); }
  p.end();
}

bool calibLoadStored() {
  Preferences p; p.begin("micarray", true);
  bool ok = p.getBool("cal_ok", false) && p.getUChar("cal_n", 3) == NUM_CH;   // alte 3-Mic-Werte nicht übernehmen
  int off = p.getInt("cal_off", 0);
  float trim[NUM_CH];
  for (int c = 0; c < NUM_CH; c++) { char k[8]; snprintf(k, sizeof(k), "cal_t%d", c); trim[c] = p.getFloat(k, 0.0f); }
  p.end();
  if (!ok) return false;
  audioSetCalibration(off, trim);
  G.calOffset = off;
  for (int c = 0; c < NUM_CH; c++) G.calTrimDb[c] = trim[c];
  strncpy(G.calSource, "gespeichert", sizeof(G.calSource));
  G.calibrated = true;
  G.calSeq = G.calSeq + 1;
  dlog("# Kalibrierung: gespeicherte Werte (Versatz %d, %.1f/%.1f/%.1f/%.1f dB)\n", off, trim[0], trim[1], trim[2], trim[3]);
  return true;
}

void calibForget() {
  Preferences p; p.begin("micarray", false);
  p.putBool("cal_ok", false);
  p.end();
}

// ---------------------------------------------------------------------
//  Auswertung (4 Mics, je zwei an einem I2S-Block, übers Kreuz verdrahtet)
//
//  Laufzeit zwischen zwei Mics:  tau_ij = -(r_j - r_i) · p · fs/c   (+ d, wenn i und j an
//  verschiedenen I2S-Blöcken hängen). p = waagrechter Anteil der Richtung zur Hand
//  (0 = genau senkrecht darüber), d = Geräte-Versatz zwischen den Blöcken (ganze Samples).
//  Die beiden Paare am selben Block (Mic 1–3, Mic 2–4) sind Diagonalen und kennen kein d:
//  aus ihnen folgt p. Mit p werden die vier Paare über Kreuz bereinigt -> vier Schätzungen
//  für d. Sie müssen übereinstimmen und auf einer ganzen Zahl liegen.
// ---------------------------------------------------------------------
static const int micBus[NUM_CH] = MIC_BUS;

static void micPos(float rx[NUM_CH], float ry[NUM_CH]) {
  const float ang[NUM_CH] = MIC_ANGLES_DEG;
  for (int c = 0; c < NUM_CH; c++) {
    rx[c] = MIC_RADIUS_M * cosf(ang[c] * PI / 180.0f);
    ry[c] = MIC_RADIUS_M * sinf(ang[c] * PI / 180.0f);
  }
}

static void analyze() {
  const int W = CAL_WIN;
  const int maxLag = CAL_MAX_LAG;
  const float k = (float)SAMPLE_RATE / 343.0f;
  float rx[NUM_CH], ry[NUM_CH];
  micPos(rx, ry);
  // Diagonalen: mehr als die Schräglage CAL_MAX_TILT erlaubt, kann physikalisch nicht vorkommen
  const int smallLag = (int)ceilf(k * 2.0f * MIC_RADIUS_M * CAL_MAX_TILT) + 1;

  // Band ~0,5–6 kHz betonen (Differenz + 1-2-1-Glättung): schärferer Gipfel, aber ohne das
  // obere Band, in dem Raumreflexionen die Mics schon auf 10 cm auseinanderlaufen lassen
  for (int c = 0; c < NUM_CH; c++) {
    float prevD = 0, d0 = 0;
    dif[c][0] = 0;
    for (int n = 1; n < W; n++) {
      float d1 = buf[c][n] - buf[c][n - 1];
      if (n >= 2) dif[c][n - 1] = 0.25f * prevD + 0.5f * d0 + 0.25f * d1;
      prevD = d0; d0 = d1;
    }
    dif[c][W - 1] = 0;
  }
  // Einsatz des Klatschers (Mic 1)
  float m = 0;
  for (int n = 0; n < W; n++) m = fmaxf(m, fabsf(buf[0][n]));
  int n0 = 0;
  while (n0 < W && fabsf(buf[0][n0]) < 0.3f * m) n0++;
  // nur Direktschall + Tischreflexion: 1 ms vor bis 3 ms nach dem Einsatz. Danach kommen Wand- und Deckenechos
  // und der Nachhall, die bei jedem Mic anders aussehen – in einem echten Raum hat ein längeres Fenster (früher 6 ms)
  // die meisten Klatscher als „kein sauberer Klatscher“ abgelehnt.
  int start = std::max(maxLag + 2, n0 - 16 * SAMPLE_RATE / 16000);
  int len = std::min(64 * SAMPLE_RATE / 16000, W - start - maxLag - 2);
  if (len < 32 * SAMPLE_RATE / 16000) { calibReject("Fenster zu kurz"); return; }

  // Paare am selben Block (Diagonalen) und über Kreuz
  int sa[2], sb[2], ns = 0, ca[4], cb[4], nc = 0;
  for (int i = 0; i < NUM_CH; i++) for (int j = i + 1; j < NUM_CH; j++) {
    if (micBus[i] == micBus[j]) { if (ns < 2) { sa[ns] = i; sb[ns] = j; ns++; } }
    else if (nc < 4) { ca[nc] = micBus[i] == 0 ? i : j; cb[nc] = micBus[i] == 0 ? j : i; nc++; }
  }
  const char* why = nullptr;
  float ts[2], ps[2], tc[4], pc[4];
  for (int q = 0; q < ns; q++) ts[q] = bestLag(dif[sa[q]], dif[sb[q]], start, len, smallLag, &ps[q]);
  for (int q = 0; q < nc; q++) tc[q] = bestLag(dif[ca[q]], dif[cb[q]], start, len, maxLag, &pc[q]);
  for (int q = 0; q < ns; q++) if (ps[q] < 0.5f) why = "kein sauberer Klatscher";
  for (int q = 0; q < nc; q++) if (pc[q] < 0.4f) why = "kein sauberer Klatscher";

  // p aus den beiden Diagonalen:  ts[q] = -k (r_b - r_a) · p
  float px = 0, py = 0, tilt = 0, dmean = 0, spread = 0;
  int offset = 0;
  if (!why) {
    float a11 = -k * (rx[sb[0]] - rx[sa[0]]), a12 = -k * (ry[sb[0]] - ry[sa[0]]);
    float a21 = -k * (rx[sb[1]] - rx[sa[1]]), a22 = -k * (ry[sb[1]] - ry[sa[1]]);
    float det = a11 * a22 - a12 * a21;
    if (fabsf(det) < 1e-6f) why = "Mic-Geometrie ungeeignet";
    else {
      px = ( a22 * ts[0] - a12 * ts[1]) / det;
      py = (-a21 * ts[0] + a11 * ts[1]) / det;
      tilt = sqrtf(px * px + py * py);
      if (tilt > CAL_MAX_TILT) why = "nicht mittig über dem Gerät";
    }
  }
  // vier Schätzungen für den Block-Versatz
  if (!why) {
    float d[4];
    for (int q = 0; q < nc; q++) {
      int a = ca[q], b = cb[q];
      d[q] = tc[q] + k * ((rx[b] - rx[a]) * px + (ry[b] - ry[a]) * py);
      dmean += d[q] / nc;
    }
    for (int q = 0; q < nc; q++) spread = fmaxf(spread, fabsf(d[q] - dmean));
    offset = (int)lroundf(dmean);
    if (spread > CAL_FIT_TOL) why = "Laufzeiten passen nicht zusammen (Echo? nochmal klatschen)";
    else if (fabsf(dmean - offset) > CAL_INT_TOL) why = "Versatz nicht eindeutig – bitte nochmal klatschen";
  }
  if (!why) {
    // Weicht der Versatz von der gespeicherten Kalibrierung ab, muss ein zweiter Klatscher ihn bestätigen
    static int candidate = 9999;
    Preferences p; p.begin("micarray", true);
    bool have = p.getBool("cal_ok", false) && p.getUChar("cal_n", 3) == NUM_CH;
    int stored = p.getInt("cal_off", 0);
    p.end();
    if (have && offset != stored && candidate != offset) {
      candidate = offset;
      why = "Versatz anders als gespeichert – bitte zur Bestätigung nochmal klatschen";
    } else {
      candidate = 9999;
    }
  }

  // Pegel je Mic über den Direktschall (0,5 ms vor bis 2 ms nach dem Einsatz, I2S1-Kanäle um den Versatz verschoben) –
  // der Nachhall danach ist an jedem Mic anders laut und verfälschte den Abgleich um bis zu 3 dB,
  // bereinigt um den Abstand zur Hand (bei schrägem Klatscher bis ~0,7 dB)
  float trim[NUM_CH] = {};
  if (!why) {
    const float h = 0.40f;                                   // angenommene Höhe der Hände
    float c2 = fmaxf(0.2f, 1.0f - tilt * tilt);
    float sx = px * h / sqrtf(c2), sy = py * h / sqrtf(c2);
    float sens[NUM_CH], mean = 0;
    int a = std::max(0, n0 - 8), b = std::min(W - abs(offset) - 1, n0 + SAMPLE_RATE / 500);
    for (int c = 0; c < NUM_CH; c++) {
      double e = 0;
      for (int n = a; n < b; n++) {
        int idx = micBus[c] == 1 ? n + offset : n;
        if (idx >= 0 && idx < W) e += (double)buf[c][idx] * buf[c][idx];
      }
      float dist = sqrtf((sx - rx[c]) * (sx - rx[c]) + (sy - ry[c]) * (sy - ry[c]) + h * h);
      sens[c] = 10.0f * log10f((float)e + 1e-9f) + 20.0f * log10f(dist);
      mean += sens[c] / NUM_CH;
    }
    for (int c = 0; c < NUM_CH; c++) {
      trim[c] = mean - sens[c];
      if (fabsf(trim[c]) > CAL_MAX_TRIM_DB) why = "Pegel der Mics zu unterschiedlich";
    }
  }

  if (why) {
    dlog("# Kalibrierung abgelehnt: %s (Diag %.2f/%.2f [%.2f/%.2f], Kreuz %.2f/%.2f/%.2f/%.2f [%.2f/%.2f/%.2f/%.2f], Neigung %.2f)\n",
         why, ts[0], ts[1], ps[0], ps[1], tc[0], tc[1], tc[2], tc[3], pc[0], pc[1], pc[2], pc[3], tilt);
    calibReject(why);
    return;
  }

  audioSetCalibration(offset, trim);
  storeCal(offset, trim);
  G.calOffset = offset;
  for (int c = 0; c < NUM_CH; c++) G.calTrimDb[c] = trim[c];
  G.calTilt = tilt;
  G.noiseDbfs = 20.0f * log10f(bgRmsIn / 32768.0f + 1e-9f);
  strncpy(G.calSource, "klatscher", sizeof(G.calSource));
  G.calibrated = true;
  G.calWhy[0] = 0;
  G.calSeq = G.calSeq + 1;
  audioArmCalibration(false);
  dlog("# Kalibriert: I2S-Versatz %d Samples (±%.2f), Pegel %.1f/%.1f/%.1f/%.1f dB, Raum %.0f dBFS, Neigung %.2f\n",
       offset, spread, trim[0], trim[1], trim[2], trim[3], G.noiseDbfs, tilt);
}

static void calTask(void*) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    analyze();
    busy = false;
  }
}

bool calibBegin() {
  if (calHandle) return true;
  for (int c = 0; c < NUM_CH; c++) {
    buf[c] = (float*)ps_malloc(CAL_WIN * sizeof(float));
    dif[c] = (float*)ps_malloc(CAL_WIN * sizeof(float));
    if (!buf[c] || !dif[c]) { dlog("# Kalibrierung: kein Speicher (PSRAM?) – ohne Klatsch-Kalibrierung\n"); return false; }
  }
  xTaskCreatePinnedToCore(calTask, "calib", STACK_CALIB, nullptr, 2, &calHandle, 0);
  return calHandle != nullptr;
}
