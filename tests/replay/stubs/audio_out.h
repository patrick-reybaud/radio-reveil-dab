#pragma once
#include <stdint.h>
uint32_t audio_out_write(const int16_t *frames, uint32_t n);
uint32_t audio_out_level(void);
uint32_t audio_out_free(void);
void audio_out_flush(void);
