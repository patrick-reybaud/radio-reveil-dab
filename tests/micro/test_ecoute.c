/* Écoute des bips par les micros du module (esp32/main/ecoute.c), sur des scènes fabriquées avec les vrais
 * balayages de la radio (firmware/App/audio/bips.c) : le poste dans sa caisse, l'enceinte dans la pièce, le
 * programme qui joue encore au début, le bruit, les échos, puis le micro à 16 kHz.
 *   make -C tests/micro */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bips.h"
#include "ecoute.h"

static int fails, checks;
#define CHECK(c) \
    do { \
        checks++; \
        if (!(c)) { \
            if (fails++ < 30) \
                printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); \
        } \
    } while (0)

#define FS 48000
#define MAXN (FS * 3 / 2)

static uint32_t seed = 12345;
static double alea(void)        /* uniforme, de 0 à 1 exclu */
{
    seed = seed * 1664525u + 1013904223u;
    return (seed >> 8) / 16777216.0;
}

static double gauss(void)
{
    double u = alea(), v = alea();
    return sqrt(-2.0 * log(u + 1e-12)) * cos(2.0 * M_PI * v);
}

typedef struct {
    int dur_ms;                 /* durée de l'écoute */
    double coupure_ms;          /* le programme se tait là (négatif : avant le début de l'écoute) */
    double bip_ms;              /* les bips partent là */
    double retard_ms;           /* de l'enceinte */
    double poste_db, enceinte_db;   /* crête de chaque bip au micro, dB sous la pleine échelle ; 99 : pas de bip */
    double programme_db;        /* programme du poste, dans la caisse, avant la coupure (efficace) */
    double bruit_db;            /* bruit du micro et de la pièce (efficace) */
    double echo_ms, echo;       /* écho de l'enceinte : retard et part du son direct */
    double ronfle_db;           /* ronflement à 100 Hz, et tension continue */
    int passe_bas;              /* enceinte qui ne monte pas : coupe à cette fréquence (0 : non) */
    int phase;                  /* décalage du micro, en échantillons à 48 kHz : 0 à 2 */
} scene_t;

static const scene_t BASE = {.dur_ms = 900, .coupure_ms = 80, .bip_ms = 110, .retard_ms = 337.4, .poste_db = -25, .enceinte_db = -45,
                             .programme_db = -20, .bruit_db = -72, .echo_ms = 3.1, .echo = 0.4, .ronfle_db = -99};

#define POSTE_MS 0.3            /* le bip du poste met lui-même ce temps à atteindre le micro */

static double amp(double db)
{
    return 32768.0 * pow(10.0, db / 20.0);
}

static double x48[MAXN + 4096];
static int16_t mic[MAXN / 3 + 16];
static int16_t sw_l[BIPS_SWEEP], sw_r[BIPS_SWEEP];
/* Durée des bips de la scène et de l'analyse : 20 ms (radio 0.20.0, bip éclair) ou 80 ms (radios d'avant) */
static unsigned bip_dur = BIPS_FLASH_MS;
static int bip_n = BIPS_FLASH;

/* Ajoute un balayage à l'instant `ms`, avec ses échos */
static void pose(const int16_t *sw, double ms, double crete, const double (*echos)[2], int n_echos, int n, int passe_bas)
{
    static double y[BIPS_SWEEP];
    double z1 = 0, z2 = 0, w = 2.0 * M_PI * passe_bas / FS, c = cos(w), al = sin(w) / 1.4142, a0 = 1 + al;
    for (int i = 0; i < bip_n; i++) {
        double v = sw[i] / (double)BIPS_PEAK;
        if (passe_bas) {
            double b0 = (1 - c) / 2 / a0, o = b0 * v + z1;
            z1 = 2 * b0 * v + 2 * c / a0 * o + z2;
            z2 = b0 * v - (1 - al) / a0 * o;
            v = o;
        }
        y[i] = v;
    }
    for (int e = -1; e < n_echos; e++) {
        double d = ms + (e < 0 ? 0 : echos[e][0]), g = crete * (e < 0 ? 1 : echos[e][1]);
        int at = (int)lrint(d * FS / 1000.0);
        for (int i = 0; i < bip_n; i++)
            if (at + i >= 0 && at + i < n)
                x48[at + i] += g * y[i];
    }
}

