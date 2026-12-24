#include "rpapi.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"

static bool station_ok(const char *s)
{
    if (!*s || strlen(s) > 40)
        return false;
    for (; *s; s++)
        if (!((*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '_'))
            return false;
    return true;
}

/* Texte placé entre guillemets dans la demande, sans rien à échapper */
static bool plain(const char *s)
{
    for (; *s; s++)
        if ((unsigned char)*s <= ' ' || *s == '"' || *s == '\\' || (unsigned char)*s > 126)
            return false;
    return true;
}

bool rpapi_day_query(char *buf, size_t size, const char *station, int64_t start, int64_t end)
{
    if (!station_ok(station))
        return false;
    int n = snprintf(buf, size,
                     "{\"query\":\"{ grid(start: %" PRId64 ", end: %" PRId64 ", station: %s) { ... on DiffusionStep { start end "
                     "diffusion { title url show { title url } podcastEpisode { url duration } } } } }\"}",
                     start, end, station);
    return n > 0 && (size_t)n < size;
}

bool rpapi_show_query(char *buf, size_t size, const char *show_url, const char *cursor)
{
    if (!*show_url || !plain(show_url) || !plain(cursor))
        return false;
    int n = snprintf(buf, size,
                     "{\"query\":\"{ diffusionsOfShowByUrl(url: \\\"%s\\\", first: %d%s%s%s) { edges { cursor node { title url "
                     "published_date podcastEpisode { url duration } } } } }\"}",
                     show_url, RPAPI_PAGE, *cursor ? ", after: \\\"" : "", cursor, *cursor ? "\\\"" : "");
    return n > 0 && (size_t)n < size;
}

static const char *str(const cJSON *o, const char *key)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsString(v) && v->valuestring ? v->valuestring : "";
}

/* Une heure ou une durée, en secondes : un entier de [0, 2^32[, sinon 0. Un nombre démesuré dans
 * une réponse ne doit ni déborder à la conversion, ni fausser les calculs qui suivent. */
static int64_t whole(double d)
{
    return d >= 0 && d < 4294967296.0 ? (int64_t)d : 0;
}

static int64_t num(const cJSON *o, const char *key)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    if (cJSON_IsNumber(v))
        return whole(v->valuedouble);
    if (cJSON_IsString(v) && v->valuestring)   /* published_date arrive en texte */
        return whole(strtod(v->valuestring, NULL));
    return 0;
}

/* Lit une réponse, après avoir regardé sa forme. cJSON descend d'un niveau de pile par crochet
 * ouvert et en accepte mille : cent suffiraient à faire déborder la pile de la tâche des listes.
 * Et il garde une cinquantaine d'octets par valeur : une réponse faite de milliers de valeurs
 * minuscules prendrait la mémoire de l'écoute en cours. Les vraies réponses s'emboîtent sur six
 * niveaux et comptent 3 000 valeurs pour 50 Ko. */
#define JSON_DEPTH 32
#define JSON_VALUES 12000
static cJSON *parse(const char *json)
{
    int depth = 0, values = 0;
    bool text = false;
    for (const char *p = json; *p; p++) {
        if (text) {
            if (*p == '\\' && p[1])
                p++;
            else if (*p == '"')
                text = false;
        } else if (*p == '"') {
            text = true;
        } else if (*p == '[' || *p == '{') {
            values++;
            if (++depth > JSON_DEPTH)
                return NULL;
        } else if (*p == ']' || *p == '}') {
            depth--;
        } else if (*p == ',') {
            values++;
        }
        if (values > JSON_VALUES)
            return NULL;
    }
    return cJSON_Parse(json);
}

/* Remplit l'élément à partir d'une diffusion ; false si elle n'a rien à réécouter : ni fichier
 * donné par l'API, ni (si `pages`) page où le chercher */
static bool from_diffusion(const cJSON *d, bool pages, rpapi_item_t *it)
{
    const cJSON *ep = cJSON_GetObjectItemCaseSensitive(d, "podcastEpisode");
    const cJSON *show = cJSON_GetObjectItemCaseSensitive(d, "show");
    it->url = str(ep, "url");
    it->page = it->url[0] ? "" : str(d, "url");
    int64_t dur = num(ep, "duration");
    if (dur > 0 && dur < 48 * 3600)
        it->duration = (uint32_t)dur;
    it->title = str(d, "title");
    it->show = str(show, "title");
    it->show_url = str(show, "url");
    /* une page est une adresse du site, que le modem ira lire : rien d'autre n'est accepté */
    if (strncmp(it->page, "https://", 8) || !plain(it->page))
        it->page = "";
    return it->url[0] || (pages && it->page[0]);
}

