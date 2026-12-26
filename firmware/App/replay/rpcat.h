/* Catalogue du replay : usage interne à App/replay et au simulateur.
 *
 * Code portable. Il envoie ses demandes au modem par rp_send() et reçoit les listes en texte, une
 * ligne par diffusion (format : esp32/README.md). L'appelant fournit les fonctions ci-dessous.
 */
#ifndef RPCAT_H
#define RPCAT_H

#include <stdbool.h>
#include <stdint.h>

#include "replay.h"

/* Fournies par la carte (rpplayer.c) ou le simulateur */
void rp_lock(void);
void rp_unlock(void);
/* Envoie une commande au modem ; false s'il est absent ou la file pleine */
bool rp_send(const char *cmd);
/* Ouvre un nouveau flux de liste et retourne son numéro ; ferme celui en cours */
uint8_t rp_list_open(void);
void rp_list_close(void);

/* --- Appelées verrou pris --- */
/* Morceau de texte du flux en cours, et sa fin */
void rpcat_data(const uint8_t *p, uint32_t n);
void rpcat_end(void);
/* À appeler au moins chaque seconde : délai dépassé, demande à relancer */
void rpcat_poll(void);
/* Le modem a redémarré, ou ne reconnaît plus nos numéros : tout est à redemander */
void rpcat_invalidate(void);
/* La liaison avec le modem a sauté un instant, sans qu'il redémarre : ce qu'il a donné vaut toujours,
 * les listes restent. Seule la demande en cours a pu se perdre en route : elle est refaite. */
void rpcat_resume(void);
/* Le canal des listes va servir à l'annuaire des radios en ligne (wrcat.h) : la liste en cours de
 * réception est abandonnée, sans fermer le canal ; elle sera redemandée quand on y reviendra */
void rpcat_yield(void);

#endif
