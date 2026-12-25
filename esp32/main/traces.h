/* Traces du module et journal du poste, côté ESP-IDF. La logique est dans jrncat.c.
 *
 * Tout ce que le module écrit par ESP_LOGx (les siennes, celles du Wi-Fi, du serveur web…) est
 * gardé dans un anneau de 12 Ko et envoyé à la radio, qui le range dans le journal du poste avec ses
 * propres traces : c'est ce journal que la page de configuration donne à lire. L'anneau survit à un
 * redémarrage du programme ; après un arrêt sur erreur, sa cause et la pile d'appels sont notées au
 * démarrage suivant.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "esp_log.h"
#include "jrncat.h"

/* Tout au début d'app_main, avant la première trace */
void traces_init(void);
/* Cause du dernier démarrage, en clair */
const char *traces_reset_text(void);

/* Trace de mise au point qui revient à intervalle fixe (compteurs de la liaison, débit du son) : sur
 * le port série seulement. Dans le journal, elle chasserait en quelques jours tout le reste. */
#define TRACE_SERIE(tag, fmt, ...) \
    printf("I (%lu) %s: " fmt "\n", (unsigned long)esp_log_timestamp(), tag, ##__VA_ARGS__)

/* --- liaison (tâche de liaison) ---------------------------------------------------------------- */

/* Traces à envoyer : remplit la zone PCM du paquet numéro `seq` ; false s'il n'y a rien */
bool traces_fill(uint8_t *zone, uint8_t seq);
void traces_fate(uint8_t seq, bool arrived);
void traces_lost(void);
/* Paquet BL_FLAG_LOG de la radio : un morceau de son journal */
void traces_rx(const uint8_t *zone);

/* Réponse de la radio (« JRN … », « ETAT … ») ; false si ce n'en est pas une */
bool traces_command(const char *cmd);

/* --- pour la page (tâche du serveur web : une demande à la fois) ------------------------------- */

typedef enum { TRACES_OK, TRACES_ABSENT, TRACES_SILENT } traces_result_t;

/* État du journal de la radio. TRACES_SILENT : elle ne répond pas (non reliée, ou d'avant la 0.15.0) ;
 * TRACES_ABSENT : elle n'a pas de journal. */
traces_result_t traces_journal_state(jrncat_state_t *s);
/* Capacité d'un bloc, d'après le dernier état reçu (0 : inconnue) */
uint32_t traces_block_cap(void);
/* Morceau du bloc `seq` à partir de `off`, dans `buf` (`cap` octets). `out` : octets reçus (got),
 * longueur du bloc (len), blocs présents (first, last). */
traces_result_t traces_piece(uint32_t seq, uint32_t off, uint8_t *buf, uint32_t cap, jrncat_piece_t *out);
/* État du poste, en objet JSON ; false si la radio ne répond pas */
bool traces_etat(char *json, size_t size);
/* Traces du module encore en mémoire : voir jrncat_read et jrncat_tail */
uint32_t traces_module_tail(size_t max);
size_t traces_module_read(uint32_t *pos, char *buf, size_t n);