bool rpapi_day_parse(const char *json, int64_t start, int64_t end, bool pages, rpapi_item_cb cb, void *ctx, rpapi_result_t *res)
{
    memset(res, 0, sizeof *res);
    cJSON *root = parse(json);
    const cJSON *grid = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(root, "data"), "grid");
    bool ok = cJSON_IsArray(grid);
    const cJSON *step;
    if (ok) {
        cJSON_ArrayForEach(step, grid) {
            const cJSON *d = cJSON_GetObjectItemCaseSensitive(step, "diffusion");
            rpapi_item_t it = {.start = num(step, "start")};
            if (!cJSON_IsObject(d) || it.start < start || it.start >= end)
                continue;
            /* durée d'après la grille, pour les diffusions dont l'API ne donne pas le fichier */
            int64_t len = num(step, "end") - it.start;
            if (len > 0 && len < 48 * 3600)
                it.duration = (uint32_t)len;
            if (from_diffusion(d, pages, &it)) {
                res->items++;
                cb(ctx, &it);
            } else {
                res->hidden++;
            }
        }
    }
    cJSON_Delete(root);
    return ok;
}

bool rpapi_show_parse(const char *json, bool pages, rpapi_item_cb cb, void *ctx, rpapi_result_t *res)
{
    memset(res, 0, sizeof *res);
    cJSON *root = parse(json);
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(root, "data"), "diffusionsOfShowByUrl");
    const cJSON *edges = cJSON_GetObjectItemCaseSensitive(list, "edges"), *e;
    bool ok = cJSON_IsArray(edges);
    int n = 0;
    if (ok) {
        cJSON_ArrayForEach(e, edges) {
            n++;
            const char *c = str(e, "cursor");
            snprintf(res->cursor, sizeof res->cursor, "%s", strlen(c) < sizeof res->cursor && plain(c) ? c : "");
            const cJSON *d = cJSON_GetObjectItemCaseSensitive(e, "node");
            rpapi_item_t it = {.start = num(d, "published_date")};
            if (cJSON_IsObject(d) && from_diffusion(d, pages, &it)) {
                res->items++;
                cb(ctx, &it);
            } else {
                res->hidden++;
            }
        }
    }
    if (n < RPAPI_PAGE)
        res->cursor[0] = 0;      /* page incomplète : c'était la dernière */
    cJSON_Delete(root);
    return ok;
}

/* ---------------------------------------------------------------- les deux listes réunies */

void rpapi_rows_add(void *ctx, const rpapi_item_t *it)
{
    rpapi_rows_t *l = ctx;
    const char *url = it->url[0] ? it->url : it->page;
    if (l->n >= RPAPI_ROWS || strlen(url) >= sizeof l->rows[0].url) {
        l->dropped++;
        return;
    }
    rpapi_row_t *r = &l->rows[l->n++];
    r->start = it->start;
    r->duration = it->duration;
    r->page = !it->url[0];
    strcpy(r->url, url);
    rpapi_clean(r->title, sizeof r->title, it->title);
    l->mp3 += it->url[0] != 0;
}

int rpapi_rows_merge(rpapi_rows_t *site, const rpapi_rows_t *api)
{
    bool used[RPAPI_ROWS] = {false};     /* une diffusion de l'API ne sert qu'un épisode du site */
    int playable = 0;
    for (int i = 0; i < site->n; i++) {
        rpapi_row_t *s = &site->rows[i];
        for (int k = 0; api && s->start > 0 && k < api->n && k < RPAPI_ROWS; k++) {
            const rpapi_row_t *a = &api->rows[k];
            if (used[k] || a->start != s->start || !a->url[0] || (a->page && s->url[0]))
                continue;
            used[k] = true;
            strcpy(s->url, a->url);
            s->page = a->page;
            if (!s->duration)
                s->duration = a->duration;
            break;
        }
        playable += s->url[0] != 0;
    }
    return playable;
}

