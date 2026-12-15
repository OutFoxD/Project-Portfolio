#include "audio.h"
#include "pins.h"
#include "shared.h"
#include "calib.h"
#include "driver/i2s_std.h"
#include "esp_heap_caps.h"
#include <math.h>
#include <algorithm>

AudioLog gLog;

// ======================= AudioLog =======================
bool AudioLog::begin(uint32_t capacityFrames) {
  cap_ = capacityFrames;
  buf_ = (int16_t*)heap_caps_malloc((size_t)cap_ * NUM_CH * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  wr_ = 0;
  return buf_ != nullptr;
}

void AudioLog::push(const int16_t* frames, uint32_t n) {
  uint64_t w;
  portENTER_CRITICAL(&mux_); w = wr_; portEXIT_CRITICAL(&mux_);
  uint32_t idx = (uint32_t)(w % cap_);
  uint32_t first = std::min<uint32_t>(n, cap_ - idx);
  memcpy(buf_ + (size_t)idx * NUM_CH, frames, (size_t)first * NUM_CH * sizeof(int16_t));
  if (n > first) memcpy(buf_, frames + (size_t)first * NUM_CH, (size_t)(n - first) * NUM_CH * sizeof(int16_t));
  portENTER_CRITICAL(&mux_); wr_ = w + n; portEXIT_CRITICAL(&mux_);
}

uint64_t AudioLog::head() {
  uint64_t w;
  portENTER_CRITICAL(&mux_); w = wr_; portEXIT_CRITICAL(&mux_);
  return w;
}

static const char* const AR_NAME[AR_COUNT] = {"SD-Karte", "Server", "USB", "Bluetooth", "Gerät (Flash)"};

uint32_t AudioLog::read(uint64_t& pos, int16_t* out, uint32_t maxFrames, AudioReader who) {
  if (!buf_ || !cap_) return 0;
  uint64_t w = head();
  if (pos > w) pos = w;
  // Sicherheitsabstand: Leser darf nicht in den Bereich, der gerade überschrieben wird
  uint64_t safe = (uint64_t)cap_ - 2 * BLOCK_FRAMES;
  if (w - pos > safe) {                            // zu langsam -> nach vorn springen
    uint64_t np = w - safe / 2, lost = np - pos;
    pos = np;
    if (who < AR_COUNT) {
      uint64_t sum = (uint64_t)G.audioSkip[who] + lost;
      G.audioSkip[who] = sum > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32_t)sum;
      dlog("# Audio: %s kam nicht hinterher – %.1f s übersprungen (Lücke in der Aufnahme)\n", AR_NAME[who], lost / (float)SAMPLE_RATE);
    }
  }
  uint32_t n = (uint32_t)std::min<uint64_t>(w - pos, (uint64_t)maxFrames);
  if (n == 0) return 0;
  uint32_t idx = (uint32_t)(pos % cap_);
  uint32_t first = std::min<uint32_t>(n, cap_ - idx);
  memcpy(out, buf_ + (size_t)idx * NUM_CH, (size_t)first * NUM_CH * sizeof(int16_t));
  if (n > first) memcpy(out + (size_t)first * NUM_CH, buf_, (size_t)(n - first) * NUM_CH * sizeof(int16_t));
  pos += n;
  return n;
}

// ======================= I2S =======================
static i2s_chan_handle_t rx0 = nullptr;   // Master: Mic 1 (L) + Mic 3 (R)
static i2s_chan_handle_t rx1 = nullptr;   // Slave:  Mic 2 (L) + Mic 4 (R)
static const int micBus[NUM_CH]  = MIC_BUS;
static const int micSlot[NUM_CH] = MIC_SLOT;
static TaskHandle_t captureHandle = nullptr;
static volatile bool running = false;
// Lesen und Löschen der I2S-Kanäle nie gleichzeitig: audioStop() wartet, bis der Audio-Task mit dem Lesen fertig ist.
// (Früher reichten 30 ms Warten – hängt der Task aber länger, z. B. weil der Flash gerade gelöscht wird und der Cache
// steht, hätte er danach aus einem schon gelöschten Kanal gelesen.)
static SemaphoreHandle_t chanMx = nullptr;
static volatile float levelDb = -120.0f;

