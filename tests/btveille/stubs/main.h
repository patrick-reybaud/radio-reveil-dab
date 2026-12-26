/* Vitesse du cœur, lue par le délai de la liaison : sans objet dans cet essai */
#ifndef MAIN_H
#define MAIN_H
#include <stdint.h>
static inline uint32_t system_cpu_mhz(void) { return 200; }
static inline uint32_t system_core_khz(void) { return 200000; }
#endif
