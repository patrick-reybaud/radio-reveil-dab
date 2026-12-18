/* Bouchons pour essayer rpplayer.c et rpcat.c sur le poste */
#pragma once
#include <stdint.h>
typedef uint32_t TickType_t;
extern TickType_t test_ticks;
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))
#define portMAX_DELAY 0xFFFFFFFFu
static inline TickType_t xTaskGetTickCount(void) { return test_ticks; }
