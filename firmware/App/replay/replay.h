/* Écoute en replay des émissions de Radio France, vue de l'interface et de la logique applicative.
 *
 * Trois parties :
 *   - le catalogue (rpcat.c, commun à la carte et au simulateur) : diffusions d'une journée sur une
 *     station, épisodes passés d'une émission, émissions trouvées par une recherche de mots dans
 *     leur titre. Le modem interroge l'Open API de Radio France ;
 *   - le lecteur (rpplayer.c sur la carte, sim/replay_sim.c dans le simulateur) : lecture, pause,
 *     déplacement. Comme le son du téléphone, il prend la place de la radio, qui reste accordée :
 *     le direct revient aussitôt ;
 *   - les émissions favorites (rpfav.c), gardées par la radio avec ses réglages.
 *
 * Toutes ces fonctions sont non bloquantes et appelables depuis la tâche UI. Aucun son n'est
 * enregistré.
 */
#ifndef REPLAY_H
#define REPLAY_H

#include <stdbool.h>
#include <stdint.h>

#include "webradio.h"

#define REPLAY_SHOW_MAX 64
#define REPLAY_TITLE_MAX 160
#define REPLAY_LIST_MAX 160
#define REPLAY_DAYS 30            /* journées proposées, aujourd'hui comprise */
#define REPLAY_QUERY_MAX 40       /* octets des mots d'une recherche, zéro final compris */
#define REPLAY_URL_MAX 160        /* adresse de la page d'une émission, zéro final compris */
#define REPLAY_STATION_MAX 32     /* nom d'une station, zéro final compris */
#define REPLAY_FAVS_MAX 24        /* émissions favorites */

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
    bool show;                    /* épisodes d'une émission, sinon une journée ou une recherche */
    bool find;                    /* émissions trouvées par une recherche : seul leur titre compte,
                                   * et chacune s'ouvre par replay_open_show() */
    bool truncated;               /* recherche : il y en avait davantage, les mots sont trop vagues */
    uint16_t scanned;             /* recherche en cours : émissions déjà passées en revue */
    char query[REPLAY_QUERY_MAX];
    int day;                      /* journée affichée : 0 = aujourd'hui, 1 = hier… */
    uint16_t count;               /* éléments lisibles par replay_item() */
    uint16_t hidden;              /* diffusions que Radio France ne propose pas à la réécoute */
    bool more;                    /* liste d'épisodes : il y en a de plus anciens */
    char show_name[REPLAY_SHOW_MAX];
    char show_url[REPLAY_URL_MAX];    /* épisodes : adresse de l'émission, celle qui la désigne dans
                                       * les favoris. Vide tant que le modem ne l'a pas donnée, et
                                       * toujours avec un module d'avant la version 0.7.1 */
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
/* Affiche les émissions de la station dont le titre contient ces mots (accents et majuscules sans
 * importance, chaque mot pouvant n'être qu'un début : « affaire sens » trouve « Affaires
 * sensibles »). Le modem lit d'abord la liste des émissions de la station, ce qui prend de dix à
 * trente secondes la première fois ; les émissions trouvées s'affichent au fur et à mesure. */
void replay_open_find(uint16_t sid, const char *label, const char *query);
/* Épisodes plus anciens, ou nouvel essai après un échec */
void replay_more(void);
/* Revient de la liste d'épisodes à la journée */
void replay_close_show(void);
/* Premier jour (heure locale de 5 h) d'une journée du catalogue */
uint32_t replay_day_start(int day);

void replay_list(replay_list_t *st);
bool replay_item(int index, replay_item_t *out);

/* --- Émissions favorites --------------------------------------------------------------------- */

/* Une émission qu'on veut retrouver d'un geste. Son adresse (celle de sa page chez Radio France)
 * la désigne : c'est par elle que le modem redemande ses épisodes, des jours plus tard. */
typedef struct {
    char title[REPLAY_SHOW_MAX];
    char station[REPLAY_STATION_MAX];   /* station où elle a été trouvée, pour l'affichage */
    char url[REPLAY_URL_MAX];
} replay_fav_t;

int replay_fav_count(void);
bool replay_fav_get(int index, replay_fav_t *out);      /* dans l'ordre où elles ont été ajoutées */
bool replay_fav_is(const char *url);
/* Ajoute l'émission, ou met à jour son titre si elle y est déjà. false : la liste est pleine, ou
 * l'adresse est vide ou trop longue. Écrit aussitôt en mémoire permanente. */
bool replay_fav_add(const char *title, const char *station, const char *url);
void replay_fav_remove(const char *url);
/* Affiche les épisodes d'une émission favorite, les plus récents d'abord */
void replay_open_fav(const replay_fav_t *fav);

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
    bool ended;                   /* finie, et tenue pour l'épisode suivant (replay_hold_end) */
    uint32_t fail_seq;            /* change quand une lecture a échoué */
    const char *error;            /* raison du dernier échec */
    /* Radio en ligne (webradio.h) : un flux sans fin, donc ni position ni durée. `item.show` porte
     * le nom de la station. */
    bool live;
    webradio_t web;               /* la station écoutée */
    uint32_t delay_s;             /* retard sur le direct, après une pause ou un retour en arrière */
    uint32_t back_s;              /* ce qu'on peut encore reculer */
    char now[WEBRADIO_TITLE_MAX]; /* titre en cours, si le flux le donne */
} replay_status_t;

void replay_get(replay_status_t *st);
bool replay_active(void);

void replay_play(const replay_item_t *it, const char *station);
void replay_pause(bool pause);
void replay_seek(uint32_t second);
/* Pour l'émission en cours : à sa fin, garder la main en silence au lieu de rendre le son au direct.
 * L'interface lance alors l'épisode suivant (replay_play) ou arrête (replay_stop) ; sans l'un ni
 * l'autre, le direct reprend au bout de 100 s (pause non comptée). replay_play() remet ce choix à faux : il se redemande
 * pour chaque épisode. */
void replay_hold_end(bool hold);
/* Arrête le replay : la radio reprend en direct */
void replay_stop(void);
/* Veille : arrête le replay et coupe le Wi-Fi du modem */
void replay_off(void);

/* Texte d'une erreur du modem (« WIFI », « API »…) */
const char *replay_error_text(const char *code);

#endif
