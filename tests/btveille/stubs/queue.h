#pragma once
#include "FreeRTOS.h"
typedef struct queue *QueueHandle_t;
QueueHandle_t xQueueCreate(int n, int size);
BaseType_t xQueueSend(QueueHandle_t q, const void *item, TickType_t wait);
BaseType_t xQueueReceive(QueueHandle_t q, void *item, TickType_t wait);
int uxQueueMessagesWaiting(QueueHandle_t q);
void xQueueReset(QueueHandle_t q);