const rpapi_rows_t *rpapi_rows_pick(rpapi_rows_t *site, const rpapi_result_t *rs, const rpapi_rows_t *api,
                                    const rpapi_result_t *ra, rpapi_result_t *res)
{
    memset(res, 0, sizeof *res);
    if (site) {
        int own = 0;
        for (int i = 0; i < site->n; i++)
            own += site->rows[i].url[0] != 0;
        int playable = rpapi_rows_merge(site, api), filled = playable - own;
        /* L'émission vit-elle sur l'API ? Oui si sa liste est la plus fournie, si elle est surtout
         * en MP3, ou si plus d'un épisode sur cinq n'a de fichier que par elle : la suite de la
         * liste du site, lue seule, les perdrait. */
        bool by_api = api && (api->n > playable || api->mp3 * 2 > site->n || filled * 4 > own);
        if (!by_api) {
            int hidden = rs->items + rs->hidden - playable - rpapi_rows_parts(site);
            res->items = playable;
            res->hidden = hidden > 0 ? hidden : 0;
            snprintf(res->cursor, sizeof res->cursor, "%s", rs->cursor);
            return site;
        }
    }
    if (!api)
        return NULL;
    res->items = api->n;
    res->hidden = ra->hidden + api->dropped;
    snprintf(res->cursor, sizeof res->cursor, "%s", ra->cursor);
    return api;
}

#define PART_SLACK 120           /* secondes de jeu sur le début et la fin d'un morceau */

int rpapi_rows_parts(const rpapi_rows_t *l)
{
    int parts = 0;
    for (int i = 0; i < l->n; i++) {
        const rpapi_row_t *g = &l->rows[i];
        if (g->url[0] || !g->duration)
            continue;
        for (int k = 0; k < l->n; k++) {
            const rpapi_row_t *w = &l->rows[k];
            if (w->url[0] && w->duration > g->duration && g->start >= w->start - PART_SLACK &&
                g->start + g->duration <= w->start + w->duration + PART_SLACK) {
                parts++;
                break;
            }
        }
    }
    return parts;
}

/* ---------------------------------------------------------------- liste d'épisodes du site */

#define SITE_HOST "https://www.radiofrance.fr"
#define SITE_PAGES 9999          /* bien au-delà de la plus longue liste : 181 pages pour Affaires sensibles */
#define SITE_ITEMS 100           /* épisodes lus dans une page */

unsigned rpapi_site_page(const char *cursor)
{
    if (!*cursor)
        return 1;
    if (cursor[0] != '#' || cursor[1] < '1' || cursor[1] > '9')
        return 0;
    char *end;
    unsigned long n = strtoul(cursor + 1, &end, 10);
    return *end || n < 2 || n > SITE_PAGES ? 0 : (unsigned)n;
}

bool rpapi_site_url(char *buf, size_t size, const char *show_url, unsigned page)
{
    if (strncmp(show_url, "https://", 8) || !page || page > SITE_PAGES)
        return false;
    const char *p = strchr(show_url + 8, '/');   /* le chemin, après le nom du serveur */
    if (!p || !plain(p) || !strstr(p, "/podcasts/") || strpbrk(p, "?#%"))
        return false;
    size_t len = strlen(p);
    while (len > 1 && p[len - 1] == '/')
        len--;
    /* la première page se demande sans numéro : avec « ?p=1 » le site renvoie ailleurs */
    int n = page > 1 ? snprintf(buf, size, SITE_HOST "%.*s/__data.json?p=%u", (int)len, p, page)
                     : snprintf(buf, size, SITE_HOST "%.*s/__data.json", (int)len, p);
    return n > 0 && (size_t)n < size;
}

/* Le site range ses données à plat (format « devalue » de SvelteKit) : un seul tableau, où chaque
 * objet donne, pour chacun de ses noms, le rang de la valeur dans ce même tableau. Un rang négatif
 * veut dire « rien ». */
typedef struct {
    const cJSON **v;
    int n;
} flat_t;

static const cJSON *flat_at(const flat_t *f, const cJSON *rank)
{
    if (!cJSON_IsNumber(rank) || rank->valuedouble < 0 || rank->valuedouble >= f->n)
        return NULL;
    return f->v[(int)rank->valuedouble];
}

static const cJSON *flat_get(const flat_t *f, const cJSON *obj, const char *key)
{
    return cJSON_IsObject(obj) ? flat_at(f, cJSON_GetObjectItemCaseSensitive(obj, key)) : NULL;
}

static const char *flat_str(const flat_t *f, const cJSON *obj, const char *key)
{
    const cJSON *v = flat_get(f, obj, key);
    return cJSON_IsString(v) && v->valuestring ? v->valuestring : "";
}

