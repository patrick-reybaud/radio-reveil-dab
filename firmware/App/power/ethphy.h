/* Circuit Ethernet de la Discovery (LAN8742A) : le poste ne s'en sert pas, il est mis en sommeil. */
#ifndef ETHPHY_H
#define ETHPHY_H

#include <stdbool.h>

/* Met le circuit en sommeil (« general power-down »). À appeler une fois, au démarrage. Retourne
 * vrai s'il l'a confirmé. Sans effet si le circuit ne répond pas (carte aux ponts de soudure
 * d'origine). */
bool ethphy_sleep(void);
/* Résultat, pour l'écran : « éteint », « sans réponse » */
const char *ethphy_state(void);

#endif
