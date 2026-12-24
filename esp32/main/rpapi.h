/* Open API de Radio France : demandes GraphQL et lecture des réponses.
 *
 * Code portable (cJSON seulement), essayé sur le poste par tests/replay avec de vraies réponses.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Une diffusion réécoutable. L'API donne le fichier MP3 d'une partie seulement des diffusions ; pour
 * les autres elle ne donne que l'adresse de leur page sur le site de Radio France, où se lit celle
 * de leur fichier (rpapi_scan), le plus souvent un M4A (m4a.h). */
typedef struct {
    int64_t start;          /* heure de diffusion, UTC */
    uint32_t duration;      /* secondes, 0 si inconnue */
    const char *show;       /* émission, "" si inconnue */
    const char *title;
    const char *url;        /* fichier MP3 donné par l'API, "" s'il n'y en a pas */
    const char *page;       /* sinon, page de la diffusion sur le site */
    const char *show_url;   /* page de l'émission, "" si inconnue */
} rpapi_item_t;

typedef void (*rpapi_item_cb)(void *ctx, const rpapi_item_t *it);

typedef struct {
    int items;              /* diffusions réécoutables */
    int hidden;             /* diffusions sans fichier à réécouter */
    char cursor[24];        /* suite de la liste, "" s'il n'y en a pas */
} rpapi_result_t;

/* Corps de la demande (JSON), retourne false si un argument est refusé ou ne tient pas */
bool rpapi_day_query(char *buf, size_t size, const char *station, int64_t start, int64_t end);
bool rpapi_show_query(char *buf, size_t size, const char *show_url, const char *cursor);

#define RPAPI_PAGE 20       /* épisodes par demande */

/* Lit une réponse. Seules les diffusions commencées dans [start, end[ sont gardées : l'API rend
 * aussi celles qui étaient en cours au début de la tranche, déjà vues dans la précédente.
 * `pages` : les diffusions qui n'ont que leur page sont rendues aussi (la radio sait lire leur
 * fichier) ; sinon elles comptent parmi celles sans fichier, comme avant.
 * Retourne false si la réponse n'est pas celle attendue. */
bool rpapi_day_parse(const char *json, int64_t start, int64_t end, bool pages, rpapi_item_cb cb, void *ctx, rpapi_result_t *res);
bool rpapi_show_parse(const char *json, bool pages, rpapi_item_cb cb, void *ctx, rpapi_result_t *res);

/* Épisodes d'une émission lus sur le site de Radio France, qui les a tous : les diffusions à
 * l'antenne, les rediffusions (rattachées à la page de leur première diffusion) et les années
 * passées. L'Open API n'en donne qu'une partie. Le site sert cette liste en données, par pages de
 * vingt : « <page de l'émission>/__data.json », puis « …/__data.json?p=2 » et ainsi de suite.
 *
 * rpapi_site_page : numéro de la page que désigne une suite de liste ; 1 pour "", N pour « #N »,
 * 0 si la suite n'est pas du site (elle vient alors de l'Open API).
 * rpapi_site_url : adresse à demander ; false si l'émission n'est pas rangée comme le site le fait
 * (« …/<station>/podcasts/<émission> »). Les adresses que donne l'API sont au nom de la station
 * (www.franceinter.fr), qui renvoie à www.radiofrance.fr : on y va tout droit. */
#define RPAPI_SITE_URL 320
unsigned rpapi_site_page(const char *cursor);
bool rpapi_site_url(char *buf, size_t size, const char *show_url, unsigned page);
/* Lit une page de la liste. Chaque épisode qui a un son et une page est rendu, désigné par sa
 * page ; les autres (la météo, certains journaux) comptent parmi ceux sans fichier. Avec `gaps`,
 * ceux qui ont un son mais pas de page sont rendus aussi, sans adresse (`url` et `page` vides),
 * tout en restant comptés sans fichier : l'Open API en donne parfois le MP3, à retrouver par
 * l'heure de diffusion, qui est la même des deux côtés. `res->cursor` désigne la page suivante.
 * Retourne false si la réponse n'a pas la forme attendue. */
bool rpapi_site_parse(const char *json, unsigned page, bool gaps, rpapi_item_cb cb, void *ctx, rpapi_result_t *res);

/* Les deux listes d'une même émission, réunies. Ni l'une ni l'autre n'est complète : le site n'a
 * pas de page pour certains journaux, que l'Open API donne en MP3 ; l'API n'a rien pour les
 * rediffusions ni, souvent, pour le dernier épisode. Les épisodes d'une page sont gardés ici le
 * temps de les rapprocher. */