/* Fabrique la scène et la passe au micro. Retourne le nombre d'échantillons à 16 kHz. */
static size_t scene(const scene_t *s)
{
    int n = s->dur_ms * FS / 1000;
    memset(x48, 0, sizeof x48);
    /* le programme du poste, jusqu'à la coupure (fondu de 10 ms), et celui de l'enceinte, 25 dB plus bas au
     * micro, qui dure le temps de son retard de plus */
    double f1 = 0, f2 = 0;
    for (int i = 0; i < n; i++) {
        double t = i * 1000.0 / FS, g = gauss();
        f1 += 0.15 * (g - f1);          /* un bruit plutôt grave, comme une émission */
        f2 += 0.5 * (gauss() - f2);
        double fin_p = (s->coupure_ms + 10 - t) / 10, fin_e = (s->coupure_ms + s->retard_ms + 10 - t) / 10;
        fin_p = fin_p < 0 ? 0 : fin_p > 1 ? 1 : fin_p;
        fin_e = fin_e < 0 ? 0 : fin_e > 1 ? 1 : fin_e;
        x48[i] += amp(s->programme_db) * 3.5 * f1 * fin_p + amp(s->programme_db - 25) * 1.6 * f2 * fin_e;
        x48[i] += amp(s->bruit_db) * g;
        if (s->ronfle_db > -90)
            x48[i] += amp(s->ronfle_db) * (1.4 * sin(2 * M_PI * 100 * i / FS) + 0.7);
    }
    /* le bip du poste : dans la caisse, tout de suite, avec ses réflexions ; celui de l'enceinte : après son
     * retard, avec un écho de la pièce */
    const double caisse[][2] = {{0.9, 0.55}, {2.1, -0.4}, {3.7, 0.3}, {6.0, -0.2}};
    const double piece[][2] = {{s->echo_ms, s->echo}, {s->echo_ms * 2.3, s->echo * 0.5}};
    double tc = s->bip_ms;
    if (s->poste_db < 90)
        pose(sw_l, tc + POSTE_MS, amp(s->poste_db), caisse, 4, n, 0);
    if (s->enceinte_db < 90)
        pose(sw_r, tc + s->retard_ms, amp(s->enceinte_db), piece, 2, n, s->passe_bas);
    /* le micro : passe-bas à 7 kHz (sinus cardinal sous fenêtre de Hann), un échantillon sur trois, 16 bits */
    static double fir[63];
    for (int k = 0; k < 63; k++) {
        double m = k - 31, sinc = m == 0 ? 1 : sin(2 * M_PI * 7000 * m / FS) / (2 * M_PI * 7000 * m / FS);
        fir[k] = 2.0 * 7000 / FS * sinc * (0.5 - 0.5 * cos(2 * M_PI * k / 62));
    }
    size_t out = 0;
    for (int i = s->phase; i + 63 <= n; i += 3) {
        double v = 0;
        for (int k = 0; k < 63; k++)
            v += fir[k] * x48[i + k];
        mic[out++] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : lrint(v));
    }
    return out;
}

static int allocs;
static void *prendre(size_t n)
{
    allocs++;
    return malloc(n);
}
static void rendre(void *p)
{
    allocs--;
    free(p);
}
static const ecoute_mem_t MEM = {prendre, rendre};
static void *refuse(size_t n)
{
    (void)n;
    return NULL;
}

static ecoute_t ecoute(const scene_t *s, unsigned min_ms, unsigned max_ms)
{
    ecoute_t r;
    size_t n = scene(s);
    ecoute_analyse(mic, n, min_ms, max_ms, bip_dur, &MEM, &r);
    return r;
}

