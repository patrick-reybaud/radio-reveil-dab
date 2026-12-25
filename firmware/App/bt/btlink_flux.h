/* Liaison radio-réveil ↔ modem : flux d'octets du journal (BL_FLAG_LOG de btlink_proto.h).
 *
 * Fichier commun aux deux micrologiciels. Deux flux, un par sens, indépendants :
 *
 *   modem → radio : les traces du modem, au fil de l'eau ; la radio les range dans son journal ;
 *   radio → modem : un morceau du journal de la radio, demandé par la page web du modem.
 *
 * Un paquet dont la zone PCM est libre (`frames` = 0, ni fichier ni données du replay) porte un
 * bl_log_t suivi de `len` octets. Rien ne se perd ni ne se double, sans rien ajouter à l'en-tête des
 * paquets : l'émetteur sait, par le champ `ack` du pair, si chacun de ses paquets est arrivé. Un
 * échange plus tard seulement : il a donc toujours un paquet d'avance, et quand l'un d'eux s'avère
 * perdu il reprend à `base`, le dernier octet sûrement remis. Le receveur ne prend que ce qui
 * commence là où il en est : ce qui lui revient en double est ignoré, ce qui arrive trop tôt aussi
 * (l'émetteur le renverra).
 *
 * `base` sert aussi à dire ce qui ne viendra plus : si l'émetteur a dû jeter des octets jamais remis
 * (son tampon a débordé), sa base passe devant la position du receveur, qui compte le trou et suit.
 * `session` change à chaque nouveau flux (redémarrage du modem, nouvelle demande de la page).
 */
#ifndef BTLINK_FLUX_H
#define BTLINK_FLUX_H

#include <string.h>

#include "btlink_proto.h"

typedef struct __attribute__((packed)) {
    uint16_t session;
    uint16_t len;       /* octets qui suivent */
    uint32_t offset;    /* position du premier dans le flux */
    uint32_t base;      /* tout ce qui précède est remis, ou ne viendra plus */
    uint32_t clock;     /* horloge de l'émetteur, en millisecondes, à l'instant du paquet */
} bl_log_t;

_Static_assert(sizeof(bl_log_t) == 16, "en-tête de flux de 16 octets");

#define BL_LOG_MAX (BL_PCM_BYTES - (int)sizeof(bl_log_t)) /* 944 */

/* ---------------------------------------------------------------- émetteur */

typedef struct {
    uint16_t session;
    uint32_t base;      /* remis */
    uint32_t next;      /* prochain octet à émettre */
    struct {
        bool used;
        uint8_t seq;    /* numéro du paquet qui l'emporte */
        uint32_t end;   /* position atteinte par ce paquet */
    } fly[2];           /* paquets partis dont le sort n'est pas connu : deux au plus */
} bl_flux_tx_t;

static inline void bl_flux_tx_start(bl_flux_tx_t *t, uint16_t session, uint32_t at)
{
    memset(t, 0, sizeof *t);
    t->session = session;
    t->base = t->next = at;
}

/* Un paquet est perdu, ou son sort ne sera jamais connu : on reprendra au dernier octet remis */
static inline void bl_flux_tx_lost(bl_flux_tx_t *t)
{
    t->next = t->base;
    t->fly[0].used = t->fly[1].used = false;
}

/* Des octets jamais remis ont été jetés : le flux reprend à `at` */
static inline void bl_flux_tx_skip(bl_flux_tx_t *t, uint32_t at)
{
    if ((int32_t)(at - t->base) > 0) {
        t->base = at;
        bl_flux_tx_lost(t);
    }
}

/* Écrit l'en-tête du morceau [next, next + len) que le paquet numéro `seq` va emporter */
static inline void bl_flux_tx_send(bl_flux_tx_t *t, uint8_t *zone, uint8_t seq, uint16_t len, uint32_t clock)
{
    bl_log_t h = {.session = t->session, .len = len, .offset = t->next, .base = t->base, .clock = clock};
    memcpy(zone, &h, sizeof h);
    int i = t->fly[0].used ? 1 : 0;
    t->fly[i].used = true;
    t->fly[i].seq = seq;
    t->fly[i].end = t->next + len;
    t->next += len;
}

/* Sort du paquet numéro `seq` : arrivé chez le pair, ou non */
static inline void bl_flux_tx_fate(bl_flux_tx_t *t, uint8_t seq, bool arrived)
{
    for (int i = 0; i < 2; i++) {
        if (!t->fly[i].used || t->fly[i].seq != seq)
            continue;
        if (!arrived) {
            bl_flux_tx_lost(t);
        } else {
            t->fly[i].used = false;
            if ((int32_t)(t->fly[i].end - t->base) > 0)
                t->base = t->fly[i].end;
        }
        return;
    }
}

/* Reste-t-il un paquet en route ? */
static inline bool bl_flux_tx_flying(const bl_flux_tx_t *t)
{
    return t->fly[0].used || t->fly[1].used;
}

/* ---------------------------------------------------------------- receveur */

typedef struct {
    bool have;
    uint16_t session;
    uint32_t expected;  /* position du prochain octet attendu */
} bl_flux_rx_t;

typedef struct {
    const uint8_t *data; /* octets nouveaux, dans le paquet */
    uint32_t len;
    uint32_t lost;       /* octets que l'émetteur a jetés avant ceux-ci */
    uint32_t clock;      /* horloge de l'émetteur */
    bool fresh;          /* un nouveau flux commence */
} bl_flux_in_t;

/* Lit la zone PCM d'un paquet BL_FLAG_LOG. Retourne true s'il y a du nouveau dans `in`. */
static inline bool bl_flux_rx(bl_flux_rx_t *r, const uint8_t *zone, bl_flux_in_t *in)
{
    bl_log_t h;
    memcpy(&h, zone, sizeof h);
    memset(in, 0, sizeof *in);
    if (h.len > BL_LOG_MAX)
        return false;
    in->clock = h.clock;
    if (!r->have || r->session != h.session) {
        r->have = true;
        r->session = h.session;
        r->expected = h.base;
        in->fresh = true;
    }
    if ((int32_t)(h.base - r->expected) > 0) {
        in->lost = h.base - r->expected;
        r->expected = h.base;
    }
    uint32_t skip = r->expected - h.offset;   /* déjà reçu en tête du morceau ; énorme s'il arrive trop tôt */
    if (skip < h.len) {
        in->data = zone + sizeof h + skip;
        in->len = h.len - skip;
        r->expected += in->len;
    }
    return in->len || in->lost || in->fresh;
}

#endif
