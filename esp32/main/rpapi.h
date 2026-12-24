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
