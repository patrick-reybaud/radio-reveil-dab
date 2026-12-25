#pragma once
/* Essai sur Mac : une seule tâche, le verrou de la flash externe (storage/extflash.c) est toujours libre */
#include "FreeRTOS.h"
typedef int *SemaphoreHandle_t;
#define portMAX_DELAY 0xFFFFFFFFu
#define pdTRUE 1
#define taskSCHEDULER_RUNNING 2
static inline SemaphoreHandle_t xSemaphoreCreateMutex(void) { static int m; return &m; }
static inline int xSemaphoreTake(SemaphoreHandle_t s, TickType_t t) { (void)s; (void)t; return pdTRUE; }
static inline int xSemaphoreGive(SemaphoreHandle_t s) { (void)s; return pdTRUE; }
static inline int xTaskGetSchedulerState(void) { return taskSCHEDULER_RUNNING; }
