#pragma once
#include <stdint.h>
// IMA-ADPCM (4 bit pro Sample) – drückt Audio auf 1/4, damit 3 Kanäle über BLE passen.
struct AdpcmState { int16_t pred = 0; int8_t index = 0; };

static const int16_t kStep[89] = {
  7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
  107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
  876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
  5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623,
  27086, 29794, 32767 };
static const int8_t kIndexAdj[16] = { -1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8 };

static inline uint8_t adpcmEncodeSample(AdpcmState& s, int16_t x) {
  int step = kStep[s.index];
  int diff = x - s.pred;
  uint8_t code = 0;
  if (diff < 0) { code = 8; diff = -diff; }
  int delta = step >> 3;
  if (diff >= step) { code |= 4; diff -= step; delta += step; }
  step >>= 1;
  if (diff >= step) { code |= 2; diff -= step; delta += step; }
  step >>= 1;
  if (diff >= step) { code |= 1; delta += step; }
  int p = s.pred + ((code & 8) ? -delta : delta);
  if (p > 32767) p = 32767; else if (p < -32768) p = -32768;
  s.pred = (int16_t)p;
  int idx = s.index + kIndexAdj[code];
  s.index = (int8_t)(idx < 0 ? 0 : (idx > 88 ? 88 : idx));
  return code;
}

// Kodiert einen Kanal aus interleavten Frames. Ausgabe: s16 pred, u8 index, u8 0, dann n/2 Bytes.
static inline int adpcmEncodeChannel(AdpcmState& s, const int16_t* frames, int n, int ch, int nch, uint8_t* out) {
  out[0] = (uint8_t)(s.pred & 0xFF); out[1] = (uint8_t)((uint16_t)s.pred >> 8);
  out[2] = (uint8_t)s.index; out[3] = 0;
  uint8_t* p = out + 4;
  for (int i = 0; i < n; i += 2) {
    uint8_t lo = adpcmEncodeSample(s, frames[i * nch + ch]);
    uint8_t hi = (i + 1 < n) ? adpcmEncodeSample(s, frames[(i + 1) * nch + ch]) : 0;
    *p++ = (uint8_t)(lo | (hi << 4));
  }
  return 4 + (n + 1) / 2;
}
