/* Bouchons pour faire tourner btlink.c sur le poste : deux tâches, un temps simulé */
#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef uint32_t TickType_t;
typedef long BaseType_t;
typedef int TaskHandle_t;
#define pdTRUE 1
#define pdFALSE 0
#define portTICK_PERIOD_MS 1u
#define portMAX_DELAY 0xFFFFFFFFu
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))
#define portYIELD_FROM_ISR(w) ((void)(w))
TickType_t xTaskGetTickCount(void);