static int64_t flat_num(const flat_t *f, const cJSON *obj, const char *key)
{
    const cJSON *v = flat_get(f, obj, key);
    return cJSON_IsNumber(v) ? whole(v->valuedouble) : 0;
}

bool rpapi_site_parse(const char *json, unsigned page, bool gaps, rpapi_item_cb cb, void *ctx, rpapi_result_t *res)
{
    memset(res, 0, sizeof *res);
    cJSON *root = parse(json);
    const cJSON *nodes = cJSON_GetObjectItemCaseSensitive(root, "nodes"), *node;
    bool ok = false;
    /* la réponse porte plusieurs tableaux (l'habillage du site, puis la page) : la liste est dans
     * celui dont le premier élément a un « content » avec des « expressions » */
    cJSON_ArrayForEach(node, nodes) {
        const cJSON *data = cJSON_GetObjectItemCaseSensitive(node, "data"), *e;
        int n = cJSON_IsArray(data) ? cJSON_GetArraySize(data) : 0;
        if (ok || n < 1)
            continue;
        flat_t f = {.v = cJSON_malloc((size_t)n * sizeof *f.v)};
        if (!f.v)
            break;
        cJSON_ArrayForEach(e, data)
            if (f.n < n)
                f.v[f.n++] = e;
        const cJSON *ex = flat_get(&f, flat_get(&f, f.v[0], "content"), "expressions");
        const cJSON *items = flat_get(&f, ex, "items"), *rank;
        if (cJSON_IsArray(items)) {
            int seen = 0;
            ok = true;
            cJSON_ArrayForEach(rank, items) {
                if (seen >= SITE_ITEMS)
                    break;       /* une page en a vingt */
                const cJSON *it = flat_at(&f, rank), *props = flat_get(&f, it, "titleProps");
                const cJSON *sound = flat_get(&f, it, "manifestation");
                const char *href = flat_str(&f, props, "href"), *title = flat_str(&f, props, "title");
                char url[RPAPI_SITE_URL];
                int64_t dur = flat_num(&f, cJSON_IsObject(sound) ? sound : it, "duration");
                seen++;
                /* la page de l'épisode est une adresse du site, que le modem ira lire : un chemin
                 * simple, rien d'autre ; sans son ou sans page, il n'y a rien à écouter ici */
                int len = snprintf(url, sizeof url, SITE_HOST "%s", href);
                bool has_page = href[0] == '/' && href[1] != '/' && plain(href) && len < (int)sizeof url;
                if (!has_page)
                    res->hidden++;
                if (!cJSON_IsObject(sound) || !title[0] || (!has_page && !gaps)) {
                    res->hidden += has_page;
                    continue;
                }
                rpapi_item_t out = {.start = flat_num(&f, it, "startDate"), .show = "", .title = title, .url = "",
                                    .page = has_page ? url : "", .show_url = ""};
                if (dur > 0 && dur < 48 * 3600)
                    out.duration = (uint32_t)dur;
                res->items += has_page;
                cb(ctx, &out);
            }
            /* « next » dit qu'une page suit ; son contenu (un rang dans la liste) ne sert pas */
            const cJSON *next = flat_get(&f, ex, "next");
            if (seen && cJSON_IsString(next) && next->valuestring[0] && page >= 1 && page < SITE_PAGES)
                snprintf(res->cursor, sizeof res->cursor, "#%u", page + 1);
        }
        cJSON_free(f.v);
    }
    cJSON_Delete(root);
    return ok;
}

bool rpapi_shows_query(char *buf, size_t size, const char *station, const char *cursor)
{
    if (!station_ok(station) || !plain(cursor))
        return false;
    int n = snprintf(buf, size, "{\"query\":\"{ shows(station: %s, first: %d%s%s%s) { edges { cursor node { title url } } } }\"}",
                     station, RPAPI_SHOWS, *cursor ? ", after: \\\"" : "", cursor, *cursor ? "\\\"" : "");
    return n > 0 && (size_t)n < size;
}

