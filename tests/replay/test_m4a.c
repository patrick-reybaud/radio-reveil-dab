/* Essai sur le poste de la lecture d'un fichier M4A (esp32/main/m4a.c), telle que le modem la fait :
 * trouver la boîte `moov` par les en-têtes de premier niveau, la lire en entier, en tirer les tables,
 * puis envoyer chaque trame AAC précédée de son en-tête ADTS.
 *
 *   test_m4a <fichier.m4a> <référence.aac> [...]     référence : ffmpeg -i f.m4a -c copy -f adts ref.aac
 *
 * Le flux produit doit être celui de ffmpeg, octet pour octet. Un fichier coupé avant sa fin (début
 * d'une vraie émission) est comparé sur ce qu'il contient. Puis le `moov` est abîmé de mille façons :
 * la lecture doit le refuser ou rendre des tables qui restent dans le fichier, sans jamais déborder.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "m4a.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { if (fails++ < 12) printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); } } while (0)

static uint8_t *slurp(const char *f, size_t *n)
{
    FILE *h = fopen(f, "rb");
    if (!h) {
        printf("fichier absent : %s\n", f);
        exit(2);
    }
    fseek(h, 0, SEEK_END);
    *n = (size_t)ftell(h);
    rewind(h);
    uint8_t *b = malloc(*n + 16);
    if (fread(b, 1, *n, h) != *n)
        exit(2);
    memset(b + *n, 0, 16);
    fclose(h);
    return b;
}

/* Cherche le `moov` comme le modem : une lecture de 16 octets par boîte de premier niveau */
static bool find_moov(const uint8_t *file, size_t n, uint64_t *at, uint64_t *size)
{
    uint64_t off = 0;
    for (int i = 0; i < 16 && off + 16 <= n; i++) {
        uint32_t type;
        if (!m4a_box(file + off, size, &type))
            return false;
        if (!*size)
            *size = n - off;
        if (type == M4A_TYPE('m', 'o', 'o', 'v')) {
            *at = off;
            return off + *size <= n;
        }
        off += *size;
    }
    return false;
}