// ---------- Diagnose ----------
static AudioDiag diagSnap = {};
static portMUX_TYPE diagMux = portMUX_INITIALIZER_UNLOCKED;
static volatile uint32_t busReads[2] = {0, 0}, busFails[2] = {0, 0}, busOverruns[2] = {0, 0};
bool audioDiag(AudioDiag* d) {
  portENTER_CRITICAL(&diagMux); *d = diagSnap; portEXIT_CRITICAL(&diagMux);
  for (int b = 0; b < 2; b++) { d->reads[b] = busReads[b]; d->fails[b] = busFails[b]; d->overruns[b] = busOverruns[b]; }
  d->running = running;
  return d->seq > 0;
}
static volatile uint32_t lastVoiceMs = 0;

// DMA-Puffer voll, ältester Block verworfen (im Interrupt): nur zählen. Erst, wenn der Audio-Task gleichmäßig liest –
// beim Start laufen die Puffer absichtlich voll (die Mics brauchen 120 ms, bevor der Task anfängt), das zählt nicht.
static volatile bool ovfArmed = false;
static bool IRAM_ATTR onOverrun(i2s_chan_handle_t, i2s_event_data_t*, void* bus) {
  if (ovfArmed) busOverruns[(intptr_t)bus]++;
  return false;
}

static bool initChannel(i2s_port_t port, i2s_role_t role, int bclk, int ws, int din, bool stereo, i2s_chan_handle_t* h) {
  i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(port, role);
  cc.dma_desc_num = I2S_DMA_BLOCKS;             // die DMA-Puffer liegen im internen Speicher: so wenige wie möglich
  cc.dma_frame_num = BLOCK_FRAMES;
  if (i2s_new_channel(&cc, nullptr, h) != ESP_OK) return false;

  i2s_std_config_t sc = {
    .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE),
    .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT,
                                                    stereo ? I2S_SLOT_MODE_STEREO : I2S_SLOT_MODE_MONO),
    .gpio_cfg = {
      .mclk = I2S_GPIO_UNUSED,
      .bclk = (gpio_num_t)bclk,
      .ws   = (gpio_num_t)ws,
      .dout = I2S_GPIO_UNUSED,
      .din  = (gpio_num_t)din,
      .invert_flags = { .mclk_inv = false, .bclk_inv = false, .ws_inv = false },
    },
  };
  if (!stereo) sc.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;
  if (i2s_channel_init_std_mode(*h, &sc) != ESP_OK) return false;
  i2s_event_callbacks_t cb = {};
  cb.on_recv_q_ovf = onOverrun;
  i2s_channel_register_event_callback(*h, &cb, (void*)(intptr_t)(port == I2S_NUM_0 ? 0 : 1));   // nur Diagnose
  return true;
}

static inline int16_t sat16(float v) {
  if (v > 32767.f) return 32767;
  if (v < -32768.f) return -32768;
  return (int16_t)v;
}

// Biquad-Hochpass (RBJ, Butterworth Q = 0,707) – einer pro Kanal
struct Biquad {
  float b0, b1, b2, a1, a2, z1 = 0, z2 = 0;
  void highpass(float fc, float fs) {
    float w = 2.0f * PI * fc / fs, c = cosf(w), s = sinf(w), alpha = s / (2.0f * 0.7071f);
    float a0 = 1.0f + alpha;
    b0 = (1.0f + c) / 2.0f / a0; b1 = -(1.0f + c) / a0; b2 = b0;
    a1 = -2.0f * c / a0; a2 = (1.0f - alpha) / a0;
  }
  inline float run(float x) {               // Transposed Direct Form II
    float y = b0 * x + z1;
    z1 = b1 * x - a1 * y + z2;
    z2 = b2 * x - a2 * y;
    return y;
  }
};

