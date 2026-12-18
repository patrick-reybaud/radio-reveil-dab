/* Open API de Radio France : demandes GraphQL et lecture des réponses.
 *
 * Code portable (cJSON seulement), essayé sur le poste par tests/replay avec de vraies réponses.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Une diffusion réécoutable */
typedef struct {
    int64_t start;          /* heure de diffusion, UTC */
    uint32_t duration;      /* secondes */
    const char *show;       /* émission, "" si inconnue */
    const char *title;
    const char *url;        /* MP3 */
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
 * Retourne false si la réponse n'est pas celle attendue. */
bool rpapi_day_parse(const char *json, int64_t start, int64_t end, rpapi_item_cb cb, void *ctx, rpapi_result_t *res);
bool rpapi_show_parse(const char *json, rpapi_item_cb cb, void *ctx, rpapi_result_t *res);

/* Copie `src` pour une ligne de liste : tabulations et retours deviennent des espaces, espaces en
 * trop retirés, coupure entre deux caractères UTF-8 si cela dépasse */
void rpapi_clean(char *dst, size_t size, const char *src);

/* Position du son dans un MP3 : taille de l'en-tête ID3v2 d'après ses 10 premiers octets (0 s'il
 * n'y en a pas), et débit en octets par seconde d'après un en-tête de trame (0 si invalide) */
uint32_t rpapi_id3_size(const uint8_t h[10]);
uint32_t rpapi_mp3_rate(const uint8_t h[4]);