#define RPAPI_ROWS 64
typedef struct {
    int64_t start;
    uint32_t duration;
    bool page;                    /* `url` est une page du site, où l'adresse du fichier reste à lire */
    char url[RPAPI_SITE_URL];     /* "" : rien à écouter */
    char title[160];
} rpapi_row_t;
typedef struct {
    rpapi_row_t *rows;            /* RPAPI_ROWS places, données par l'appelant */
    int n;
    int mp3;                      /* épisodes dont le fichier est donné tel quel */
    int dropped;                  /* épisodes écartés : liste pleine ou adresse trop longue */
} rpapi_rows_t;
/* Un rpapi_item_cb : range l'épisode dans le rpapi_rows_t donné en contexte */
void rpapi_rows_add(void *ctx, const rpapi_item_t *it);
/* Complète la liste du site par celle de l'API, épisode par épisode (même heure de diffusion) :
 * le MP3 que donne l'API passe devant la page du site, c'est le chemin le plus court ; une page
 * donnée par l'API ne sert que si le site n'en a pas. Une diffusion de l'API ne sert qu'un épisode,
 * et une heure inconnue (0) ne rapproche rien. Retourne le nombre d'épisodes à écouter. */
int rpapi_rows_merge(rpapi_rows_t *site, const rpapi_rows_t *api);
/* Réunit les deux listes de la première page d'une émission et dit laquelle écrire ; `site` ou `api`
 * est NULL quand cette source n'a pas répondu (`rs`, `ra` : ce que leur lecture a rendu). La liste
 * du site, complétée, est rendue sauf si l'émission vit sur l'API : liste de l'API plus fournie,
 * surtout en MP3, ou plus d'un épisode sur cinq qui n'a de fichier que par elle (les journaux sans
 * page sur le site). La suite rendue est celle de la liste choisie, pour que les pages suivantes
 * viennent de la même source. `res` : épisodes à écouter, épisodes sans fichier, suite. Retourne la
 * liste à écrire, dont les lignes sans adresse sont à passer ; NULL si aucune source n'a répondu. */
const rpapi_rows_t *rpapi_rows_pick(rpapi_rows_t *site, const rpapi_result_t *rs, const rpapi_rows_t *api,
                                    const rpapi_result_t *ra, rpapi_result_t *res);
/* Épisodes sans adresse qui tiennent tout entiers dans un épisode à écouter, plus long, de la même
 * liste : le récit et l'invité d'une émission dont l'intégrale est là. Rien ne manque alors à
 * l'auditeur, et ils ne sont pas à compter parmi les épisodes sans fichier. */
int rpapi_rows_parts(const rpapi_rows_t *l);

/* Adresse du fichier audio d'une diffusion, lue dans sa page web : le bloc de description que le
 * site y place pour les moteurs de recherche (JSON-LD) la donne sous le nom « contentUrl ». La page
 * arrive par morceaux, on s'arrête dès que l'adresse est là (vers 12 Ko sur 400). */
#define RPAPI_MEDIA_MAX 400
typedef enum { RPAPI_MEDIA_NONE, RPAPI_MEDIA_MP3, RPAPI_MEDIA_M4A } rpapi_media_t;
typedef struct {
    uint8_t state, matched, hex;
    uint16_t len;
    char url[RPAPI_MEDIA_MAX];
} rpapi_scan_t;
void rpapi_scan_init(rpapi_scan_t *s);
/* Donne un morceau de la page. Retourne le genre du fichier dès que son adresse est entière dans
 * `s->url`, RPAPI_MEDIA_NONE s'il faut la suite. Une adresse qui n'est ni un MP3 ni un M4A est
 * passée, la recherche continue. */
rpapi_media_t rpapi_scan(rpapi_scan_t *s, const char *data, size_t n);
/* Genre d'un fichier d'après la fin de son adresse (avant un éventuel « ? ») */
rpapi_media_t rpapi_media_kind(const char *url);

/* Émissions d'une station, par pages de RPAPI_SHOWS (l'API n'en donne pas plus à la fois). Elle n'a
 * pas de recherche : le modem lit la liste entière et cherche lui-même dans les titres. */
#define RPAPI_SHOWS 100
#define RPAPI_CURSOR_MAX 80
bool rpapi_shows_query(char *buf, size_t size, const char *station, const char *cursor);
typedef void (*rpapi_show_cb)(void *ctx, const char *title, const char *url);
/* `*count` : émissions de la page ; `cursor` : page suivante, "" si c'était la dernière */
bool rpapi_shows_parse(const char *json, rpapi_show_cb cb, void *ctx, int *count, char *cursor, size_t cursor_size);

/* Recherche par mots. rpapi_fold ramène un texte à des minuscules sans accent, les mots séparés par
 * une espace (« L'Heure bleue » devient « l heure bleue »). rpapi_match dit si chaque mot de la
 * demande commence un mot du titre, tous deux déjà passés par rpapi_fold. */
void rpapi_fold(char *dst, size_t size, const char *src);
bool rpapi_match(const char *title, const char *query);

/* Copie `src` pour une ligne de liste : tabulations et retours deviennent des espaces, espaces en
 * trop retirés, coupure entre deux caractères UTF-8 si cela dépasse */
void rpapi_clean(char *dst, size_t size, const char *src);

/* Position du son dans un MP3 : taille de l'en-tête ID3v2 d'après ses 10 premiers octets (0 s'il
 * n'y en a pas), et débit en octets par seconde d'après un en-tête de trame (0 si invalide) */
uint32_t rpapi_id3_size(const uint8_t h[10]);
uint32_t rpapi_mp3_rate(const uint8_t h[4]);