/* Écart entre le retard trouvé et le vrai */
static double faute(const ecoute_t *r, const scene_t *s)
{
    return fabs(r->retard / 10.0 - (s->retard_ms - POSTE_MS));
}

static void wav(const char *path, const int16_t *pcm, uint32_t n)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        return;
    uint32_t bytes = n * 2, v;
    uint16_t s;
    fwrite("RIFF", 1, 4, f); v = 36 + bytes; fwrite(&v, 4, 1, f);
    fwrite("WAVEfmt ", 1, 8, f); v = 16; fwrite(&v, 4, 1, f);
    s = 1; fwrite(&s, 2, 1, f); s = 1; fwrite(&s, 2, 1, f);
    v = ECOUTE_FE; fwrite(&v, 4, 1, f); v = ECOUTE_FE * 2; fwrite(&v, 4, 1, f);
    s = 2; fwrite(&s, 2, 1, f); s = 16; fwrite(&s, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&bytes, 4, 1, f);
    fwrite(pcm, 2, n, f);
    fclose(f);
}

/* Tous les essais, avec des bips de `ms` millisecondes. 20 : la mesure de la radio 0.20.0, où le programme
 * s'est tu des deux côtés avant le début de l'écoute. 80 : celle des radios d'avant, que ce module doit encore
 * servir, où le programme du poste se tait 30 ms avant les bips et celui de l'enceinte joue encore. */
