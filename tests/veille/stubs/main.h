#pragma once
#include "stm32h7xx_hal.h"
void system_clock_restore(void);
#include <stdbool.h>
uint32_t system_bus_khz(void);
bool system_bus_allowed(uint32_t khz);
void system_bus_select(uint32_t khz);
void system_bus_settle(void);
