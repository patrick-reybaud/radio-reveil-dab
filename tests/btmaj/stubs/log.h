#pragma once
#include <stdio.h>
#include "FreeRTOS.h"
extern int verbose;
#define LOG(tag, ...) do { if (verbose) { printf("   %7u [%s] ", xTaskGetTickCount(), tag); printf(__VA_ARGS__); printf("\n"); } } while (0)
