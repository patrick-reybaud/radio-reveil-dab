#ifndef MAIN_H
#define MAIN_H

#include <stdbool.h>
#include "stm32h7xx_hal.h"
#include "stm32h747i_discovery.h"

#define FW_VERSION "0.16.0"

void Error_Handler(void);
void system_clock_restore(void);
/* Vitesse du cœur, 200 ou 400 MHz. Les bus et les périphériques gardent 200 et 100 MHz dans les deux
 * cas : rien d'autre que le cœur ne change de fréquence (main.c). */
/* Vitesse du cœur, par son nom : 200 (celle des bus) ou 400 (le double). Les fréquences réelles
 * suivent celle des bus, qui peut être à l'essai : system_core_khz() et system_bus_khz(). */
uint32_t system_cpu_mhz(void);
void system_cpu_mhz_set(uint32_t mhz);
uint32_t system_core_khz(void);
/* Fréquence des bus (main.c) : 200 000 kHz d'origine, ou un réglage d'essai */
uint32_t system_bus_khz(void);
bool system_bus_allowed(uint32_t khz);
/* Note le réglage pour le prochain démarrage ; à l'appelant de redémarrer le poste */
void system_bus_request(uint32_t khz);
/* Réglage d'essai abandonné à ce démarrage parce que le poste ne tenait pas dix minutes, 0 sinon */
uint32_t system_bus_abandoned_khz(void);

#endif