static void one_file(const char *path, const char *ref_path)
{
    size_t n, rn;
    uint8_t *file = slurp(path, &n), *ref = slurp(ref_path, &rn);
    uint64_t at = 0, size = 0;
    CHECK(find_moov(file, n, &at, &size));
    uint8_t *moov = malloc(size), *copy = malloc(size);
    memcpy(moov, file + at, size);
    memcpy(copy, moov, size);
    m4a_t m;
    /* la taille annoncée au lecteur est celle du fichier entier, même si l'on n'en a que le début */
    const char *err = m4a_parse(moov, (uint32_t)size, 0, &m, malloc);
    if (err)
        printf("%s : %s\n", path, err);
    CHECK(!err);
    if (err)
        return;
    CHECK(m.frames > 100 && m.delta == 1024 && m.rate == m.timescale && m.channels >= 1 && m.n_chunks >= 1);
    CHECK(m4a_stream_bytes(&m) == m.audio_bytes + 7 * m.frames);

    /* Le flux entier, comme le modem l'envoie : mêmes octets que ffmpeg */
    uint8_t *out = malloc(m4a_stream_bytes(&m) + 16);
    size_t o = 0;
    uint32_t pos = 0, done = 0, jumps = 0;
    for (uint32_t f = 0; f < m.frames; f++) {
        uint32_t off = m4a_offset(&m, f);
        if (!m4a_contiguous(&m, f)) {
            jumps++;
            pos = off;
        }
        CHECK(off == pos);                  /* dans un groupe, les trames se suivent */
        if ((size_t)off + m.sizes[f] > n)
            break;                          /* fichier coupé : on s'arrête à ce qu'il contient */
        m4a_adts(&m, m.sizes[f], out + o);
        memcpy(out + o + 7, file + off, m.sizes[f]);
        o += 7u + m.sizes[f];
        pos = off + m.sizes[f];
        done++;
    }
    CHECK(done > 100 && o <= rn + 8 && !memcmp(out, ref, o < rn ? o : rn));
    if (done == m.frames)
        CHECK(o == rn && o == m4a_stream_bytes(&m));
    /* Départ à n'importe quelle seconde : la trame visée est bien à sa place dans le flux de référence */
    uint32_t dur = m4a_duration(&m);
    for (uint32_t s = 0; s <= dur + 2; s += dur / 37 + 1) {
        uint32_t f = m4a_frame_at(&m, s);
        CHECK(f <= m.frames);
        if (f >= done)
            continue;
        size_t ref_at = 0;
        for (uint32_t i = 0; i < f; i++)
            ref_at += 7u + m.sizes[i];
        uint32_t off = m4a_offset(&m, f);
        CHECK(!memcmp(ref + ref_at + 7, file + off, m.sizes[f]));
        /* l'endroit annoncé à la radio pour cette trame est le vrai, à une seconde et demie près */
        uint32_t said = m4a_stream_pos(&m, f), rate = m4a_stream_rate(&m);
        CHECK(said <= ref_at + 3 * rate / 2 && ref_at <= said + 3 * rate / 2);
    }
    CHECK(m4a_frame_at(&m, dur + 100) == m.frames);
    printf("%s : %u trames en %u groupes (%u ruptures), %u Hz, %u voie(s), %u s, %u octets/s ; %u trames comparées\n",
           strrchr(path, '/') ? strrchr(path, '/') + 1 : path, m.frames, m.n_chunks, jumps, m.rate, m.channels, dur,
           m4a_stream_rate(&m), done);
    free(m.chunks);

    /* `moov` abîmé : coupé à toutes les longueurs, puis des octets changés au hasard. D'un fichier
     * dont on n'a que le début, la taille n'est pas connue : les places ne se contrôlent pas. */
    uint64_t bound = done == m.frames ? n : 0;
    uint32_t seed = 1, refused = 0, accepted = 0;
    for (int round = 0; round < 3000; round++) {
        memcpy(moov, copy, size);
        uint32_t len = (uint32_t)size;
        if (round < 600) {
            len = (uint32_t)(size * (uint64_t)round / 600);
        } else {
            int hits = 1 + round % 5;
            for (int k = 0; k < hits; k++) {
                seed = seed * 1664525u + 1013904223u;
                /* surtout dans les en-têtes et les petites tables, là où une erreur compte */
                uint32_t span = round % 3 ? (uint32_t)(size < 1400 ? size : 1400) : (uint32_t)size;
                uint32_t where = (seed >> 8) % span;
                if (round % 7 == 0)
                    where = (uint32_t)size - 1 - where % (size < 4000 ? (uint32_t)size : 4000);
                seed = seed * 1664525u + 1013904223u;
                moov[where] = (uint8_t)(seed >> 16);
            }
        }
        /* copie exacte de la longueur donnée : tout accès au-delà est vu par le contrôle de mémoire */
        uint8_t *exact = malloc(len ? len : 1);
        memcpy(exact, moov, len);
        m4a_t x;
        const char *e = m4a_parse(exact, len, bound, &x, malloc);
        if (e) {
            refused++;
        } else {
            accepted++;
            CHECK(x.frames && x.n_chunks && x.frames <= len / 2 && x.n_chunks <= x.frames);
            for (uint32_t c = 1; c < x.n_chunks; c++)
                if (x.chunks[c].first <= x.chunks[c - 1].first) {
                    CHECK(!"groupes de trames en désordre");
                    break;
                }
            uint64_t sum = 0;
            for (uint32_t f = 0; f < x.frames; f++) {
                CHECK(x.sizes[f] && x.sizes[f] <= M4A_FRAME_MAX);
                sum += x.sizes[f];
            }
            CHECK(sum == x.audio_bytes);
            for (uint32_t f = 0; f < x.frames; f += x.frames / 50 + 1)
                CHECK(!bound || (uint64_t)m4a_offset(&x, f) + x.sizes[f] <= bound);
            CHECK(!bound || (uint64_t)m4a_offset(&x, x.frames - 1) + x.sizes[x.frames - 1] <= bound);
            uint8_t h[7];
            m4a_adts(&x, x.sizes[0], h);
            CHECK(h[0] == 0xFF && (h[1] & 0xF6) == 0xF0);
        }
        free(x.chunks);
        free(exact);
    }
    CHECK(refused > 500 && accepted > 0);
    printf("   moov abîmé : %u refusés, %u acceptés avec des tables qui restent dans le fichier\n", refused, accepted);

    /* Table fabriquée : des milliards de trames annoncées par groupe. Le compte ne doit pas reboucler
     * (la lecture durerait des minutes, et rendrait des groupes en désordre) : chaque groupe prend au
     * plus les trames qui restent. */
    memcpy(moov, copy, size);
    uint8_t *stsc = NULL;
    for (uint64_t i = 0; i + 20 < size && !stsc; i++)
        if (!memcmp(moov + i, "stsc", 4))
            stsc = moov + i;
    CHECK(stsc != NULL);
    if (stsc) {
        static const uint32_t huge[] = {0xFFFFFFFFu, 0xFFFFFFFAu, 0x80000000u, 0x7FFFFFFFu};
        for (unsigned k = 0; k < 4; k++) {
            memcpy(moov, copy, size);
            for (int b = 0; b < 4; b++)
                stsc[16 + b] = (uint8_t)(huge[k] >> (24 - 8 * b));    /* trames par groupe de la première série */
            uint8_t *exact = malloc(size);
            memcpy(exact, moov, size);
            m4a_t x;
            const char *e = m4a_parse(exact, (uint32_t)size, bound, &x, malloc);
            if (!e) {
                CHECK(x.n_chunks >= 1 && x.n_chunks <= x.frames && x.chunks[0].first == 0);
                for (uint32_t c = 1; c < x.n_chunks; c++)
                    CHECK(x.chunks[c].first > x.chunks[c - 1].first);
                uint64_t sum = 0;
                for (uint32_t f = 0; f < x.frames; f++)
                    sum += x.sizes[f];
                CHECK(sum == x.audio_bytes);
            }
            free(x.chunks);
            free(exact);
        }
    }
    free(out);
    free(moov);
    free(copy);
    free(file);
    free(ref);
}