bool rpapi_shows_parse(const char *json, rpapi_show_cb cb, void *ctx, int *count, char *cursor, size_t cursor_size)
{
    *count = 0;
    cursor[0] = 0;
    cJSON *root = parse(json);
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(root, "data"), "shows");
    const cJSON *edges = cJSON_GetObjectItemCaseSensitive(list, "edges"), *e;
    bool ok = cJSON_IsArray(edges);
    if (ok) {
        cJSON_ArrayForEach(e, edges) {
            (*count)++;
            const char *c = str(e, "cursor");
            snprintf(cursor, cursor_size, "%s", strlen(c) < cursor_size && plain(c) ? c : "");
            const cJSON *node = cJSON_GetObjectItemCaseSensitive(e, "node");
            const char *title = str(node, "title"), *url = str(node, "url");
            if (title[0] && url[0])
                cb(ctx, title, url);
        }
    }
    if (*count < RPAPI_SHOWS)
        cursor[0] = 0;           /* page incomplète : c'était la dernière */
    cJSON_Delete(root);
    return ok;
}

/* Lettres de base des caractères U+00C0 à U+00FF et U+0100 à U+017F. Æ, ß et Œ donnent deux lettres. */
static const char latin1[] = "aaaaaaaceeeeiiiidnooooo ouuuuyts" "aaaaaaaceeeeiiiidnooooo ouuuuyty";
static const char latin_a[] = "aaaaaa" "cccccccc" "dddd" "eeeeeeeeee" "gggggggg" "hhhh" "iiiiiiiiii" "ii" "jj" "kkk"
                              "llllllllll" "nnnnnnnnn" "oooooo" "oo" "rrrrrr" "ssssssss" "tttttt" "uuuuuuuuuuuu" "ww"
                              "yyy" "zzzzzz" "s";

void rpapi_fold(char *dst, size_t size, const char *src)
{
    size_t n = 0;
    if (!size)
        return;
    while (*src) {
        unsigned char c = (unsigned char)*src;
        size_t len = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        for (size_t i = 1; i < len; i++)
            if (((unsigned char)src[i] & 0xC0) != 0x80)
                len = i;            /* séquence tronquée */
        char a = ' ', b = 0;
        if (len == 1) {
            if (c >= 'A' && c <= 'Z')
                a = (char)(c + 32);
            else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
                a = (char)c;
        } else if (len == 2) {
            unsigned cp = (unsigned)(c & 0x1F) << 6 | ((unsigned char)src[1] & 0x3F);
            if (cp >= 0xC0 && cp <= 0xFF) {
                a = latin1[cp - 0xC0];
                b = cp == 0xC6 || cp == 0xE6 ? 'e' : cp == 0xDF ? 's' : 0;
            } else if (cp >= 0x100 && cp <= 0x17F) {
                a = latin_a[cp - 0x100];
                b = cp == 0x152 || cp == 0x153 ? 'e' : 0;
            }
        }
        src += len;
        if (a == ' ') {              /* tout le reste sépare les mots */
            if (n && dst[n - 1] != ' ' && n + 1 < size)
                dst[n++] = ' ';
            continue;
        }
        if (n + 1 < size)
            dst[n++] = a;
        if (b && n + 1 < size)
            dst[n++] = b;
    }
    while (n && dst[n - 1] == ' ')
        n--;
    dst[n] = 0;
}

bool rpapi_match(const char *title, const char *query)
{
    bool any = false;
    while (*query) {
        size_t len = strcspn(query, " ");
        bool found = false;
        for (const char *t = title; *t && !found;) {
            found = !strncmp(t, query, len);
            t += strcspn(t, " ");
            t += *t == ' ';
        }
        if (!found)
            return false;
        any = true;
        query += len;
        query += *query == ' ';
    }
    return any;
}

void rpapi_clean(char *dst, size_t size, const char *src)
{
    size_t n = 0;
    while (*src) {
        unsigned char c = (unsigned char)*src;
        size_t len = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        for (size_t i = 1; i < len; i++)
            if (((unsigned char)src[i] & 0xC0) != 0x80)
                len = i;            /* séquence tronquée */
        if (c <= ' ' || c == 127 || (c == 0xC2 && (unsigned char)src[1] == 0xA0)) {
            src += len;
            if (n && dst[n - 1] != ' ' && n + 1 < size)
                dst[n++] = ' ';
            continue;
        }
        if (n + len >= size)
            break;
        memcpy(dst + n, src, len);
        n += len;
        src += len;
    }
    while (n && dst[n - 1] == ' ')
        n--;
    dst[n] = 0;
}

uint32_t rpapi_id3_size(const uint8_t h[10])
{
    if (memcmp(h, "ID3", 3) || ((h[6] | h[7] | h[8] | h[9]) & 0x80))
        return 0;
    uint32_t n = (uint32_t)h[6] << 21 | (uint32_t)h[7] << 14 | (uint32_t)h[8] << 7 | h[9];
    return n + (h[5] & 0x10 ? 20u : 10u);    /* avec pied de page : 10 octets de plus */
}

