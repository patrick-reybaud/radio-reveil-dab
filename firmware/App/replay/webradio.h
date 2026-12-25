/* Radios en ligne : les stations de l'annuaire radio-browser.info, écoutées en direct par le Wi-Fi
 * du module, vues de l'interface et de la logique applicative.
 *
 * Trois parties :
 *   - l'annuaire (wrcat.c, commun à la carte et au simulateur) : stations trouvées par leur nom, ou
 *     les plus écoutées de France. Le module interroge l'annuaire et ne rend que les stations que
 *     le poste sait lire (flux MP3 ou AAC en direct) ;
 *   - les stations favorites (wrfav.c), gardées par la radio avec ses réglages : ce sont elles
 *     qu'un réveil peut jouer ; et celles des touches de présélection (wrfav.c aussi) ;
 *   - l'écoute : le lecteur du replay (rpplayer.c sur la carte, sim/replay_sim.c dans le
 *     simulateur), qui lit ici un flux sans fin. Son état se lit par replay_get() : `live` est
 *     vrai, `web` est la station. Comme le replay, la radio en ligne prend la place du DAB+, qui
 *     reste accordé.
 *
 * Toutes ces fonctions sont non bloquantes et appelables depuis la tâche UI.
 */
#ifndef WEBRADIO_H
#define WEBRADIO_H

#include <stdbool.h>
#include <stdint.h>

#define WEBRADIO_NAME_MAX 64      /* nom d'une station, zéro final compris */
#define WEBRADIO_URL_MAX 200      /* adresse de son flux, zéro final compris */
#define WEBRADIO_TITLE_MAX 96     /* titre en cours, donné par le flux */
#define WEBRADIO_LIST_MAX 60      /* stations rendues par une demande à l'annuaire */
#define WEBRADIO_FAVS_MAX 24      /* stations favorites */
#define WEBRADIO_QUERY_MAX 40     /* octets des mots d'une recherche, zéro final compris */
#define WEBRADIO_COUNTRY "FR"     /* pays des « plus écoutées » */

typedef struct {
    char name[WEBRADIO_NAME_MAX];
    char url[WEBRADIO_URL_MAX];
    char country[3];              /* deux lettres, ou vide */
    char codec;                   /* 'M' : MP3 ; 'A' : AAC */
    uint16_t kbps;                /* débit annoncé par l'annuaire, 0 si inconnu */
} webradio_t;

/* Le module sait-il écouter une radio en ligne (version 0.11.0 ou plus), et est-il là ? */
bool webradio_supported(void);

/* --- Annuaire -------------------------------------------------------------------------------- */

typedef enum { WEBRADIO_LIST_EMPTY, WEBRADIO_LIST_LOADING, WEBRADIO_LIST_READY, WEBRADIO_LIST_FAILED } webradio_list_state_t;

typedef struct {
    webradio_list_state_t state;
    bool top;                     /* les plus écoutées du pays, sinon une recherche par nom */
    char query[WEBRADIO_QUERY_MAX];
    uint16_t count;               /* stations lisibles par webradio_item() */
    uint16_t hidden;              /* stations écartées : leur flux n'est pas de ceux que le poste lit */
    bool truncated;               /* il y en avait davantage */
    const char *error;            /* texte à afficher si state = FAILED */
    uint32_t list;                /* change avec la demande */
    uint32_t seq;                 /* change avec le contenu */
} webradio_list_t;

/* Stations dont le nom contient ces mots, les plus écoutées d'abord. Une recherche déjà faite
 * ressert un quart d'heure. */
void webradio_open_find(const char *query);
/* Les stations les plus écoutées de France */
void webradio_open_top(void);
/* Nouvel essai après un échec */
void webradio_retry(void);
void webradio_list(webradio_list_t *st);
bool webradio_item(int index, webradio_t *out);

/* --- Stations favorites ---------------------------------------------------------------------- */

int webradio_fav_count(void);
/* Dans l'ordre où elles ont été ajoutées. `uid`, s'il n'est pas NULL, reçoit le numéro de la
 * favorite : il ne change jamais, et c'est lui que garde un réveil. */
bool webradio_fav_get(int index, webradio_t *out, uint16_t *uid);
bool webradio_fav_find(uint16_t uid, webradio_t *out);
/* Numéro de la favorite qui a cette adresse, 0 si elle n'y est pas */
uint16_t webradio_fav_uid(const char *url);
/* Ajoute la station, ou met à jour son nom si son adresse y est déjà. false : la liste est pleine,
 * ou la station n'a pas de nom ou pas d'adresse. Écrit aussitôt en mémoire permanente. */
bool webradio_fav_add(const webradio_t *st);
void webradio_fav_remove(const char *url);

/* --- Présélections --------------------------------------------------------------------------- */

/* Une touche de présélection de l'écran principal garde une station DAB+ (son SId, dans les
 * réglages) ou une radio en ligne : celle-ci est gardée ici, entière, avec son adresse. Elle ne
 * dépend pas des favorites : retirer une favorite ne vide pas la touche. C'est app.c qui tient les
 * deux sortes ensemble (app_preset_*) ; l'interface passe par lui.
 * `n` : numéro de la touche, de 0 à PRESETS_MAX - 1 (settings.h). */
#define WEBRADIO_PRESETS_MAX 8
bool webradio_preset_get(int n, webradio_t *out);
/* Touche qui garde cette adresse, -1 si aucune */
int webradio_preset_find(const char *url);
/* Garde la station sur la touche ; `st` NULL : la touche ne garde plus de radio en ligne. false :
 * numéro hors limites, ou station sans nom ou sans adresse. Écrit en mémoire permanente si quelque
 * chose a changé. */
bool webradio_preset_set(int n, const webradio_t *st);
void webradio_preset_clear_all(void);
/* Change à chaque modification : les écrans s'en servent pour savoir s'ils sont à jour */
uint32_t webradio_preset_seq(void);

/* Dernière radio en ligne écoutée, pour la reprendre en rallumant le poste. `st` NULL : on est
 * revenu au DAB+, il n'y en a plus. */
void webradio_set_last(const webradio_t *st);
bool webradio_last(webradio_t *out);

/* --- Écoute ---------------------------------------------------------------------------------- */

/* Écoute la station. L'état se lit par replay_get(), l'arrêt se demande par replay_stop(). */
void webradio_play(const webradio_t *st);
/* Recule ou avance de `seconds` dans ce qui a été reçu ; INT32_MAX : retour au direct */
void webradio_shift(int32_t seconds);

/* Texte d'une erreur du module à propos d'une radio en ligne (« DIR », « FILE », « FORMAT »…) */
const char *webradio_error_text(const char *code);

#endif
