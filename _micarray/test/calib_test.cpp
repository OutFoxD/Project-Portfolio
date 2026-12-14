#include "../MicArray/shared.h"
#include <vector>
SharedState G;
static int gotOffset = 9999; static float gotTrim[NUM_CH]; static bool rejected = false;
void audioSetCalibration(int off, const float t[NUM_CH]) { gotOffset = off; for (int c = 0; c < NUM_CH; c++) gotTrim[c] = t[c]; }
void audioArmCalibration(bool) {}
void ledsCalRejected() { rejected = true; }
static bool verbose = false;
void dlog(const char* fmt, ...) { if (!verbose) return; va_list ap; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap); }
#include "../MicArray/calib.cpp"
int main(int argc, char** argv) {
  verbose = argc > 1;
  calibBegin();
  FILE* f = fopen("claps.bin", "rb");
  int d; float r, H, pad, tt[4];
  int n = 0, ok = 0, wrong = 0, rej = 0; double terr = 0; float tmax = 0;
  std::vector<float> win(NUM_CH * CAL_WIN);
  while (fread(&d, 4, 1, f) == 1) {
    fread(&r, 4, 1, f); fread(&H, 4, 1, f); fread(&pad, 4, 1, f); fread(tt, 4, 4, f);
    fread(win.data(), 4, NUM_CH * CAL_WIN, f);
    for (int c = 0; c < NUM_CH; c++) memcpy(buf[c], &win[c * CAL_WIN], CAL_WIN * 4);
    gotOffset = 9999; rejected = false; G.calibrated = false;
    analyze();
    n++;
    if (rejected || gotOffset == 9999) rej++;
    else if (gotOffset == d) { ok++; for (int c = 0; c < NUM_CH; c++) { float e = fabsf(gotTrim[c] - tt[c]); terr += e * e; tmax = fmaxf(tmax, e); } }
    else { wrong++; if (verbose) printf("FALSCH: d=%d bekam %d r=%.3f\n", d, gotOffset, r); }
  }
  printf("%d Versuche: richtig %.1f%%, abgelehnt %.1f%%, FALSCH %.1f%%  | Pegel-Fehler rms %.2f dB, max %.2f dB\n",
         n, 100.0 * ok / n, 100.0 * rej / n, 100.0 * wrong / n, ok ? sqrt(terr / (ok * NUM_CH)) : 0.0, tmax);
  // Grenzen für den Test auf GitHub: falsch kalibrieren ist schlimmer als ablehnen
  if (n == 0 || wrong * 100 > n || ok * 100 < 90 * n || (ok && sqrt(terr / (ok * NUM_CH)) > 0.5)) { printf("KALIBRIERUNG ZU SCHLECHT\n"); return 1; }
  return 0;
}
