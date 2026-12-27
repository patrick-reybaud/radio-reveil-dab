#include "spkprof.h"

#include <string.h>

#include "blob.h"

#define VER 1

static struct {
    uint16_t next;              /* prochaine marque d'usage */
    uint8_t n, pad;
    spkprof_t e[SPKPROF_MAX];
} tab;
_Static_assert(sizeof(spkprof_t) == 12 && sizeof tab <= SPKPROF_BLOB_MAX, "profils d'enceinte : taille du bloc");
static bool dirty;

static int hex(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

bool spkprof_addr(const char *text, uint8_t out[6])
{
    if (!text || strlen(text) != 17)
        return false;
    for (int i = 0; i < 6; i++) {
        int h = hex(text[3 * i]), l = hex(text[3 * i + 1]);
        if (h < 0 || l < 0 || (i < 5 && text[3 * i + 2] != ':'))
            return false;
        out[i] = (uint8_t)(h << 4 | l);
    }
    return true;
}

static void sanitize(void)
{
    if (tab.n > SPKPROF_MAX)
        tab.n = 0;              /* bloc abîmé malgré son CRC : on repart de rien */
    for (int i = 0; i < tab.n; i++) {
        spkprof_t *p = &tab.e[i];
        if (p->vol_local > SPKPROF_VOL_MAX)
            p->vol_local = SPKPROF_VOL_MAX;
        if (p->vol_remote > SPKPROF_VOL_MAX)
            p->vol_remote = SPKPROF_VOL_MAX;
        if (p->delay > 201)     /* au-delà de 1000 ms (duo.h) */
            p->delay = 0;
    }
}

void spkprof_init(void)
{
    memset(&tab, 0, sizeof tab);
    dirty = false;
    size_t got = blob_load_max(STORE_SPKPROF, VER, &tab, sizeof tab);
    if (got != sizeof tab)
        memset(&tab, 0, sizeof tab);
    sanitize();
    if (!tab.next)
        tab.next = 1;           /* 0 : jamais servi */
}

/* La marque d'usage tient sur 16 bits : avant qu'elle fasse le tour, les marques sont renumérotées
 * dans leur ordre */
static uint16_t stamp(void)
{
    if (tab.next == 0xFFFFu) {
        for (uint16_t rank = 1; rank <= tab.n; rank++) {
            int best = -1;
            for (int i = 0; i < tab.n; i++)
                if (tab.e[i].stamp >= rank && (best < 0 || tab.e[i].stamp < tab.e[best].stamp))
                    best = i;
            tab.e[best].stamp = rank;
        }
        tab.next = (uint16_t)(tab.n + 1);
    }
    return tab.next++;
}

static spkprof_t *find(const uint8_t addr[6])
{
    for (int i = 0; i < tab.n; i++)
        if (!memcmp(tab.e[i].addr, addr, 6))
            return &tab.e[i];
    return NULL;
}

const spkprof_t *spkprof_find(const uint8_t addr[6], bool use)
{
    spkprof_t *p = find(addr);
    /* elle sert : la plus récente. Rien à écrire si elle l'était déjà. */
    if (p && use && p->stamp != (uint16_t)(tab.next - 1)) {
        p->stamp = stamp();
        dirty = true;
    }
    return p;
}

void spkprof_put(const uint8_t addr[6], uint8_t delay, uint8_t vol_local, uint8_t vol_remote, bool measured, uint8_t bip)
{
    spkprof_t *p = find(addr);
    if (!p) {
        if (tab.n < SPKPROF_MAX) {
            p = &tab.e[tab.n++];
        } else {
            p = &tab.e[0];      /* plus de place : celle qui a servi il y a le plus longtemps */
            for (int i = 1; i < tab.n; i++)
                if (tab.e[i].stamp < p->stamp)
                    p = &tab.e[i];
        }
        memset(p, 0, sizeof *p);
        memcpy(p->addr, addr, 6);
    }
    spkprof_t was = *p;
    p->delay = delay;
    p->vol_local = vol_local > SPKPROF_VOL_MAX ? SPKPROF_VOL_MAX : vol_local;
    p->vol_remote = vol_remote > SPKPROF_VOL_MAX ? SPKPROF_VOL_MAX : vol_remote;
    p->measured = (uint8_t)((bip > SPKPROF_BIP_MAX ? SPKPROF_BIP_MAX : bip) << 1 | (measured ? 1u : 0u));
    if (!p->stamp || p->stamp != (uint16_t)(tab.next - 1))
        p->stamp = stamp();
    if (memcmp(&was, p, sizeof was))
        dirty = true;
}

int spkprof_count(void)
{
    return tab.n;
}

bool spkprof_dirty(void)
{
    return dirty;
}

size_t spkprof_blob(void *out, size_t max)
{
    if (max < sizeof tab)
        return 0;
    memcpy(out, &tab, sizeof tab);
    dirty = false;
    return sizeof tab;
}

void spkprof_write(const void *blob, size_t len)
{
    blob_save(STORE_SPKPROF, VER, blob, len);
}
