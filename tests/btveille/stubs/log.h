#pragma once
#include <stdio.h>
#include "FreeRTOS.h"
#define LOG(tag, ...) (printf("   %6u [%s] ", xTaskGetTickCount(), tag), printf(__VA_ARGS__), printf("\n"))