int main(int argc, char **argv)
{
    /* en-têtes de boîtes */
    uint64_t size;
    uint32_t type;
    CHECK(m4a_box((const uint8_t *)"\0\0\0\x1C" "ftypM4A \0\0\0\0", &size, &type) && size == 28 && type == M4A_TYPE('f', 't', 'y', 'p'));
    CHECK(m4a_box((const uint8_t *)"\0\0\0\x01" "mdat\0\0\0\x01\0\0\0\x10", &size, &type) && size == 0x100000010ull);
    CHECK(m4a_box((const uint8_t *)"\0\0\0\0" "mdat\0\0\0\0\0\0\0\0", &size, &type) && size == 0);
    CHECK(!m4a_box((const uint8_t *)"\0\0\0\x04" "free\0\0\0\0\0\0\0\0", &size, &type));
    CHECK(!m4a_box((const uint8_t *)"<!DOCTYPE html>\n", &size, &type) || size > 1000000);     /* une page d'erreur n'est pas un M4A */
    CHECK(!m4a_box((const uint8_t *)"\0\0\0\x20" "\x01\x02\x03\x04\0\0\0\0\0\0\0\0", &size, &type));
    for (int i = 1; i + 1 < argc; i += 2)
        one_file(argv[i], argv[i + 1]);
    printf(fails ? "M4A : %d échec(s) sur %d contrôles\n" : "M4A : tout passe (%d contrôles)\n", fails ? fails : checks, checks);
    return fails != 0;
}
