#ifndef MAIN_H
#define MAIN_H

#include "stm32h7xx_hal.h"
#include "stm32h747i_discovery.h"

#define FW_VERSION "0.14.0"

void Error_Handler(void);
void system_clock_restore(void);
/* Vitesse du cœur, 200 ou 400 MHz. Les bus et les périphériques gardent 200 et 100 MHz dans les deux
 * cas : rien d'autre que le cœur ne change de fréquence (main.c). */
uint32_t system_cpu_mhz(void);
void system_cpu_mhz_set(uint32_t mhz);

#endif
