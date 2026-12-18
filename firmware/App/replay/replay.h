/* Écoute en replay des émissions de Radio France, vue de l'interface et de la logique applicative.
 *
 * Deux parties :
 *   - le catalogue (rpcat.c, commun à la carte et au simulateur) : diffusions d'une journée sur une
 *     station, épisodes passés d'une émission. Le modem interroge l'Open API de Radio France ;
 *   - le lecteur (rpplayer.c sur la carte, sim/replay_sim.c dans le simulateur) : lecture, pause,
 *     déplacement. Comme le son du téléphone, il prend la place de la radio, qui reste accordée :
 *     le direct revient aussitôt.
 *
 * Toutes ces fonctions sont non bloquantes et appelables depuis la tâche UI. Rien n'est enregistré.
 */
#ifndef REPLAY_H
#define REPLAY_H

#include <stdbool.h>
#include <stdint.h>

#define REPLAY_SHOW_MAX 64
#define REPLAY_TITLE_MAX 160
#define REPLAY_LIST_MAX 160
#define REPLAY_DAYS 30            /* journées proposées, aujourd'hui comprise */

typedef struct {
    uint32_t id;                  /* numéro donné par le modem, qui garde l'adresse du fichier */
    uint32_t start;               /* heure de diffusion, UTC */
    uint32_t dur_s;               /* 0 = inconnue */
    bool has_show;                /* les autres épisodes de l'émission peuvent être demandés */
    char show[REPLAY_SHOW_MAX];
    char title[REPLAY_TITLE_MAX];
} replay_item_t;

/* --- Catalogue ------------------------------------------------------------------------------- */

typedef enum { REPLAY_LIST_EMPTY, REPLAY_LIST_LOADING, REPLAY_LIST_READY, REPLAY_LIST_FAILED } replay_list_state_t;

typedef struct {
    replay_list_state_t state;
    bool show;                    /* épisodes d'une émission, sinon une journée */
    int day;                      /* journée affichée : 0 = aujourd'hui, 1 = hier… */
    uint16_t count;               /* éléments lisibles par replay_item() */
    uint16_t hidden;              /* diffusions que Radio France ne propose pas à la réécoute */
    bool more;                    /* liste d'épisodes : il y en a de plus anciens */
    char show_name[REPLAY_SHOW_MAX];
    const char *error;            /* texte à afficher si state = FAILED */
    uint32_t list;                /* numéro de la liste : tant qu'il ne change pas, les éléments
                                   * déjà lus restent, d'autres s'ajoutent à la suite */
    uint32_t seq;                 /* change avec le contenu */
} replay_list_t;

/* Cette station DAB a-t-elle un catalogue ? */
bool replay_has_catalog(uint16_t sid, const char *label);

/* Affiche une journée (5 h du matin à 5 h le lendemain). Aujourd'hui : la diffusion la plus récente
 * d'abord ; jours passés : dans l'ordre. */
void replay_open_day(uint16_t sid, const char *label, int day);
/* Affiche les épisodes de l'émission de cet élément, les plus récents d'abord */
void replay_open_show(const replay_item_t *it);
/* Épisodes plus anciens, ou nouvel essai après un échec */
void replay_more(void);
/* Revient de la liste d'épisodes à la journée */
void replay_close_show(void);
/* Premier jour (heure locale de 5 h) d'une journée du catalogue */
uint32_t replay_day_start(int day);

void replay_list(replay_list_t *st);
bool replay_item(int index, replay_item_t *out);

/* --- Lecteur --------------------------------------------------------------------------------- */

typedef enum {
    REPLAY_OFF,
    REPLAY_STARTING,              /* ouverture, ou attente de données */
    REPLAY_PLAYING,
    REPLAY_PAUSED,
} replay_state_t;

typedef struct {
    replay_state_t state;
    replay_item_t item;
    char station[49];
    uint32_t pos_s, dur_s;
    uint32_t ahead_s;             /* son reçu d'avance */
    uint32_t end_seq;             /* change quand une émission est finie */
    uint32_t fail_seq;            /* change quand une lecture a échoué */
    const char *error;            /* raison du dernier échec */
} replay_status_t;

void replay_get(replay_status_t *st);
bool replay_active(void);

void replay_play(const replay_item_t *it, const char *station);
void replay_pause(bool pause);
void replay_seek(uint32_t second);
/* Arrête le replay : la radio reprend en direct */
void replay_stop(void);
/* Veille : arrête le replay et coupe le Wi-Fi du modem */
void replay_off(void);

/* Texte d'une erreur du modem (« WIFI », « API »…) */
const char *replay_error_text(const char *code);

#endif
