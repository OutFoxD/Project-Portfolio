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
