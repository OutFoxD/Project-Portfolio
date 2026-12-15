#pragma once
#include <stdlib.h>
#include <stdint.h>
#include "sim.h"
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define MALLOC_CAP_INTERNAL 4
inline void* heap_caps_malloc(size_t n, uint32_t caps) {
  if ((caps & MALLOC_CAP_SPIRAM) && sim_fail("no_psram")) return nullptr;
  if ((caps & MALLOC_CAP_INTERNAL) && sim_fail("no_ram")) return nullptr;
  return malloc(n);
}
// Größter freier Block: SIM_FAIL=heap_block:<Bytes> (sonst reichlich)
inline size_t heap_caps_get_largest_free_block(uint32_t) { return (size_t)sim_param("heap_block", 90000); }