// ---------- Kalibrierung: Zustand ----------
static const int DL = 64;                          // max. Ausgleich ±63 Samples
static const int RAWN = 2048;                      // Rohdaten-Ring für das Klatsch-Fenster
static float* rawRing[NUM_CH];
static volatile bool calArmed = false;
static volatile bool calPending = false;
static int   pendDelay[NUM_CH];
static float pendGainDb[NUM_CH];
static volatile uint64_t calAppliedFrame = 0;

void audioArmCalibration(bool on) { calArmed = on; }
bool audioCalibrationArmed() { return calArmed; }
uint64_t audioCalAppliedFrame() { return calAppliedFrame; }

void audioSetCalibration(int offset, const float trimDb[NUM_CH]) {
  if (offset > DL - 1) offset = DL - 1;
  if (offset < -(DL - 1)) offset = -(DL - 1);
  // I2S1 kommt später -> Mics an I2S0 verzögern; kommt früher -> Mics an I2S1 verzögern
  for (int c = 0; c < NUM_CH; c++)
    pendDelay[c] = micBus[c] == 0 ? (offset > 0 ? offset : 0) : (offset < 0 ? -offset : 0);
  for (int c = 0; c < NUM_CH; c++) pendGainDb[c] = trimDb[c];
  calPending = true;
}

