/* Profils des enceintes (firmware/App/storage/spkprof.c), face à un stockage tenu en mémoire.
 *   make -C tests/duo */
#include <stdio.h>
#include <string.h>

#include "blob.h"
#include "spkprof.h"

static int fails, checks;
#define CHECK(c) \
    do { \
        checks++; \
        if (!(c)) { \
            if (fails++ < 20) \
                printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); \
        } \
    } while (0)

/* --- stockage : un seul bloc, gardé ici */
static uint8_t kept[256];
static size_t kept_len;
static int writes;

size_t blob_load_max(store_key_t key, uint16_t ver, void *data, size_t max)
{
    (void)ver;
    if (key != STORE_SPKPROF || !kept_len || kept_len > max)
        return 0;
    memcpy(data, kept, kept_len);
    return kept_len;
}

bool blob_save(store_key_t key, uint16_t ver, const void *data, size_t len)
{
    (void)ver;
    if (key != STORE_SPKPROF || len > sizeof kept)
        return false;
    memcpy(kept, data, len);
    kept_len = len;
    writes++;
    return true;
}

/* comme duoctl.c : écrit si la table a changé */
static void flush(void)
{
    uint8_t blob[SPKPROF_BLOB_MAX];
    if (spkprof_dirty()) {
        size_t n = spkprof_blob(blob, sizeof blob);
        spkprof_write(blob, n);
    }
}

static void addr_n(int n, uint8_t a[6])
{
    for (int i = 0; i < 6; i++)
        a[i] = (uint8_t)(0x10 * n + i);
}

