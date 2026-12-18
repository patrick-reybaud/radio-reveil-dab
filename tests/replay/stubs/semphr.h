#pragma once
#include <assert.h>
typedef int *SemaphoreHandle_t;
/* Un verrou repris par celui qui le tient bloquerait la carte : l'essai le signale */
static int test_mutex;
static inline SemaphoreHandle_t xSemaphoreCreateMutex(void) { return &test_mutex; }
static inline void xSemaphoreTake(SemaphoreHandle_t m, uint32_t t) { (void)t; assert(m && *m == 0); *m = 1; }
static inline void xSemaphoreGive(SemaphoreHandle_t m) { assert(*m == 1); *m = 0; }
