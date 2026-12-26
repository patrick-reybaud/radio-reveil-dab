/* Bouchons pour compiler audio_out.c sur Mac (tests/duo/test_sortie.c) */
#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef uint32_t TickType_t;
extern TickType_t test_ticks;
#define taskENTER_CRITICAL() ((void)0)
#define taskEXIT_CRITICAL() ((void)0)
static inline TickType_t xTaskGetTickCount(void) { return test_ticks; }
static inline void vTaskSuspendAll(void) {}
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))
static inline void vTaskDelay(TickType_t t) { test_ticks += t; }
#define __DMB() ((void)0)
static inline int xTaskResumeAll(void) { return 0; }
