/* Radios en ligne favorites, radios en ligne des touches de présélection, et dernière radio en
 * ligne écoutée : gardées par la radio en mémoire permanente, comme les présélections DAB+ et les
 * émissions favorites, et non par le module (un module remplacé ou effacé ne les emporte pas).
 *
 * Chaque favorite porte un numéro qui ne change jamais : c'est lui que garde un réveil, pas la
 * place de la station dans la liste, qui bouge quand on en retire une autre.
 *
 * Code portable, commun à la carte et au simulateur. Appelé de la tâche UI seulement.
 */
#include <string.h>

#include "blob.h"
#include "webradio.h"

#ifndef RP_BIG
#define RP_BIG
#endif

#define FAVS_VER 1
#define LAST_VER 1
#define PRESETS_VER 1

/* Ces blocs sont écrits tels quels : leur forme ne doit pas bouger d'une version à l'autre */
_Static_assert(sizeof(webradio_t) == 270, "webradio_t : taille modifiée, les favoris enregistrés ne se reliraient plus");

typedef struct {
    uint16_t uid;               /* jamais 0 */
    uint16_t reserved;
    webradio_t st;
} fav_t;

/* Sur la carte, en mémoire externe (RP_BIG), qui n'est pas mise à zéro au démarrage : load() la
 * remplit en entier avant toute lecture */
static struct {
    uint8_t count;
    uint8_t reserved;
    uint16_t next_uid;
    fav_t items[WEBRADIO_FAVS_MAX];
} favs RP_BIG;
static webradio_t last RP_BIG;
static bool loaded, last_loaded;

/* Seules les stations présentes sont écrites, pas la table entière */
static size_t used_size(void)
{
    return sizeof favs - (size_t)(WEBRADIO_FAVS_MAX - favs.count) * sizeof favs.items[0];
}

static void save(void)
{
    blob_save(STORE_WEBFAVS, FAVS_VER, &favs, used_size());
}

static void terminate(webradio_t *st)
{
    st->name[sizeof st->name - 1] = st->url[sizeof st->url - 1] = st->country[sizeof st->country - 1] = 0;
    if (st->codec != 'A')
        st->codec = 'M';
}

static void load(void)
{
    if (loaded)
        return;
    loaded = true;
    memset(&favs, 0, sizeof favs);
    size_t n = blob_load_max(STORE_WEBFAVS, FAVS_VER, &favs, sizeof favs);
    if (favs.count > WEBRADIO_FAVS_MAX || n != used_size())
        memset(&favs, 0, sizeof favs);
    for (int i = 0; i < favs.count; i++) {
        terminate(&favs.items[i].st);
        /* un numéro nul ou en double ne désignerait rien de sûr pour un réveil */
        bool bad = !favs.items[i].uid || !favs.items[i].st.url[0] || !favs.items[i].st.name[0];
        for (int k = 0; k < i && !bad; k++)
            bad = favs.items[k].uid == favs.items[i].uid;
        if (bad) {
            memset(&favs, 0, sizeof favs);
            break;
        }
    }
}

static int find(const char *url)
{
    load();
    for (int i = 0; i < favs.count; i++)
        if (!strcmp(favs.items[i].st.url, url))
            return i;
    return -1;
}

/* Numéro libre : le suivant, en sautant 0 et ceux qui servent encore (après 65 535 ajouts) */
static uint16_t new_uid(void)
{
    for (;;) {
        uint16_t u = ++favs.next_uid;
        bool used = !u;
        for (int i = 0; i < favs.count && !used; i++)
            used = favs.items[i].uid == u;
        if (!used)
            return u;
    }
}

/* Copie sans couper un caractère UTF-8 en deux, et sans octets au hasard dans le bloc enregistré */
static void copy(char *dst, size_t size, const char *src)
{
    size_t n = strlen(src);
    if (n >= size) {
        n = size - 1;
        while (n && ((unsigned char)src[n] & 0xC0) == 0x80)
            n--;
    }
    memcpy(dst, src, n);
    memset(dst + n, 0, size - n);
}

static void station_copy(webradio_t *dst, const webradio_t *src)
{
    webradio_t st;
    memset(&st, 0, sizeof st);
    copy(st.name, sizeof st.name, src->name);
    copy(st.url, sizeof st.url, src->url);
    copy(st.country, sizeof st.country, src->country);
    st.codec = src->codec == 'A' ? 'A' : 'M';
    st.kbps = src->kbps;
    *dst = st;
}

int webradio_fav_count(void)
{
    load();
    return favs.count;
}

bool webradio_fav_get(int index, webradio_t *out, uint16_t *uid)
{
    load();
    if (index < 0 || index >= favs.count)
        return false;
    *out = favs.items[index].st;
    if (uid)
        *uid = favs.items[index].uid;
    return true;
}

