/* FreeRTOS réduit à ce que bt.c en demande : une file de commandes et une tâche, que le banc fait
 * tourner dans son unique fil. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef int BaseType_t;
typedef unsigned UBaseType_t;
typedef uint32_t TickType_t;
#define pdTRUE 1
#define pdFALSE 0
typedef struct banc_task *TaskHandle_t;
typedef struct banc_queue *QueueHandle_t;
