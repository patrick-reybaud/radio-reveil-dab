/* Annuaire des radios en ligne : usage interne à App/replay et au simulateur.
 *
 * Code portable. Il envoie ses demandes au module par rp_send() et reçoit la liste en texte, une
 * ligne par station (format : esp32/README.md), par le même canal que les listes du replay : un
 * seul des deux catalogues s'en sert à la fois. Verrou, envoi et fermeture du canal : rpcat.h.
 */
#ifndef WRCAT_H
#define WRCAT_H

#include <stdbool.h>
#include <stdint.h>

#include "webradio.h"

/* Fournie par la carte (rpplayer.c) ou le simulateur : ouvre un flux de liste pour l'annuaire et
 * retourne son numéro. Si le catalogue du replay recevait une liste, il l'abandonne (rpcat_yield). */
uint8_t wr_list_open(void);

/* --- Appelées verrou pris --- */
/* Morceau de texte du flux en cours, et sa fin */
void wrcat_data(const uint8_t *p, uint32_t n);
void wrcat_end(void);
/* À appeler au moins chaque seconde : délai dépassé, demande à relancer */
void wrcat_poll(void);
/* La demande en cours est perdue : le canal des listes a été repris par le catalogue du replay, ou
 * le module a redémarré */
void wrcat_lost(void);

#endif