static void essais(unsigned ms, const char *dir)
{
    ecoute_t r;
    scene_t s, base = BASE;
    bip_dur = ms;
    if (ms == BIPS_FLASH_MS) {
        bip_n = BIPS_FLASH;
        bips_flash(0, sw_l, sw_r, BIPS_FLASH);
        base.coupure_ms = -2000;
    } else {
        bip_n = BIPS_SWEEP;
        bips_render(0, sw_l, sw_r, BIPS_SWEEP, false);
    }
    printf("--- bips de %u ms\n", ms);
#define BASE base

    /* 1. La scène ordinaire : le retard à 0,3 ms près, les forces à 2 dB près */
    s = BASE;
    r = ecoute(&s, 100, 1000);
    printf("ordinaire : %s, retard %.1f ms (vrai %.1f), poste %.1f dB net %d, enceinte %.1f dB net %d, fond %.1f dB, bip du poste à %u ms\n",
           ecoute_mot(r.raison), r.retard / 10.0, s.retard_ms - POSTE_MS, r.niv_poste / 10.0, r.net_poste, r.niv_enceinte / 10.0,
           r.net_enceinte, r.fond / 10.0, r.ms_poste);
    CHECK(r.raison == ECOUTE_OK);
    CHECK(faute(&r, &s) < 0.15);
    CHECK(abs(r.niv_poste - (-250)) < 30 && abs(r.niv_enceinte - (-450)) < 30);
    CHECK(r.net_poste > 400 && r.net_enceinte > 400);
    CHECK(abs(r.ms_poste - 110) <= 2);
    CHECK(r.fond < -600);
    if (dir) {
        char path[512];
        snprintf(path, sizeof path, "%s/ecoute_%u.wav", dir, ms);
        wav(path, mic, (uint32_t)(s.dur_ms * ECOUTE_FE / 1000));
    }

    /* 2. Tous les retards, écoute longue, les trois décalages du micro */
    double pire = 0;
    for (double d = 130; d <= 1000; d += 36.7) {
        s = BASE;
        s.dur_ms = 1400;
        s.retard_ms = d;
        s.phase = (int)d % 3;
        r = ecoute(&s, 100, 1000);
        CHECK(r.raison == ECOUTE_OK);
        if (faute(&r, &s) > pire)
            pire = faute(&r, &s);
    }
    printf("retards de 130 à 1000 ms : écart le plus grand %.2f ms\n", pire);
    CHECK(pire < 0.15);

    /* 3. Écoute courte, autour du retard connu : trouvé dedans, pas trouvé dehors (et non un faux retard) */
    s = BASE;
    r = ecoute(&s, 220, 520);
    CHECK(r.raison == ECOUTE_OK && faute(&r, &s) < 0.3);
    s.retard_ms = 180;
    r = ecoute(&s, 220, 520);
    CHECK(r.raison == ECOUTE_ENCEINTE);
    s.retard_ms = 600;
    r = ecoute(&s, 220, 520);
    CHECK(r.raison == ECOUTE_ENCEINTE);

    /* 4. Enceinte de plus en plus faible dans le bruit : jusqu'où elle se trouve */
    printf("enceinte dans le bruit (crête du bip moins bruit efficace) :");
    for (int ecart = 20; ecart >= -12; ecart -= 4) {
        int bons = 0;
        for (int k = 0; k < 20; k++) {
            s = BASE;
            s.bruit_db = -50;
            s.enceinte_db = -50 + ecart;
            seed = 1000u + (uint32_t)k;
            r = ecoute(&s, 100, 600);
            bons += r.raison == ECOUTE_OK && faute(&r, &s) < 0.5;
        }
        printf("  %+d dB : %d/20", ecart, bons);
        if (ecart >= 0)
            CHECK(bons == 20);
    }
    printf("\n");

    /* 5. Pas d'enceinte du tout (éteinte, trop loin) : jamais de faux retard */
    int faux = 0, sans_poste = 0;
    int pire_net = 0;
    for (int k = 0; k < 300; k++) {
        s = BASE;
        s.enceinte_db = 99;
        s.bruit_db = -40 - (k % 4) * 10;
        s.dur_ms = k % 2 ? 1400 : 900;
        seed = 5000u + (uint32_t)k;
        r = ecoute(&s, 100, 1000);
        faux += r.raison == ECOUTE_OK;
        sans_poste += r.raison == ECOUTE_POSTE;
        if (r.net_enceinte > pire_net)
            pire_net = r.net_enceinte;
    }
    printf("sans enceinte, 300 écoutes : %d faux retard(s), ressemblance la plus haute %d millièmes (seuil 300)\n", faux, pire_net);
    CHECK(faux == 0 && sans_poste == 0);
    /* (bips de 80 ms : la ressemblance seule en décide, avec de la marge. Bips de 20 ms : le bruit seul la
     * fait monter au-dessus du seuil, 128 fois sur ces 300 écoutes ; c'est le second critère, « sortir du
     * lot », qui les écarte.) */
    if (ms == 80)
        CHECK(pire_net < 230);
    else
        CHECK(pire_net > 300);

    /* 6. Programme très fort dans la caisse avant la coupure, bip du poste très faible : il se trouve, au bon
     * endroit. (Bips de 20 ms : le programme s'est tu bien avant, il ne reste que le bip faible.) */
    s = BASE;
    s.programme_db = -6;
    s.poste_db = -34;
    if (ms == 80)
        s.coupure_ms = 140;
    s.bip_ms = 170;
    r = ecoute(&s, 100, 600);
    printf("programme fort, bip du poste faible : %s, bip du poste à %u ms (net %d), retard %.1f ms, enceinte net %d\n", ecoute_mot(r.raison),
           r.ms_poste, r.net_poste, r.retard / 10.0, r.net_enceinte);
    CHECK(r.raison == ECOUTE_OK && abs(r.ms_poste - 170) <= 2 && faute(&r, &s) < 0.3);

    /* 7. Poste 40 dB plus fort que l'enceinte au micro */
    s = BASE;
    s.poste_db = -8;
    s.enceinte_db = -48;
    r = ecoute(&s, 100, 600);
    CHECK(r.raison == ECOUTE_OK && faute(&r, &s) < 0.3);

    /* 7 bis. L'enceinte à fond, 30 dB plus forte au micro qu'un bip du poste très bas (écoute à bas volume : il
     * est retenu par le niveau du programme). Son bip tombe dans la zone où l'on cherche celui du poste. */
    s = BASE;
    s.poste_db = -42;
    s.enceinte_db = -12;
    r = ecoute(&s, 100, 600);
    printf("enceinte 30 dB au-dessus du poste : %s, poste net %d, enceinte net %d, retard %.1f ms\n", ecoute_mot(r.raison), r.net_poste,
           r.net_enceinte, r.retard / 10.0);
    CHECK(r.raison == ECOUTE_OK && faute(&r, &s) < 0.3);
    s.poste_db = -50;
    s.enceinte_db = -6;
    r = ecoute(&s, 100, 1000);
    CHECK(r.raison == ECOUTE_OK && faute(&r, &s) < 0.3);

    /* 8. Bip trop fort pour le micro : dit pour chacun, et le retard est quand même trouvé, juste */
    s = BASE;
    s.poste_db = 8;
    r = ecoute(&s, 100, 600);
    CHECK(r.raison == ECOUTE_OK && r.sature == 1 && faute(&r, &s) < 0.3);
    s = BASE;
    s.enceinte_db = 6;
    r = ecoute(&s, 100, 600);
    CHECK(r.raison == ECOUTE_OK && r.sature == 2 && faute(&r, &s) < 0.3);
    s = BASE;
    r = ecoute(&s, 100, 600);
    CHECK(r.raison == ECOUTE_OK && r.sature == 0);

    /* 9. Micro muet ; micro qui n'entend aucun bip */
    memset(mic, 0, sizeof mic);
    ecoute_analyse(mic, 14400, 100, 600, bip_dur, &MEM, &r);
    CHECK(r.raison == ECOUTE_MUET);
    s = BASE;
    s.poste_db = s.enceinte_db = 99;
    r = ecoute(&s, 100, 600);
    CHECK(r.raison == ECOUTE_POSTE);
    /* écoute trop courte pour tenir les deux bips */
    s = BASE;
    scene(&s);
    ecoute_analyse(mic, 3000, 100, 600, bip_dur, &MEM, &r);
    CHECK(r.raison == ECOUTE_POSTE);

    /* 10. Écho de la pièce plus fort que le son direct de l'enceinte : c'est le direct qui compte */
    s = BASE;
    s.echo_ms = 5.0;
    s.echo = 1.3;
    r = ecoute(&s, 100, 600);
    CHECK(r.raison == ECOUTE_OK && faute(&r, &s) < 0.5);

    /* 11. Ronflement et tension continue du micro, bien plus forts que les bips */
    s = BASE;
    s.ronfle_db = -14;
    r = ecoute(&s, 100, 600);
    CHECK(r.raison == ECOUTE_OK && faute(&r, &s) < 0.3);

    /* 12. Enceinte qui ne monte pas au-dessus de 2,5 kHz, vue à travers la caisse */
    s = BASE;
    s.passe_bas = 2500;
    r = ecoute(&s, 100, 600);
    printf("enceinte coupée à 2,5 kHz : %s, retard %.1f ms, ressemblance %d\n", ecoute_mot(r.raison), r.retard / 10.0, r.net_enceinte);
    CHECK(r.raison == ECOUTE_OK && faute(&r, &s) < 1.0);

    /* 13. Mémoire refusée : dit, sans rien d'autre ; et tout ce qui a été pris a été rendu */
    const ecoute_mem_t sans = {refuse, rendre};
    s = BASE;
    ecoute_analyse(mic, scene(&s), 100, 600, bip_dur, &sans, &r);
    CHECK(r.raison == ECOUTE_MEMOIRE);
    CHECK(allocs == 0);
#undef BASE
}

int main(int argc, char **argv)
{
    bips_init();
    essais(BIPS_FLASH_MS, argc > 1 ? argv[1] : NULL);
    essais(80, argc > 1 ? argv[1] : NULL);
    printf("%d vérification(s), %d échec(s)\n", checks, fails);
    return fails ? 1 : 0;
}
