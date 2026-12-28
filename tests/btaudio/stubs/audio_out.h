/* Bouchon de la sortie audio pour l'essai de btaudio.c : un tampon qui se vide à 48 kHz (test_btaudio.c) */
#pragma once
#include <stdbool.h>
#include <stdint.h>
uint32_t audio_out_level(void);
uint32_t audio_out_free(void);
uint32_t audio_out_write(const int16_t *frames, uint32_t n);
void audio_out_regulate(uint32_t level, uint32_t target);
