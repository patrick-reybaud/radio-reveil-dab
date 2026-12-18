#pragma once
#include <stdbool.h>
#include <stdint.h>
extern void (*test_tap)(const int16_t *, uint32_t);
static inline void audio_out_tap(void (*fn)(const int16_t *, uint32_t)) { test_tap = fn; }
