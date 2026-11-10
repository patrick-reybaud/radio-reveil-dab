#ifndef MAIN_H
#define MAIN_H

#include "stm32h7xx_hal.h"
#include "stm32h747i_discovery.h"

#define FW_VERSION "0.1.0"

void Error_Handler(void);
void system_clock_restore(void);

#endif
