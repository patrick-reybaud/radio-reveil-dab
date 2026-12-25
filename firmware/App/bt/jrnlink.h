/* Le journal du poste, par la liaison avec le module.
 *
 * Dans un sens, le module envoie ses traces au fil de l'eau (paquets BL_FLAG_LOG, btlink_flux.h) : elles
 * sont découpées en lignes et rangées dans le journal (storage/journal.h) à côté de celles de la
 * radio. Dans l'autre, la page de configuration du module lit le journal par morceaux, et l'état du
 * poste. Messages du module et réponses :
 *
 *   JRN ?                 → « JRN = <premier> <dernier> <rempli> <capacité> » : numéros du plus ancien
 *                           et du plus récent bloc (0 0 : journal vide), octets de texte dans le plus
 *                           récent, octets de texte par bloc ; « JRN = - » s'il n'y a pas de journal
 *   JRN GET <n> <bloc> <position>
 *                         → « JRN GO <n> <octets> <longueur> <premier> <dernier> », puis ces octets (16 Ko
 *                           au plus) par le flux de numéro <n> ; <longueur> : celle du texte du bloc ;
 *                           ou « JRN ERR <n> absent <premier> <dernier> »
 *   ETAT ?                → « ETAT = <clé> <valeur> » pour chaque élément de l'état, puis « ETAT FIN <nombre> »
 *
 * Tout s'appelle depuis la tâche de liaison.
 */
#ifndef JRNLINK_H
#define JRNLINK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define JRN_PIECE 16384u            /* octets par demande de la page */

/* Message du module : false s'il n'est pas pour nous */
bool jrnlink_message(const char *msg);
/* La liaison vient d'être établie, ou perdue */
void jrnlink_link(bool up);
/* Réponses en attente, envoyées au rythme de la file de la liaison */
void jrnlink_poll(void);

/* Paquet du module qui porte ses traces : sa zone PCM */
void jrnlink_rx(const uint8_t *zone);

/* Un morceau du journal est-il en route ? Les échanges s'enchaînent alors sans pause. */
bool jrnlink_active(void);
/* Remplit la zone PCM du paquet numéro `seq` ; false : rien à y mettre cette fois */
bool jrnlink_fill(uint8_t *zone, uint8_t seq);
/* Sort du paquet numéro `seq` : arrivé chez le module ou non ; jrnlink_lost : échange manqué */
void jrnlink_fate(uint8_t seq, bool arrived);
void jrnlink_lost(void);

/* Élément numéro `i` de l'état du poste (app/etat.c) : false après le dernier. Clé sans espace. */
bool etat_item(int i, char *key, size_t key_size, char *value, size_t value_size);

#endif
