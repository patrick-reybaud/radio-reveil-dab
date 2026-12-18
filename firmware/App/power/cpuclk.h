/* Horloge du cœur : mesure de la charge et choix entre 200 et 400 MHz (cpugov.h). */
#ifndef CPUCLK_H
#define CPUCLK_H

#include <stdint.h>

#include "cpugov.h"

typedef struct {
    uint16_t mhz;           /* vitesse du cœur en ce moment */
    uint8_t load;           /* charge de la dernière fenêtre (%) */
    uint8_t load_max;       /* la plus forte depuis la dernière lecture avec remise à zéro */
    uint8_t boosts;         /* passages à 400 MHz décidés par la charge depuis le démarrage */
    cpugov_mode_t mode;
} cpuclk_info_t;

/* Lance la mesure et le choix de la vitesse, d'abord selon la charge */
void cpuclk_init(void);
void cpuclk_mode(cpugov_mode_t mode);
/* L'écran vient d'être touché : pleine vitesse pour l'interface (pilote du tactile) */
void cpuclk_touch(void);
/* La carte sort d'un mode Stop : la mesure en cours est abandonnée (power.c) */
void cpuclk_slept(void);
void cpuclk_get(cpuclk_info_t *info, bool reset_max);

#endif
