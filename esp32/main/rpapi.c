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

static int64_t num(const cJSON *o, const char *key)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    if (cJSON_IsNumber(v))
        return (int64_t)v->valuedouble;
    if (cJSON_IsString(v) && v->valuestring)   /* published_date arrive en texte */
        return strtoll(v->valuestring, NULL, 10);
    return 0;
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
    cJSON *root = cJSON_Parse(json);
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
    cJSON *root = cJSON_Parse(json);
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
    cJSON *root = cJSON_Parse(json);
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
