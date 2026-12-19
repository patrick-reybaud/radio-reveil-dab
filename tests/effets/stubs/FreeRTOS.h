/* Ce que timeshift.c attend de FreeRTOS, pour l'essai de la tâche audio sur le Mac : un seul fil,
 * donc un verrou qui ne fait rien. */
#ifndef FREERTOS_H
#define FREERTOS_H
#include <stdint.h>
typedef int SemaphoreHandle_t;
#define portMAX_DELAY 0xffffffffu
#define xSemaphoreCreateMutex() 1
#define xSemaphoreTake(l, t) ((void)(l))
#define xSemaphoreGive(l) ((void)(l))
#endif
