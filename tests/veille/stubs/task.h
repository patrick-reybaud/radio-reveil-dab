#pragma once
#include "FreeRTOS.h"
void vTaskDelay(TickType_t n);
static inline void vTaskSuspendAll(void) {}
static inline void xTaskResumeAll(void) {}