int main(void)
{
    uint8_t a[6], b[6];
    /* --- Adresses */
    CHECK(spkprof_addr("47:48:1A:BB:91:D2", a) && a[0] == 0x47 && a[2] == 0x1A && a[5] == 0xD2);
    CHECK(spkprof_addr("47:48:1a:bb:91:d2", b) && !memcmp(a, b, 6));      /* minuscules : la même */
    CHECK(!spkprof_addr("", a) && !spkprof_addr(NULL, a) && !spkprof_addr("47:48:1A:BB:91", a));
    CHECK(!spkprof_addr("47:48:1A:BB:91:D2:", a) && !spkprof_addr("47-48-1A-BB-91-D2", a) && !spkprof_addr("4G:48:1A:BB:91:D2", a));

    /* --- Poste neuf : rien */
    spkprof_init();
    addr_n(1, a);
    CHECK(spkprof_count() == 0 && !spkprof_find(a, false) && !spkprof_dirty());

    /* --- Un profil : gardé, relu après un redémarrage */
    spkprof_put(a, 71, 35, 0, true, 0);
    CHECK(spkprof_dirty() && spkprof_count() == 1);
    flush();
    CHECK(writes == 1 && !spkprof_dirty());
    spkprof_init();
    {
        const spkprof_t *p = spkprof_find(a, false);
        CHECK(p && p->delay == 71 && p->vol_local == 35 && p->vol_remote == 0 && p->measured == 1);
    }
    /* le même, redonné tel quel : rien à écrire */
    spkprof_put(a, 71, 35, 0, true, 0);
    CHECK(!spkprof_dirty());
    /* reliée de nouveau, elle était déjà la plus récente : rien à écrire non plus */
    CHECK(spkprof_find(a, true) && !spkprof_dirty());
    /* modifié à la main : écrit, et plus « mesuré » */
    spkprof_put(a, 80, 35, 12, false, 0);
    CHECK(spkprof_dirty());
    flush();
    spkprof_init();
    {
        const spkprof_t *p = spkprof_find(a, false);
        CHECK(p && p->delay == 80 && p->vol_remote == 12 && p->measured == 0);
    }
    /* volumes hors bornes : ramenés à -25 dB */
    spkprof_put(a, 80, 255, 251, false, 0);
    CHECK(spkprof_find(a, false)->vol_local == SPKPROF_VOL_MAX && spkprof_find(a, false)->vol_remote == SPKPROF_VOL_MAX);

    /* --- Huit enceintes, puis une neuvième : celle qui a servi il y a le plus longtemps laisse la place */
    kept_len = 0;
    spkprof_init();
    for (int n = 1; n <= 8; n++) {
        addr_n(n, a);
        spkprof_put(a, (uint8_t)(10 * n), (uint8_t)n, 0, false, 0);
    }
    CHECK(spkprof_count() == 8);
    addr_n(1, a);
    CHECK(spkprof_find(a, true));           /* la première ressert : c'est la deuxième la plus ancienne */
    flush();
    spkprof_init();                         /* l'ordre d'usage survit au redémarrage */
    addr_n(9, a);
    spkprof_put(a, 90, 9, 9, true, 0);
    CHECK(spkprof_count() == 8);
    addr_n(2, a);
    CHECK(!spkprof_find(a, false));
    for (int n = 1; n <= 9; n++) {
        if (n == 2)
            continue;
        addr_n(n, a);
        const spkprof_t *p = spkprof_find(a, false);
        CHECK(p && p->delay == 10 * n);
    }

    /* --- Des années d'usage : la marque d'usage fait le tour sans que l'ordre se perde */
    kept_len = 0;
    spkprof_init();
    for (int n = 1; n <= 8; n++) {
        addr_n(n, a);
        spkprof_put(a, 1, 0, 0, false, 0);
    }
    for (long k = 0; k < 200000; k++) {     /* deux enceintes servent tour à tour */
        addr_n(1 + (int)(k % 2) * 4, a);    /* la 1 et la 5 */
        spkprof_find(a, true);
    }
    for (int n = 9; n <= 14; n++) {         /* six nouvelles : elles chassent les 2, 3, 4, 6, 7, 8 */
        addr_n(n, a);
        spkprof_put(a, 2, 0, 0, false, 0);
    }
    addr_n(1, a);
    CHECK(spkprof_find(a, false) != NULL);
    addr_n(5, a);
    CHECK(spkprof_find(a, false) != NULL);
    for (int n = 2; n <= 8; n++) {
        if (n == 5)
            continue;
        addr_n(n, a);
        CHECK(!spkprof_find(a, false));
    }
    CHECK(spkprof_count() == 8);

    /* --- Bloc gardé abîmé ou d'une autre taille : table vide, rien ne déborde */
    memset(kept, 0xFF, sizeof kept);
    kept_len = 100;
    spkprof_init();
    CHECK(spkprof_count() == 0);
    kept_len = 37;
    spkprof_init();
    CHECK(spkprof_count() == 0);
    addr_n(3, a);
    spkprof_put(a, 5, 5, 5, false, 0);
    CHECK(spkprof_count() == 1 && spkprof_find(a, false)->delay == 5);

    /* --- Niveau du bip éclair (radio 0.19.0), gardé dans l'octet « mesuré » : l'un ne touche pas à l'autre, il
     * revient après une relecture, et un profil d'avant (0 ou 1) se lit « jamais réglé » */
    spkprof_put(a, 5, 5, 5, true, 61);
    CHECK(SPKPROF_MEASURED(spkprof_find(a, false)) && SPKPROF_BIP(spkprof_find(a, false)) == 61);
    spkprof_put(a, 5, 5, 5, false, 61);
    CHECK(!SPKPROF_MEASURED(spkprof_find(a, false)) && SPKPROF_BIP(spkprof_find(a, false)) == 61);
    spkprof_put(a, 5, 5, 5, true, 200);     /* borné */
    CHECK(SPKPROF_MEASURED(spkprof_find(a, false)) && SPKPROF_BIP(spkprof_find(a, false)) == SPKPROF_BIP_MAX);
    spkprof_put(a, 5, 5, 5, true, 61);
    {
        uint8_t blob[SPKPROF_BLOB_MAX];
        size_t n = spkprof_blob(blob, sizeof blob);
        spkprof_write(blob, n);
        spkprof_init();
        const spkprof_t *p = spkprof_find(a, false);
        CHECK(p && SPKPROF_MEASURED(p) && SPKPROF_BIP(p) == 61 && p->delay == 5);
    }
    addr_n(4, a);
    spkprof_put(a, 9, 0, 0, true, 0);
    CHECK(spkprof_find(a, false)->measured == 1 && SPKPROF_BIP(spkprof_find(a, false)) == 0);

    printf("profils des enceintes : %d contrôles, %d échec(s)\n", checks, fails);
    return fails != 0;
}
