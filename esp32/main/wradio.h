/* Radios en ligne : l'annuaire radio-browser.info et les flux en direct (MP3, ou AAC en trames ADTS).
 *
 * radio-browser.info est un annuaire libre tenu par des bénévoles : une API ouverte, sans clé, des
 * données dans le domaine public. On y cherche une station par son nom, ou les plus écoutées d'un
 * pays ; il rend pour chacune l'adresse de son flux.
 *
 * Code portable, sans ESP-IDF ni cJSON : essayé sur le poste par tests/replay (test_wradio), avec de
 * vraies réponses de l'annuaire et de vrais débuts de flux.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WRADIO_NAME_MAX 64      /* nom d'une station, zéro final compris */
#define WRADIO_URL_MAX 200      /* adresse d'un flux : 99 stations sur 100 en font moins de 100 */
#define WRADIO_TITLE_MAX 96     /* titre en cours, donné par le flux */
#define WRADIO_PATH_MAX 256     /* demande à l'annuaire */
#define WRADIO_FIND_MAX 60      /* stations rendues par demande */
#define WRADIO_ASK 200          /* stations demandées : une partie n'est pas lisible par le poste */
#define WRADIO_OBJ_MAX 4096     /* description d'une station dans la réponse : 1,2 Ko en moyenne */
#define WRADIO_LINE_MAX (WRADIO_NAME_MAX + WRADIO_URL_MAX + 24)

/* Serveurs de l'annuaire, dans l'ordre où les essayer. Le premier nom désigne l'un d'eux au hasard. */
#define WRADIO_HOSTS 4
extern const char *const wradio_hosts[WRADIO_HOSTS];

/* Chemin de la demande : les stations dont le nom contient `words`, ou (`words` vide) les plus
 * écoutées du pays `country` (deux lettres, « FR »). Les plus écoutées d'abord dans les deux cas.
 * Retourne false si rien n'est demandé ou si le chemin ne tient pas. */
bool wradio_search_path(char *buf, size_t size, const char *words, const char *country);

typedef struct {
    char name[WRADIO_NAME_MAX];
    char url[WRADIO_URL_MAX];
    char country[3];            /* deux lettres, ou vide */
    char codec;                 /* 'M' : MP3 ; 'A' : AAC */
    uint16_t kbps;              /* débit annoncé, 0 si inconnu */
} wradio_station_t;

typedef void (*wradio_station_cb)(void *ctx, const wradio_station_t *st);

/* Lecture de la réponse au fil de son arrivée : la liste entière (250 Ko pour 200 stations) n'est
 * jamais gardée, seulement la station en cours de lecture. */
typedef struct {
    int found;                  /* stations rendues */
    int unplayable;             /* stations écartées : flux HLS, Ogg, adresse trop longue… */
    bool more;                  /* il y en avait davantage que WRADIO_FIND_MAX */
    bool bad;                   /* ce n'est pas la réponse attendue */
    bool closed;                /* la liste a été lue jusqu'au bout */
    /* interne */
    int depth;
    bool in_str, esc, over;
    size_t len;
    uint32_t seen[WRADIO_FIND_MAX];     /* adresses déjà rendues : l'annuaire a des doublons */
    char obj[WRADIO_OBJ_MAX];
} wradio_parse_t;

void wradio_parse_init(wradio_parse_t *p);
/* Donne un morceau de la réponse ; `cb` est appelé pour chaque station lisible. Retourne false
 * quand la suite est inutile : assez de stations, ou réponse inattendue (`bad`). */
bool wradio_parse_feed(wradio_parse_t *p, const char *data, size_t n, wradio_station_cb cb, void *ctx);

/* Ligne de liste envoyée à la radio : « W codec débit pays nom adresse », champs séparés par des
 * tabulations, fin de ligne comprise. Retourne sa longueur, 0 si elle ne tient pas. */
size_t wradio_line(char *buf, size_t size, const wradio_station_t *st);

/* --- Flux en direct --------------------------------------------------------------------------- */

typedef enum {
    WRADIO_UNKNOWN,             /* rien de sûr : à voir d'après l'autre indice */
    WRADIO_MP3,
    WRADIO_AAC,                 /* trames ADTS */
    WRADIO_LIST,                /* liste de lecture (M3U, PLS) ou flux HLS : pas un flux direct */
    WRADIO_OTHER,               /* Ogg, FLAC, MP4, page web… : le poste ne le lit pas */
} wradio_kind_t;

/* Genre du flux d'après le type annoncé par le serveur (« Content-Type ») */
wradio_kind_t wradio_kind_of_type(const char *content_type);
/* Genre du flux d'après son début (2 Ko suffisent) : trois trames qui se suivent. Les serveurs
 * annoncent parfois un type faux ; quand le début est sûr, c'est lui qu'on croit. `*rate` : débit
 * en octets par seconde (celui de la première trame en MP3, mesuré sur les trames vues en AAC),
 * 0 s'il n'est pas connu. */
wradio_kind_t wradio_sniff(const uint8_t *p, size_t n, uint32_t *rate);

/* Titres glissés dans le flux (« ICY », demandés par l'en-tête « Icy-MetaData: 1 ») : tous les
 * `metaint` octets de son, un octet de longueur (en seizaines), puis un texte
 * « StreamTitle='Artiste - Titre'; ». */
typedef struct {
    uint32_t metaint;           /* 0 : le serveur n'en envoie pas */
    uint32_t left;              /* octets de son avant le prochain texte */
    uint16_t meta_left, meta_len;
    bool in_meta;
    bool changed;               /* `title` vient de changer : à remettre à false une fois lu */
    char title[WRADIO_TITLE_MAX];
    char meta[512];
} wradio_icy_t;

void wradio_icy_init(wradio_icy_t *s, uint32_t metaint);
/* Retire les textes du morceau reçu : `data` ne contient plus que du son, dont la longueur est
 * retournée. */
size_t wradio_icy_feed(wradio_icy_t *s, uint8_t *data, size_t n);
