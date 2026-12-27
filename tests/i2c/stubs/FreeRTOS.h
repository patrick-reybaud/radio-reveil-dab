#pragma once
#include <cstdint>
typedef int StaticSemaphore_t;
typedef int *SemaphoreHandle_t;
#define portMAX_DELAY 0xFFFFFFFFu
#define taskSCHEDULER_RUNNING 2
static inline int xTaskGetSchedulerState(void) { return taskSCHEDULER_RUNNING; }
#define taskENTER_CRITICAL() ((void)0)
#define taskEXIT_CRITICAL() ((void)0)
static inline SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t *b) { return b; }
void xSemaphoreTake(SemaphoreHandle_t s, uint32_t wait);
void xSemaphoreGive(SemaphoreHandle_t s);
uint32_t xTaskGetTickCount(void);
#define portTICK_PERIOD_MS 1u
