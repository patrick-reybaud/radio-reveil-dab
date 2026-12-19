/* Numéros de version « 0.9.0 » : comparaison, commune à la radio et au module (mise à jour par
 * GitHub, majauto.c et esp32/main/majnet.c). */
#ifndef MAJ_VERSION_H
#define MAJ_VERSION_H

#include <stdbool.h>
#include <stdint.h>

#define MAJ_VERSION_MAX 12      /* « 255.255.255 », zéro final compris */

/* Trois nombres de 0 à 255 séparés par des points, et rien d'autre : 0x00MMmmpp. 0 si ce n'en est
 * pas un (« 0.0.0 » ne désigne aucune version). */
static inline uint32_t maj_version(const char *s)
{
    uint32_t v = 0;
    for (int i = 0; i < 3; i++) {
        uint32_t n = 0;
        int digits = 0;
        for (; *s >= '0' && *s <= '9'; s++, digits++)
            n = n * 10u + (uint32_t)(*s - '0');
        if (!digits || digits > 3 || n > 255 || *s != (i < 2 ? '.' : 0))
            return 0;
        v = v << 8 | n;
        if (i < 2)
            s++;
    }
    return v;
}

/* `a` est-elle plus récente que `b` ? Non si l'une des deux est illisible. */
static inline bool maj_version_newer(const char *a, const char *b)
{
    uint32_t va = maj_version(a), vb = maj_version(b);
    return va && vb && va > vb;
}

#endif
