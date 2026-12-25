/* Journal, côté module : la logique, sans rien d'ESP-IDF (essayée sur Mac par tests/journal).
 *
 * Trois choses :
 *   - les traces du module, gardées dans un anneau en mémoire vive et envoyées à la radio, qui les
 *     range dans le journal du poste (flux BL_FLAG_LOG, btlink_flux.h) ;
 *   - la réception d'un morceau du journal de la radio, demandé par la page ;
 *   - la lecture des réponses de la radio (« JRN … », « ETAT … », décrites dans jrnlink.h).
 * Le reste (prise des traces d'ESP-IDF, verrous, attente des réponses) est dans traces.c.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "btlink_flux.h"

/* ---------------------------------------------------------------- traces du module */

/* L'anneau : des lignes « I (12345) wifi: texte\n ». Chaque octet a une position dans le flux, qui
 * ne revient jamais en arrière : l'octet de position p est en data[p % JRNCAT_RING]. L'appelant le
 * loge dans une mémoire qui survit à un redémarrage du programme : les lignes d'avant un arrêt sur
 * erreur, pas encore remises à la radio, le seront après. */
#define JRNCAT_RING 12288u
#define JRNCAT_LINE 200u            /* une ligne plus longue est coupée */
typedef struct {
    uint32_t magic;
    uint32_t start, end;            /* plus ancien octet gardé, prochain octet */
    uint32_t acked;                 /* tout ce qui précède est remis à la radio */
    uint32_t check;
    char data[JRNCAT_RING];
} jrncat_ring_t;

typedef struct {
    jrncat_ring_t *ring;
    bl_flux_tx_t tx;
    uint32_t last_fill;             /* horloge du dernier morceau envoyé */
    uint32_t recovered;             /* octets retrouvés d'avant le redémarrage, encore à remettre */
} jrncat_t;

/* `session` : un nombre tiré au hasard à chaque démarrage */
void jrncat_init(jrncat_t *t, jrncat_ring_t *ring, uint16_t session);
/* Ajoute une ligne (le retour à la ligne final est ajouté s'il manque ; couleurs d'écran retirées) */
void jrncat_put(jrncat_t *t, const char *line, size_t n);
/* Liaison : remplit la zone PCM du paquet numéro `seq` ; false s'il n'y a rien à envoyer.
 * `clock` : horloge du module, en millisecondes. */
bool jrncat_fill(jrncat_t *t, uint8_t *zone, uint8_t seq, uint32_t clock);
void jrncat_fate(jrncat_t *t, uint8_t seq, bool arrived);
void jrncat_lost(jrncat_t *t);
/* Copie pour la page : jusqu'à `n` octets à partir de la position `*pos` (ramenée au début de ce qui
 * est gardé, sur un début de ligne). Retourne le nombre copié, 0 à la fin. */
size_t jrncat_read(const jrncat_t *t, uint32_t *pos, char *buf, size_t n);
/* Position d'où lire pour avoir les `max` derniers octets au plus */
uint32_t jrncat_tail(const jrncat_t *t, size_t max);

/* ---------------------------------------------------------------- réponses de la radio */

typedef struct {
    bool ok;                        /* la radio a un journal */
    uint32_t first, last, fill, cap;
} jrncat_state_t;
/* « JRN = … » : false si ce n'est pas ce message */
bool jrncat_state_msg(const char *msg, jrncat_state_t *s);

/* Morceau du journal demandé à la radio */
typedef struct {
    uint16_t id;
    uint8_t *buf;
    uint32_t cap, got;
    bool go, err;                   /* « JRN GO » ou « JRN ERR » reçu */
    bool broken;                    /* des octets manquent au milieu : morceau à redemander */
    uint32_t n, len, first, last;   /* octets annoncés, longueur du bloc, blocs présents */
    bl_flux_rx_t rx;
} jrncat_piece_t;
void jrncat_piece_begin(jrncat_piece_t *p, uint16_t id, uint8_t *buf, uint32_t cap);
/* Zone PCM d'un paquet BL_FLAG_LOG venu de la radio */
void jrncat_piece_rx(jrncat_piece_t *p, const uint8_t *zone);
/* « JRN GO … » ou « JRN ERR … » : false si ce message n'est pas pour cette demande */
bool jrncat_piece_msg(jrncat_piece_t *p, const char *msg);
bool jrncat_piece_done(const jrncat_piece_t *p);

/* État du poste : les « ETAT = clé valeur » deviennent un objet JSON, {"clé":"valeur",…} */
typedef struct {
    char json[1600];
    size_t len;
    int n;
    bool done;
} jrncat_etat_t;
void jrncat_etat_begin(jrncat_etat_t *e);
/* false si ce message n'est pas de l'état */
bool jrncat_etat_msg(jrncat_etat_t *e, const char *msg);

/* Écrit `src` entre guillemets pour du JSON ; retourne la longueur écrite (0 si elle ne tient pas) */
size_t jrncat_json_str(char *dst, size_t size, const char *src);
