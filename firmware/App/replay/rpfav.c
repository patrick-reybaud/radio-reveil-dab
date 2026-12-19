/* Émissions favorites du replay : gardées par la radio en mémoire permanente, comme les
 * présélections, et non par le modem (un module remplacé ou effacé ne les emporte pas).
 *
 * Code portable, commun à la carte et au simulateur. Appelé de la tâche UI seulement.
 */
#include <string.h>

#include "blob.h"
#include "replay.h"

#ifndef RP_BIG
#define RP_BIG
#endif

#define FAVS_VER 1

/* Sur la carte, en mémoire externe (RP_BIG), qui n'est pas mise à zéro au démarrage : load() la
 * remplit en entier avant toute lecture */
static struct {
    uint8_t count;
    uint8_t reserved[3];
    replay_fav_t items[REPLAY_FAVS_MAX];
} favs RP_BIG;
static bool loaded;

/* Seules les émissions présentes sont écrites : quelques centaines d'octets, pas la table entière */
static size_t used_size(void)
{
    return sizeof favs - (size_t)(REPLAY_FAVS_MAX - favs.count) * sizeof favs.items[0];
}

static void save(void)
{
    blob_save(STORE_FAVS, FAVS_VER, &favs, used_size());
}

static void load(void)
{
    if (loaded)
        return;
    loaded = true;
    memset(&favs, 0, sizeof favs);
    size_t n = blob_load_max(STORE_FAVS, FAVS_VER, &favs, sizeof favs);
    if (favs.count > REPLAY_FAVS_MAX || n != used_size())
        memset(&favs, 0, sizeof favs);
    for (int i = 0; i < favs.count; i++) {
        replay_fav_t *f = &favs.items[i];
        f->title[sizeof f->title - 1] = f->station[sizeof f->station - 1] = f->url[sizeof f->url - 1] = 0;
    }
}

static int find(const char *url)
{
    load();
    for (int i = 0; i < favs.count; i++)
        if (!strcmp(favs.items[i].url, url))
            return i;
    return -1;
}

/* Copie sans couper un caractère UTF-8 en deux */
static void copy(char *dst, size_t size, const char *src)
{
    size_t n = strlen(src);
    if (n >= size) {
        n = size - 1;
        while (n && ((unsigned char)src[n] & 0xC0) == 0x80)
            n--;
    }
    memcpy(dst, src, n);
    memset(dst + n, 0, size - n);       /* pas d'octets au hasard dans le bloc enregistré */
}

int replay_fav_count(void)
{
    load();
    return favs.count;
}

bool replay_fav_get(int index, replay_fav_t *out)
{
    load();
    if (index < 0 || index >= favs.count)
        return false;
    *out = favs.items[index];
    return true;
}

bool replay_fav_is(const char *url)
{
    return url[0] && find(url) >= 0;
}

bool replay_fav_add(const char *title, const char *station, const char *url)
{
    if (!url[0] || strlen(url) >= REPLAY_URL_MAX || !title[0])
        return false;
    int i = find(url);
    if (i < 0) {
        if (favs.count >= REPLAY_FAVS_MAX)
            return false;
        i = favs.count++;
    }
    replay_fav_t *f = &favs.items[i];
    copy(f->title, sizeof f->title, title);
    copy(f->station, sizeof f->station, station);
    copy(f->url, sizeof f->url, url);
    save();
    return true;
}

void replay_fav_remove(const char *url)
{
    int i = find(url);
    if (i < 0)
        return;
    favs.count--;
    memmove(&favs.items[i], &favs.items[i + 1], (size_t)(favs.count - i) * sizeof favs.items[0]);
    memset(&favs.items[favs.count], 0, sizeof favs.items[0]);
    save();
}