// Puffer werden beim Start angelegt (nicht im Task): fehlt Speicher, meldet audioBegin() das sofort.
// Die Arbeitspuffer (3 x 2,5 kB) liegen im PSRAM: i2s_channel_read kopiert nur aus dem DMA-Puffer hinein, und
// 20 ms Audio sind für den Cache eine Kleinigkeit. Der interne Speicher bleibt für WLAN und Bluetooth.
static int32_t* b0 = nullptr;
static int32_t* b1 = nullptr;
static int16_t* outBuf = nullptr;
static bool rawOk = false;
static void* workAlloc(size_t n) {
  void* p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return p ? p : heap_caps_malloc(n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}
static bool allocBuffers() {
  const size_t N = BLOCK_FRAMES;
  if (!b0) b0 = (int32_t*)workAlloc(N * 2 * sizeof(int32_t));
  if (!b1) b1 = (int32_t*)workAlloc(N * 2 * sizeof(int32_t));
  if (!outBuf) outBuf = (int16_t*)workAlloc(N * NUM_CH * sizeof(int16_t));
  if (!b0 || !b1 || !outBuf) return false;
  // Klatsch-Ringpuffer (32 kB) ins PSRAM: der interne Speicher bleibt für WLAN und Bluetooth
  rawOk = true;
  for (int c = 0; c < NUM_CH; c++) {
    if (!rawRing[c]) rawRing[c] = (float*)heap_caps_malloc(RAWN * sizeof(float), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!rawRing[c]) rawRing[c] = (float*)heap_caps_malloc(RAWN * sizeof(float), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!rawRing[c]) rawOk = false;
  }
  if (!rawOk) dlog("# Audio: kein Speicher für die Klatsch-Erkennung – Aufnahme läuft ohne Kalibrierung\n");
  return true;
}

// ---- Lokalisierung ----
// Je Fenster (~250 ms): für jedes Paar die Verschiebung mit der größten Korrelation (mit Parabel zwischen den Samples),
// dann die Richtung, deren Laufzeitunterschiede am besten zu allen 6 Paaren passen (ebene Welle, Draufsicht).
static constexpr int DOA_L = 6, DOA_H = 2 * DOA_L + 1;        // Diagonale 10 cm = 4,7 Samples bei 16 kHz
static float doaHist[NUM_CH][DOA_H], doaPrev[NUM_CH], doaXc[6][DOA_H];
static double doaE[NUM_CH];
static int doaPos = 0;
static const uint8_t DPA[6] = {0, 0, 0, 1, 1, 2}, DPB[6] = {1, 2, 3, 2, 3, 3};
static void doaFinish(AudioDiag& d, float noiseFloorDb) {
  d.doaValid = false; d.doaDeg = 0; d.doaConf = 0;
  float lvl = -120;
  for (int c = 0; c < NUM_CH; c++) if (d.rmsDb[c] > lvl) lvl = d.rmsDb[c];
  float lag[6], w[6], wsum = 0;
  for (int k = 0; k < 6; k++) {
    int bi = 0;
    for (int i = 1; i < DOA_H; i++) if (doaXc[k][i] > doaXc[k][bi]) bi = i;
    float frac = 0;
    if (bi > 0 && bi < DOA_H - 1) {
      float y0 = doaXc[k][bi - 1], y1 = doaXc[k][bi], y2 = doaXc[k][bi + 1], den = y0 - 2 * y1 + y2;
      if (den < 0) frac = 0.5f * (y0 - y2) / den;
    }
    lag[k] = bi - DOA_L + frac;
    double en = sqrt(doaE[DPA[k]] * doaE[DPB[k]]);
    w[k] = en > 0 ? (float)(doaXc[k][bi] / en) : 0;
    if (w[k] < 0) w[k] = 0;
    wsum += w[k];
    d.doaLagSmp[k] = lag[k];
  }
  memset(doaXc, 0, sizeof(doaXc)); memset(doaE, 0, sizeof(doaE));
  if (lvl < noiseFloorDb + DOA_MIN_SNR_DB || wsum <= 0) return;
  static const float ANG[NUM_CH] = MIC_ANGLES_DEG;
  float px[NUM_CH], py[NUM_CH];
  for (int c = 0; c < NUM_CH; c++) { px[c] = MIC_RADIUS_M * cosf(ANG[c] * (float)M_PI / 180); py[c] = MIC_RADIUS_M * sinf(ANG[c] * (float)M_PI / 180); }
  const float k2s = SAMPLE_RATE / 343.0f;
  float best = 1e30f; int bestDeg = 0;
  for (int deg = 0; deg < 360; deg++) {
    float ux = cosf(deg * (float)M_PI / 180), uy = sinf(deg * (float)M_PI / 180), err = 0;
    for (int k = 0; k < 6; k++) {                       // Mic näher an der Quelle hört früher: Versatz = -(pB - pA)·u / c
      float model = -((px[DPB[k]] - px[DPA[k]]) * ux + (py[DPB[k]] - py[DPA[k]]) * uy) * k2s;
      float e = lag[k] - model; err += w[k] * e * e;
    }
    if (err < best) { best = err; bestDeg = deg; }
  }
  float rmsErr = sqrtf(best / wsum);                    // mittlere Abweichung in Samples
  float conf = (wsum / 6) * expf(-rmsErr * rmsErr / 0.5f);
  d.doaDeg = (float)bestDeg; d.doaConf = conf;
  d.doaValid = conf >= DOA_MIN_CONF;
}

static void captureTask(void*) {
  const size_t N = BLOCK_FRAMES;
  int16_t* out = outBuf;
  static float dline[NUM_CH][DL] = {};
  int dpos = 0;
  int delay[NUM_CH] = {};

  Biquad hp[NUM_CH];
  for (auto& f : hp) f.highpass(HPF_HZ, (float)SAMPLE_RATE);
  const float manualDb[NUM_CH] = MIC_TRIM_DB;
  float gain[NUM_CH];
  auto setGains = [&](const float* autoDb) {
    for (int c = 0; c < NUM_CH; c++) gain[c] = powf(10.0f, (manualDb[c] + autoDb[c]) / 20.0f);
  };
  const float zero[NUM_CH] = {};
  setGains(zero);
  const float scale = 1.0f / (float)(1UL << GAIN_SHIFT);
  float noiseFloor = -60.0f;

  // Klatsch-Erkennung
  uint32_t sampleCount = 0;            // Samples seit Start (Index in rawRing)
  float bgRms = 30.0f, prevPk = 1e9f;
  int postBlocks = -1; uint32_t clapStart = 0;
  const float clapMin = 32768.0f * powf(10.0f, CAL_CLAP_MIN_DBFS / 20.0f);

  // Diagnose-Fenster (~250 ms): Summen je Block in float, je Fenster in double
  static const uint8_t PA[6] = {0, 0, 0, 1, 1, 2}, PB[6] = {1, 2, 3, 2, 3, 3};
  double wSq[NUM_CH], wRaw[NUM_CH], wXY[6];
  float wPk[NUM_CH]; uint32_t wZero[NUM_CH], wClip[NUM_CH], wN = 0, wFail[2] = {0, 0}, diagSeq = 0;
  int32_t wMin[NUM_CH], wMax[NUM_CH];
  auto wReset = [&]() {
    for (int c = 0; c < NUM_CH; c++) { wSq[c] = wRaw[c] = 0; wPk[c] = 0; wZero[c] = wClip[c] = 0; wMin[c] = INT32_MAX; wMax[c] = INT32_MIN; }
    for (int k = 0; k < 6; k++) wXY[k] = 0;
    wN = 0; wFail[0] = wFail[1] = 0;
  };
  wReset();
  bool bus1Ok = true;
  const size_t bytes = N * 2 * sizeof(int32_t);
  uint32_t settle = 0;                 // gelesene Blöcke seit dem Start: danach zählen verlorene Blöcke

  for (;;) {
    if (!running) { settle = 0; vTaskDelay(pdMS_TO_TICKS(20)); continue; }
    xSemaphoreTake(chanMx, portMAX_DELAY);
    if (!running || !rx0 || !rx1) { xSemaphoreGive(chanMx); continue; }   // inzwischen gestoppt
    size_t r0 = 0, r1 = 0;
    if (i2s_channel_read(rx0, b0, bytes, &r0, 200) != ESP_OK || r0 < bytes) { xSemaphoreGive(chanMx); busFails[0]++; wFail[0]++; continue; }
    busReads[0]++;
    // I2S1 läuft als Slave am Takt von I2S0 (Drahtbrücken GPIO4↔15, GPIO5↔16). Kommt kein Takt an, geht es
    // mit Nullen für Mic 2/4 weiter: Mic 1/3 werden trotzdem aufgenommen, und die Diagnose zeigt den Fehler.
    if (i2s_channel_read(rx1, b1, bytes, &r1, bus1Ok ? 200 : 2) != ESP_OK || r1 < bytes) {
      if (r1 < bytes) memset((uint8_t*)b1 + r1, 0, bytes - r1);
      busFails[1]++; wFail[1]++; bus1Ok = false;
    } else { busReads[1]++; bus1Ok = true; }
    xSemaphoreGive(chanMx);                       // ab hier nur noch die eigenen Puffer
    if (!ovfArmed && ++settle >= 2 * I2S_DMA_BLOCKS) ovfArmed = true;   // Rückstand vom Start ist abgearbeitet

    if (calPending) {                  // neue Kalibrierung ab diesem Block
      for (int c = 0; c < NUM_CH; c++) delay[c] = pendDelay[c];
      setGains(pendGainDb);
      calAppliedFrame = gLog.head();
      calPending = false;
    }

    double sumSq = 0, rawSq = 0;
    float pk = 0;
    float bSq[NUM_CH] = {}, bRaw[NUM_CH] = {}, bXY[6] = {};
    uint32_t blockStart = sampleCount;
    for (size_t i = 0; i < N; i++) {
      int32_t rv[NUM_CH]; float in[NUM_CH], hv[NUM_CH];
      for (int c = 0; c < NUM_CH; c++) { rv[c] = micBus[c] == 0 ? b0[2 * i + micSlot[c]] : b1[2 * i + micSlot[c]]; in[c] = (float)rv[c]; }
      int rp = sampleCount % RAWN;
      for (int c = 0; c < NUM_CH; c++) {
        float h = hp[c].run(in[c] * scale);       // gefiltert, ohne Abgleich, nicht begrenzt
        if (rawOk) rawRing[c][rp] = h;
        float ah = fabsf(h); if (ah > pk) pk = ah;
        rawSq += (double)h * h;
        dline[c][dpos] = h;                        // Laufzeitausgleich
        float y = dline[c][(dpos - delay[c] + DL) % DL] * gain[c];
        out[i * NUM_CH + c] = sat16(y);
        sumSq += (double)y * y;
        // Diagnose
        hv[c] = h; bSq[c] += h * h; bRaw[c] += in[c] * scale;
        if (ah > wPk[c]) wPk[c] = ah;
        if (rv[c] == 0) wZero[c]++;
        if (rv[c] < wMin[c]) wMin[c] = rv[c];
        if (rv[c] > wMax[c]) wMax[c] = rv[c];
        if (fabsf(y) >= 32767.0f) wClip[c]++;
      }
      for (int k = 0; k < 6; k++) bXY[k] += hv[PA[k]] * hv[PB[k]];
      dpos = (dpos + 1) % DL;
      sampleCount++;
    }
    gLog.push(out, N);

    // ---- Lokalisierung: Kreuzkorrelation der 6 Paare über ±DOA_L Samples, auf den abgeglichenen Daten ----
    for (size_t i = 0; i < N; i++) {
      for (int c = 0; c < NUM_CH; c++) {
        float x = out[i * NUM_CH + c];
        doaHist[c][doaPos] = x - 0.95f * doaPrev[c];        // Vorverzerrung: hebt Höhen an, die Spitze wird schärfer
        doaPrev[c] = x;
      }
      int ctr = (doaPos + DOA_H - DOA_L) % DOA_H;            // Mitte: DOA_L Samples zurück
      for (int k = 0; k < 6; k++) {
        float av = doaHist[PA[k]][ctr];
        for (int l = -DOA_L; l <= DOA_L; l++) doaXc[k][l + DOA_L] += av * doaHist[PB[k]][(ctr + l + DOA_H) % DOA_H];
      }
      for (int c = 0; c < NUM_CH; c++) doaE[c] += doaHist[c][ctr] * doaHist[c][ctr];
      doaPos = (doaPos + 1) % DOA_H;
    }

    // ---- Diagnose: Fenster abschließen und veröffentlichen ----
    for (int c = 0; c < NUM_CH; c++) { wSq[c] += bSq[c]; wRaw[c] += bRaw[c]; }
    for (int k = 0; k < 6; k++) wXY[k] += bXY[k];
    wN += N;
    if (wN >= SAMPLE_RATE / 4) {
      AudioDiag d = {};
      d.seq = ++diagSeq; d.ms = millis();
      for (int c = 0; c < NUM_CH; c++) {
        d.rmsDb[c]  = 20.0f * log10f(sqrtf((float)(wSq[c] / wN)) / 32768.0f + 1e-9f);
        d.peakDb[c] = 20.0f * log10f(wPk[c] / 32768.0f + 1e-9f);
        d.dc[c] = (float)(wRaw[c] / wN);
        d.zeroFrac[c] = (float)wZero[c] / wN;
        d.stuck[c] = wMin[c] == wMax[c];
        d.clips[c] = wClip[c];
      }
      for (int k = 0; k < 6; k++) {
        double den = sqrt(wSq[PA[k]] * wSq[PB[k]]);
        d.corr[k] = den > 0 ? (float)(wXY[k] / den) : 0.0f;
      }
      d.winFails[0] = wFail[0]; d.winFails[1] = wFail[1];
      doaFinish(d, noiseFloor);
      portENTER_CRITICAL(&diagMux); diagSnap = d; portEXIT_CRITICAL(&diagMux);
      wReset();
    }

    // ---- Klatscher suchen (nur während auf Kalibrierung gewartet wird) ----
    if (calArmed && rawOk && calibReady() && !calibBusy()) {
      float blkRms = sqrtf((float)(rawSq / (N * NUM_CH)));
      if (postBlocks < 0) {
        bool sudden    = pk > prevPk * 8.0f;          // > 18 dB Sprung zum vorigen Block
        bool loud      = pk > clapMin && pk > bgRms * 30.0f;
        // Kein Test auf „kurz und spitz“ (Spitze/RMS) mehr: ein echter Klatscher übersteuert die Ausgabe und füllt mit
        // seinem Nachhall den ganzen 20-ms-Block – so wurde er gar nicht erst erkannt. Ob es ein brauchbarer
        // Klatscher war, entscheidet die Auswertung (Korrelation, Lage, Versatz).
        if (sudden && loud) { postBlocks = 3; clapStart = blockStart; }
        else if (pk < bgRms * 6.0f) bgRms = 0.97f * bgRms + 0.03f * blkRms;   // Grundrauschen
      } else if (--postBlocks == 0) {
        // Fenster: 10 ms vor bis ~70 ms nach Beginn des Klatsch-Blocks
        uint32_t s0 = clapStart - SAMPLE_RATE / 100;
        for (int c = 0; c < NUM_CH; c++) {
          float* dst = calibBuffer(c);
          for (int n = 0; n < CAL_WIN; n++) dst[n] = rawRing[c][(s0 + n) % RAWN];
        }
        calibSignal(bgRms);
        postBlocks = -1;
      }
    }
    prevPk = pk > 1.0f ? pk : 1.0f;

    // Sprach-/Geräuscherkennung für die Abschaltautomatik
    float rms = sqrtf((float)(sumSq / (N * NUM_CH))) + 1e-3f;
    float db = 20.0f * log10f(rms / 32768.0f);
    levelDb = db;
    if (db < noiseFloor) noiseFloor = db;              // schnell nach unten
    else noiseFloor += 0.02f;                          // langsam nach oben (~1 dB/s)
    if (db > noiseFloor + VAD_MARGIN_DB && db > VAD_MIN_DBFS) {
      lastVoiceMs = millis();
      noteActivity();
    }
  }
}

bool audioBegin(const char** why) {
  static const char* dummy;
  if (!why) why = &dummy;
  *why = "";
  if (!chanMx && !(chanMx = xSemaphoreCreateMutex())) { *why = "kein Speicher"; return false; }
  if (!gLog.ready() && !gLog.begin((uint32_t)SAMPLE_RATE * AUDIO_LOG_SECONDS)) {
    *why = "kein PSRAM für den Audiopuffer (IDE: OPI PSRAM)"; return false;
  }
  // Slave zuerst anlegen und starten, dann den Master: beide sehen so denselben ersten WS-Takt
  if (!initChannel(I2S_NUM_1, I2S_ROLE_SLAVE, PIN_I2S1_SCK_IN, PIN_I2S1_WS_IN, PIN_I2S1_SD, true, &rx1)) {
    *why = "I2S1 lässt sich nicht anlegen"; return false;
  }
  if (!initChannel(I2S_NUM_0, I2S_ROLE_MASTER, PIN_I2S0_SCK, PIN_I2S0_WS, PIN_I2S0_SD, true, &rx0)) {
    i2s_del_channel(rx1); rx1 = nullptr;
    *why = "I2S0 lässt sich nicht anlegen"; return false;
  }
  i2s_channel_enable(rx1);
  i2s_channel_enable(rx0);
  delay(120);                                   // INMP441 brauchen ~85 ms nach Taktstart
  if (!allocBuffers()) { *why = "kein Speicher für die Audio-Puffer"; audioStop(); return false; }
  running = true;
  if (!captureHandle && xTaskCreatePinnedToCore(captureTask, "capture", STACK_CAPTURE, nullptr, 20, &captureHandle, 1) != pdPASS) {
    captureHandle = nullptr; running = false; *why = "Audio-Task startet nicht"; audioStop(); return false;
  }
  return true;
}

void audioStop() {
  running = false;
  ovfArmed = false;
  // laufendes Lesen abwarten: höchstens 2 × 200 ms Zeitlimit von i2s_channel_read, plus Luft
  bool locked = chanMx && xSemaphoreTake(chanMx, pdMS_TO_TICKS(1000)) == pdTRUE;
  if (rx0) { i2s_channel_disable(rx0); i2s_del_channel(rx0); rx0 = nullptr; }
  if (rx1) { i2s_channel_disable(rx1); i2s_del_channel(rx1); rx1 = nullptr; }
  if (locked) xSemaphoreGive(chanMx);
}

float audioLevelDbfs() { return levelDb; }
uint32_t audioLastVoiceMs() { return lastVoiceMs; }
