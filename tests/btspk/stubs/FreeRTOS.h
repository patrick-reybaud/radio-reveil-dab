/* Bouchon pour l'essai sur le poste de btspk.c */
#pragma once
#include <stdint.h>
typedef uint32_t TickType_t;
extern TickType_t test_ticks;
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))
static inline TickType_t xTaskGetTickCount(void) { return test_ticks; }
#define portTICK_PERIOD_MS 1