uint32_t rpapi_mp3_rate(const uint8_t h[4])
{
    static const uint16_t v1[16] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0};
    static const uint16_t v2[16] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0};
    if (h[0] != 0xFF || (h[1] & 0xE6) != 0xE2)   /* synchro, couche III */
        return 0;
    int version = h[1] >> 3 & 3;
    if (version == 1)
        return 0;
    return (version == 3 ? v1 : v2)[h[2] >> 4] * 125u;
}

/* ---------------------------------------------------------------- page d'une diffusion */

rpapi_media_t rpapi_media_kind(const char *url)
{
    size_t n = strcspn(url, "?#");
    if (n < 5 || strncmp(url, "https://", 8))
        return RPAPI_MEDIA_NONE;
    if (!strncmp(url + n - 4, ".mp3", 4))
        return RPAPI_MEDIA_MP3;
    if (!strncmp(url + n - 4, ".m4a", 4))      /* pas les « .mp4 » : ce sont des vidéos */
        return RPAPI_MEDIA_M4A;
    return RPAPI_MEDIA_NONE;
}

void rpapi_scan_init(rpapi_scan_t *s)
{
    memset(s, 0, sizeof *s);
}

/* États : recherche du nom, puis « : », puis le guillemet ouvrant, puis l'adresse jusqu'au guillemet
 * fermant, avec ses échappements JSON (« \/ », « \u0026 ») */
enum { SCAN_NAME, SCAN_COLON, SCAN_QUOTE, SCAN_URL, SCAN_ESC, SCAN_HEX };

/* Ajoute un caractère à l'adresse. Trop longue, ou portant autre chose que des caractères
 * d'adresse : elle sera écartée (len au-delà du tampon). */
static void scan_put(rpapi_scan_t *s, char c)
{
    if ((unsigned char)c <= ' ' || (unsigned char)c >= 127 || s->len >= RPAPI_MEDIA_MAX - 1)
        s->len = RPAPI_MEDIA_MAX;
    else
        s->url[s->len++] = c;
}

rpapi_media_t rpapi_scan(rpapi_scan_t *s, const char *data, size_t n)
{
    static const char name[] = "\"contentUrl\"";
    const uint8_t name_len = sizeof name - 1;
    for (size_t i = 0; i < n; i++) {
        char c = data[i];
        switch (s->state) {
        case SCAN_NAME:
            /* le nom ne se recouvre lui-même que par son guillemet : un échec repart de là */
            if (c == name[s->matched])
                s->matched++;
            else
                s->matched = c == '"';
            if (s->matched == name_len) {
                s->matched = 0;
                s->state = SCAN_COLON;
            }
            break;
        case SCAN_COLON:
        case SCAN_QUOTE:
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
                break;
            if (c == (s->state == SCAN_COLON ? ':' : '"')) {
                s->state++;
                s->len = 0;
            } else {
                s->state = SCAN_NAME;
                s->matched = c == '"';
            }
            break;
        case SCAN_URL:
            if (c == '\\') {
                s->state = SCAN_ESC;
            } else if (c == '"') {
                s->url[s->len < RPAPI_MEDIA_MAX ? s->len : 0] = 0;
                s->state = SCAN_NAME;
                rpapi_media_t kind = rpapi_media_kind(s->url);
                if (kind != RPAPI_MEDIA_NONE)
                    return kind;
            } else {
                scan_put(s, c);
            }
            break;
        case SCAN_ESC:
            if (c == 'u') {
                s->state = SCAN_HEX;
                s->matched = 0;         /* compte les quatre chiffres */
                s->hex = 0;
            } else {
                scan_put(s, c);         /* « \/ », « \\ » */
                s->state = SCAN_URL;
            }
            break;
        case SCAN_HEX: {
            int v = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1;
            /* un caractère d'adresse tient dans les deux derniers chiffres ; les deux premiers
             * doivent être nuls, sinon ce n'en est pas un */
            if (v < 0 || (s->matched < 2 && v))
                s->len = RPAPI_MEDIA_MAX;
            else
                s->hex = (uint8_t)(s->hex << 4 | v);
            if (++s->matched == 4) {
                scan_put(s, (char)s->hex);
                s->matched = 0;
                s->state = SCAN_URL;
            }
            break;
        }
        }
    }
    return RPAPI_MEDIA_NONE;
}