bool webradio_fav_find(uint16_t uid, webradio_t *out)
{
    load();
    for (int i = 0; uid && i < favs.count; i++)
        if (favs.items[i].uid == uid) {
            *out = favs.items[i].st;
            return true;
        }
    return false;
}

uint16_t webradio_fav_uid(const char *url)
{
    int i = url[0] ? find(url) : -1;
    return i < 0 ? 0 : favs.items[i].uid;
}

bool webradio_fav_add(const webradio_t *st)
{
    if (!st->url[0] || strlen(st->url) >= WEBRADIO_URL_MAX || !st->name[0])
        return false;
    int i = find(st->url);
    if (i < 0) {
        if (favs.count >= WEBRADIO_FAVS_MAX)
            return false;
        i = favs.count;
        memset(&favs.items[i], 0, sizeof favs.items[i]);
        favs.items[i].uid = new_uid();
        favs.count++;
    }
    station_copy(&favs.items[i].st, st);
    save();
    return true;
}

void webradio_fav_remove(const char *url)
{
    int i = find(url);
    if (i < 0)
        return;
    favs.count--;
    memmove(&favs.items[i], &favs.items[i + 1], (size_t)(favs.count - i) * sizeof favs.items[0]);
    memset(&favs.items[favs.count], 0, sizeof favs.items[0]);
    save();
}

/* ---------------------------------------------------------------- dernière station écoutée */

static void last_load(void)
{
    if (last_loaded)
        return;
    last_loaded = true;
    memset(&last, 0, sizeof last);
    if (!blob_load(STORE_WEBLAST, LAST_VER, &last, sizeof last))
        memset(&last, 0, sizeof last);
    terminate(&last);
    if (!last.name[0] || !last.url[0])
        memset(&last, 0, sizeof last);
}

void webradio_set_last(const webradio_t *st)
{
    webradio_t next;
    last_load();
    memset(&next, 0, sizeof next);
    if (st && st->url[0] && st->name[0] && strlen(st->url) < WEBRADIO_URL_MAX)
        station_copy(&next, st);
    /* rien n'est écrit quand rien ne change : on rallume souvent la même station */
    if (!memcmp(&next, &last, sizeof last))
        return;
    last = next;
    blob_save(STORE_WEBLAST, LAST_VER, &last, sizeof last);
}

bool webradio_last(webradio_t *out)
{
    last_load();
    if (!last.url[0])
        return false;
    *out = last;
    return true;
}

/* ---------------------------------------------------------------- touches de présélection */

/* Les huit touches, écrites ensemble : une touche sans radio en ligne a une adresse vide */
static webradio_t presets[WEBRADIO_PRESETS_MAX] RP_BIG;
static bool presets_loaded;
static uint32_t presets_seq;

static void presets_load(void)
{
    if (presets_loaded)
        return;
    presets_loaded = true;
    memset(presets, 0, sizeof presets);
    if (!blob_load(STORE_WEBPRESETS, PRESETS_VER, presets, sizeof presets))
        memset(presets, 0, sizeof presets);
    for (int i = 0; i < WEBRADIO_PRESETS_MAX; i++) {
        terminate(&presets[i]);
        if (!presets[i].name[0] || !presets[i].url[0])
            memset(&presets[i], 0, sizeof presets[i]);
    }
}

bool webradio_preset_get(int n, webradio_t *out)
{
    presets_load();
    if (n < 0 || n >= WEBRADIO_PRESETS_MAX || !presets[n].url[0])
        return false;
    *out = presets[n];
    return true;
}

int webradio_preset_find(const char *url)
{
    presets_load();
    for (int i = 0; url[0] && i < WEBRADIO_PRESETS_MAX; i++)
        if (!strcmp(presets[i].url, url))
            return i;
    return -1;
}

bool webradio_preset_set(int n, const webradio_t *st)
{
    webradio_t next;
    presets_load();
    if (n < 0 || n >= WEBRADIO_PRESETS_MAX)
        return false;
    memset(&next, 0, sizeof next);
    if (st) {
        if (!st->url[0] || strlen(st->url) >= WEBRADIO_URL_MAX || !st->name[0])
            return false;
        station_copy(&next, st);
    }
    if (!memcmp(&next, &presets[n], sizeof next))
        return true;        /* rien ne change : rien n'est écrit */
    presets[n] = next;
    presets_seq++;
    blob_save(STORE_WEBPRESETS, PRESETS_VER, presets, sizeof presets);
    return true;
}

void webradio_preset_clear_all(void)
{
    presets_load();
    bool any = false;
    for (int i = 0; i < WEBRADIO_PRESETS_MAX; i++)
        any = any || presets[i].url[0];
    if (!any)
        return;
    memset(presets, 0, sizeof presets);
    presets_seq++;
    blob_save(STORE_WEBPRESETS, PRESETS_VER, presets, sizeof presets);
}

uint32_t webradio_preset_seq(void)
{
    return presets_seq;
}
