/* Bips de mesure (firmware/App/audio/bips.c) : ce que la page du téléphone attend du signal. Écrit aussi
 * un cycle de chaque voie dans des fichiers WAV, pour essayer la page sur le vrai signal.
 *   make -C tests/duo */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bips.h"

static int fails, checks;
#define CHECK(c) \
    do { \
        checks++; \
        if (!(c)) { \
            if (fails++ < 20) \
                printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); \
        } \
    } while (0)

static int16_t L[BIPS_CYCLE], R[BIPS_CYCLE];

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
    v = BIPS_RATE; fwrite(&v, 4, 1, f); v = BIPS_RATE * 2; fwrite(&v, 4, 1, f);
    s = 2; fwrite(&s, 2, 1, f); s = 16; fwrite(&s, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&bytes, 4, 1, f);
    fwrite(pcm, 2, n, f);
    fclose(f);
}

/* Énergie de x autour de la fréquence hz (corrélation avec un sinus et un cosinus) */
static double tone(const int16_t *x, uint32_t n, double hz)
{
    double c = 0, s = 0;
    for (uint32_t i = 0; i < n; i++) {
        double a = 2 * 3.14159265358979323846 * hz * i / BIPS_RATE;
        c += x[i] * cos(a);
        s += x[i] * sin(a);
    }
    return sqrt(c * c + s * s) / n;
}

static double rms(const int16_t *x, uint32_t n)
{
    double e = 0;
    for (uint32_t i = 0; i < n; i++)
        e += (double)x[i] * x[i];
    return sqrt(e / n);
}

