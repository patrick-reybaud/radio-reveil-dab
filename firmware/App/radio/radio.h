/* API radio utilisée par l'interface (App/ui) et par la logique applicative (App/app).
 *
 * Implémentée par App/radio/radio.c sur la carte, et par sim/radio_sim.c dans le
 * simulateur. Toutes les fonctions sont non bloquantes et appelables depuis la tâche UI :
 * les commandes sont transmises à la tâche radio, l'état se lit par instantané.
 */
#ifndef RADIO_H
#define RADIO_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    RADIO_OFF,        /* dongle hors tension ou au repos */
    RADIO_STARTING,   /* initialisation du dongle (8 à 10 s après mise sous tension) */
    RADIO_TUNING,     /* accord et lecture du FIC */
    RADIO_PLAYING,
    RADIO_NO_SIGNAL,  /* multiplex non verrouillé, nouvelles tentatives en cours */
    RADIO_SCANNING,
    RADIO_ERROR,      /* dongle absent ou ne répond pas */
} radio_state_t;

#define RADIO_DLS_MAX 129   /* 128 octets UTF-8 + 0 */

typedef struct {
    radio_state_t state;
    uint16_t sid;              /* station en cours (0 = aucune) */
    char label[49];            /* UTF-8 */
    char ensemble[49];
    char channel[4];           /* "8C" */
    uint8_t pty;               /* genre (FIG 0/17), 0 = inconnu */
    char format[32];           /* "HE-AAC 48 kHz stéréo" */
    uint16_t bitrate;

    char dls[RADIO_DLS_MAX];   /* texte défilant (UTF-8) */
    char artist[65];           /* DL Plus, vide si absent */
    char title[65];
    uint32_t dls_seq;          /* incrémenté à chaque nouveau texte */
    uint32_t slide_seq;        /* incrémenté à chaque nouvelle image */

    uint8_t signal;            /* qualité 0..100 (100 = parfait) */
    uint8_t volume;            /* 0..100 */
    bool muted;

    bool paused;               /* écoute différée en pause */
    uint32_t delay_s;          /* retard sur le direct (0 = direct) */
    uint32_t buffer_s;         /* durée disponible dans le tampon différé */

    /* Scan */
    uint8_t scan_index;        /* canal en cours (0..scan_total-1) */
    uint8_t scan_total;
    uint16_t scan_found;       /* services trouvés */
    bool scan_kept;            /* dernière recherche : rien trouvé, les stations connues sont gardées */

    /* Diagnostic */
    uint32_t au_ok, au_bad, rs_fixed, rs_failed, sync_lost;
    uint8_t dongle_fw;
    char dongle_id[4];
} radio_status_t;

void radio_init(void);

void radio_get_status(radio_status_t *st);

/* Allume le dongle et joue la station (sid présent dans la base). */
void radio_play(uint16_t sid);
/* Arrête la lecture et coupe le dongle (radio_play le rallume). */
void radio_stop(void);

/* Tâche audio seulement : le décodeur AAC du direct rend sa mémoire (le replay ouvre le sien pour une
 * émission en AAC, et le tas n'en loge qu'un à coup sûr). Il se rouvre seul à la première trame du direct. */
void radio_aac_release(void);
void radio_set_volume(uint8_t volume);          /* 0..100, appliqué immédiatement */
/* Montée progressive de 0 au volume donné (réveil). */
void radio_fade_in(uint8_t volume, uint16_t seconds);
/* Allumage en douceur : le son reste à zéro tant que rien ne sort (accord, attente du flux), puis monte
 * jusqu'au volume réglé en `ms`. Un réglage du volume entre-temps change seulement où il arrive. */
void radio_soft_start(uint16_t ms);
/* Extinction en douceur : le son descend jusqu'au silence en `ms` et y reste, sans rien arrêter : à
 * l'appelant d'appeler radio_stop() ensuite (sans quoi le son revient de lui-même au bout de trois secondes).
 * Un ordre qui fait jouer autre chose entre-temps (lecture, sonnerie, montée d'un réveil, recherche) annule
 * la descente ; 0 l'annule aussi. Le volume réglé n'est pas touché : il revient tel quel après l'arrêt, ou si
 * la descente est annulée. */
void radio_fade_out(uint16_t ms);
void radio_mute(bool mute);
/* Égaliseur du haut-parleur : relit les réglages (eq_preset, eq_bass, eq_treble, eq_loudness) et les
 * applique. À appeler après les avoir modifiés. */
void radio_eq_update(void);

/* Écoute différée */
void radio_pause(void);
void radio_resume(void);
void radio_go_live(void);
void radio_seek(int32_t seconds);                /* relatif, borné au tampon */

/* Scan de la bande III. reset = oublier les stations existantes. */
void radio_scan_start(bool reset);
void radio_scan_cancel(void);

/* Remise à l'heure : allume brièvement le dongle sur le multiplex de la dernière station, lit
 * l'heure (FIG 0/10, jusqu'à 70 s pour un changement de minute) puis l'éteint. Sans effet si la
 * radio est allumée. */
void radio_sync_time(void);

/* Sonnerie seule (réveil) : la radio se tait, la sonnerie `tone` (tones.h) joue au volume
 * courant (radio_fade_in s'applique). */
void radio_tone(bool on, uint8_t tone);
/* Son superposé à la radio, qui est baissée pendant ce temps (minuteur, essai d'une
 * sonnerie) : `ms` = durée (RADIO_OVERLAY_FOREVER = jusqu'à l'arrêt), 0 = arrêt immédiat ;
 * volume 0..100 propre à ce son. */
#define RADIO_OVERLAY_FOREVER 0xFFFFFFFFu
void radio_overlay(uint8_t tone, uint32_t ms, uint8_t volume);
/* Carte seulement : une sonnerie, seule ou superposée, est-elle en cours ? */
bool radio_tone_active(void);

/* Dernière image du diaporama, décodée en RGB565. Retourne false si aucune.
 * Le pointeur reste valide jusqu'au prochain incrément de slide_seq. */
bool radio_get_slide(const uint16_t **pixels, uint16_t *w, uint16_t *h);

#endif
