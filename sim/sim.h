/* Fonctions propres au simulateur. */
#ifndef SIM_H
#define SIM_H

#include <stdbool.h>
#include <stdint.h>

extern bool sim_verbose;
uint8_t sim_backlight(void);
/* Radio simulée sans délais (captures d'écran). */
void radio_sim_fast(bool fast);

#endif