int main(int argc, char **argv)
{
    /* --- Avant l'initialisation : du silence */
    bips_render(0, L, R, 1000, false);
    for (int i = 0; i < 1000; i++)
        CHECK(L[i] == 0 && R[i] == 0 && bips_hold((uint32_t)i, false) == 0 && bips_hold((uint32_t)i, true) == 0);
    bips_init();
    bips_init();        /* deux fois : sans effet */
    bips_render(0, L, R, BIPS_CYCLE, false);

    /* --- Ce qui est où : balayages ensemble au début, bruit du poste, puis de l'enceinte ; silence ailleurs */
    int peak_l = 0, peak_r = 0;
    for (uint32_t i = 0; i < BIPS_CYCLE; i++) {
        int in_sweep = i < BIPS_SWEEP;
        int in_nl = i >= BIPS_NOISE_LOCAL && i < BIPS_NOISE_LOCAL + BIPS_NOISE;
        int in_nr = i >= BIPS_NOISE_REMOTE && i < BIPS_NOISE_REMOTE + BIPS_NOISE;
        if (!in_sweep && !in_nl)
            CHECK(L[i] == 0);
        if (!in_sweep && !in_nr)
            CHECK(R[i] == 0);
        if (abs(L[i]) > peak_l) peak_l = abs(L[i]);
        if (abs(R[i]) > peak_r) peak_r = abs(R[i]);
    }
    /* crête à -1 dBFS dans chaque voie, jamais au-delà */
    CHECK(peak_l <= BIPS_PEAK && peak_l >= BIPS_PEAK - 200 && peak_r <= BIPS_PEAK && peak_r >= BIPS_PEAK - 200);

    /* --- Les balayages : nuls aux deux bouts (fenêtre), montant dans le poste, descendant dans l'enceinte */
    CHECK(abs(L[0]) < 8 && abs(L[BIPS_SWEEP - 1]) < 8 && abs(R[0]) < 8 && abs(R[BIPS_SWEEP - 1]) < 8);
    {
        uint32_t q = BIPS_SWEEP / 4;    /* deuxième quart : vers 2500 Hz en montant, 3500 Hz en descendant */
        double l_low = tone(L + q, q, 2500), l_high = tone(L + q, q, 3500);
        double r_low = tone(R + q, q, 2500), r_high = tone(R + q, q, 3500);
        CHECK(l_low > 4 * l_high && r_high > 4 * r_low);
        /* troisième quart : l'inverse */
        l_low = tone(L + 2 * q, q, 2500), l_high = tone(L + 2 * q, q, 3500);
        r_low = tone(R + 2 * q, q, 2500), r_high = tone(R + 2 * q, q, 3500);
        CHECK(l_high > 4 * l_low && r_low > 4 * r_high);
        /* ils se distinguent : leur corrélation est faible devant leur énergie */
        double cross = 0, el = 0;
        for (uint32_t i = 0; i < BIPS_SWEEP; i++) {
            cross += (double)L[i] * R[i];
            el += (double)L[i] * L[i];
        }
        CHECK(fabs(cross) < 0.2 * el);
    }

    /* --- Les bruits : le même dans les deux voies, à une seconde d'écart, à l'envers dans l'enceinte, donc de
     * même force et de même hauteur ; l'un ne ressemble à l'autre à aucun décalage ; fondus aux bouts */
    {
        const int16_t *nl = L + BIPS_NOISE_LOCAL, *nr = R + BIPS_NOISE_REMOTE;
        double e = 0, most = 0;
        for (uint32_t i = 0; i < BIPS_NOISE; i++) {
            CHECK(nl[i] == nr[BIPS_NOISE - 1 - i]);
            e += (double)nl[i] * nl[i];
        }
        for (int lag = -(int)BIPS_NOISE + 1; lag < (int)BIPS_NOISE; lag += 7) {
            double c = 0;
            for (int i = lag < 0 ? -lag : 0; i < (int)BIPS_NOISE && i + lag < (int)BIPS_NOISE; i += 3)
                c += (double)nl[i] * nr[i + lag];
            if (3 * fabs(c) > most)
                most = 3 * fabs(c);
        }
        CHECK(most < 0.2 * e);
    }
    {
        const int16_t *nz = L + BIPS_NOISE_LOCAL;
        CHECK(abs(nz[0]) < 8 && abs(nz[BIPS_NOISE - 1]) < 8);
        CHECK(rms(nz, BIPS_FADE / 4) < 0.25 * rms(nz + BIPS_NOISE / 2, BIPS_FADE));
        double in = 0, low = 0, high = 0;
        for (double hz = 700; hz <= 3600; hz += 97)
            in += tone(nz, BIPS_NOISE, hz);
        for (double hz = 40; hz <= 200; hz += 17)
            low += tone(nz, BIPS_NOISE, hz);
        for (double hz = 9000; hz <= 20000; hz += 367)
            high += tone(nz, BIPS_NOISE, hz);
        in /= 30, low /= 10, high /= 30;
        CHECK(in > 8 * low && in > 8 * high);
        /* assez fort pour être mesuré : au moins le quart de la crête en valeur efficace */
        CHECK(rms(nz + BIPS_FADE, BIPS_NOISE - 2 * BIPS_FADE) > BIPS_PEAK / 5.0);
    }

    /* --- Rendu par morceaux de toutes tailles, d'un cycle à l'autre : la même suite, toujours */
    {
        static int16_t l2[997], r2[997];
        uint32_t pos = 3 * BIPS_CYCLE - 12345, x = 7;
        for (int k = 0; k < 3000; k++) {
            uint32_t n = 1 + (x = x * 1103515245u + 12345u) % 997u;
            bips_render(pos, l2, r2, n, false);
            for (uint32_t i = 0; i < n; i++)
                if (l2[i] != L[(pos + i) % BIPS_CYCLE] || r2[i] != R[(pos + i) % BIPS_CYCLE]) {
                    CHECK(!"rendu par morceaux différent");
                    k = 3000;
                    break;
                }
            pos += n;
        }
        checks++;
        bips_render(0xFFFFFF00u, l2, r2, 512, false);      /* le compteur fait le tour : pas d'accès hors des tables */
        bips_render(0xFFFFFF00u, l2, r2, 512, true);
        checks++;
    }

    /* --- Essai à l'oreille : quatre fois le même balayage des deux côtés, puis un bruit de chaque côté ; tout est
     * joué une seconde (le plus long retard du poste) avant la fin du cycle, sauf le bruit de l'enceinte */
    {
        static int16_t l3[BIPS_CYCLE], r3[BIPS_CYCLE];
        bips_render(BIPS_CYCLE, l3, r3, BIPS_CYCLE, true);
        for (uint32_t i = 0; i < BIPS_CYCLE; i++) {
            bool sweep = i < BIPS_EAR_SWEEPS * BIPS_EAR_STEP && i % BIPS_EAR_STEP < BIPS_SWEEP;
            bool nl = i >= BIPS_EAR_LOCAL && i < BIPS_EAR_LOCAL + BIPS_NOISE, nr = i >= BIPS_EAR_REMOTE && i < BIPS_EAR_REMOTE + BIPS_NOISE;
            int16_t w = sweep ? L[i % BIPS_EAR_STEP] : 0;
            CHECK(l3[i] == (nl ? L[BIPS_NOISE_LOCAL + i - BIPS_EAR_LOCAL] : w) && r3[i] == (nr ? L[BIPS_NOISE_LOCAL + i - BIPS_EAR_REMOTE] : w));
        }
        CHECK(BIPS_EAR_LOCAL + BIPS_NOISE + BIPS_RATE <= BIPS_CYCLE);
    }

    /* --- Son qui tient l'enceinte éveillée : 30 Hz, que l'on n'entend pas, très faible, nul à chaque seconde
     * pleine, sans saut ; et celui de recours, 120 Hz, le même que jusqu'à la radio 0.20.0 */
    {
        for (int loud = 0; loud < 2; loud++) {
            int top = 0, cross = 0;
            for (uint32_t i = 0; i < 2 * BIPS_RATE; i++) {
                int a = bips_hold(i, loud), b = bips_hold(i + 1, loud);
                top = abs(a) > top ? abs(a) : top;
                CHECK(abs(b - a) <= (loud ? 6 : 2));
                cross += (a < 0 && b >= 0) || (a >= 0 && b < 0);
            }
            /* deux passages par zéro par période, en deux secondes */
            CHECK(top <= BIPS_HOLD_PEAK && top >= BIPS_HOLD_PEAK - 3 && BIPS_HOLD_PEAK < BIPS_PEAK / 80);
            CHECK(abs(cross - (loud ? 4 * 120 : 4 * 30)) <= 1);
            CHECK(bips_hold(0, loud) == 0 && bips_hold(5 * BIPS_RATE, loud) == 0);
        }
        CHECK(BIPS_RATE % BIPS_HOLD_PERIOD == 0 && BIPS_RATE / BIPS_HOLD_PERIOD == 30 && BIPS_HOLD_LOUD == 4);
        for (uint32_t i = 0; i < BIPS_RATE; i++)
            CHECK(bips_hold(i, true) == (int16_t)lrint(BIPS_HOLD_PEAK * sin(2.0 * 3.14159265358979323846 * i / 400.0)));
    }

    if (argc > 1) {
        char path[512];
        snprintf(path, sizeof path, "%s/bips_poste.wav", argv[1]);
        wav(path, L, BIPS_CYCLE);
        snprintf(path, sizeof path, "%s/bips_enceinte.wav", argv[1]);
        wav(path, R, BIPS_CYCLE);
        printf("un cycle de chaque voie écrit dans %s/bips_poste.wav et bips_enceinte.wav (48 kHz, mono, 16 bits)\n", argv[1]);
    }
    printf("bips de mesure : %d contrôles, %d échec(s)\n", checks, fails);
    return fails != 0;
}
