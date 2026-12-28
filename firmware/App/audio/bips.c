#include "bips.h"

#include <math.h>
#include <stdbool.h>
#include <string.h>

#ifdef BIPS_SDRAM       /* sur la carte (CMakeLists.txt) : les tables en SDRAM, la mémoire interne est comptée */
#define BIPS_BIG __attribute__((section(".sdram"), aligned(32)))
#else
#define BIPS_BIG
#endif
static int16_t sweep_up[BIPS_SWEEP] BIPS_BIG, sweep_down[BIPS_SWEEP] BIPS_BIG, noise[BIPS_NOISE] BIPS_BIG;
static int16_t flash_up[BIPS_FLASH] BIPS_BIG, flash_down[BIPS_FLASH] BIPS_BIG;
static int16_t hold[BIPS_HOLD_PERIOD] BIPS_BIG;
static bool ready;

/* Balayage linéaire en fréquence de f0 à f1 en `n` trames, sous une fenêtre de Hann */
static void make_sweep(int16_t *out, uint32_t n, double f0, double f1)
{
    const double pi = 3.14159265358979323846, T = (double)n / BIPS_RATE;
    for (uint32_t i = 0; i < n; i++) {
        double t = (double)i / BIPS_RATE;
        double phase = 2.0 * pi * (f0 * t + (f1 - f0) * t * t / (2.0 * T));
        double w = 0.5 - 0.5 * cos(2.0 * pi * (double)i / (double)(n - 1));
        out[i] = (int16_t)lrint(BIPS_PEAK * w * sin(phase));
    }
}

/* Cellule du second ordre (passe-haut ou passe-bas de Butterworth), forme directe transposée */
typedef struct { double b0, b1, b2, a1, a2, z1, z2; } biquad_t;

static void biquad(biquad_t *q, double hz, bool highpass)
{
    const double pi = 3.14159265358979323846, w = 2.0 * pi * hz / BIPS_RATE, c = cos(w), alpha = sin(w) / (2.0 * 0.7071067811865476);
    double a0 = 1.0 + alpha;
    q->b0 = (highpass ? (1.0 + c) / 2.0 : (1.0 - c) / 2.0) / a0;
    q->b1 = (highpass ? -(1.0 + c) : (1.0 - c)) / a0;
    q->b2 = q->b0;
    q->a1 = -2.0 * c / a0;
    q->a2 = (1.0 - alpha) / a0;
    q->z1 = q->z2 = 0;
}

static double run(biquad_t *q, double x)
{
    double y = q->b0 * x + q->z1;
    q->z1 = q->b1 * x - q->a1 * y + q->z2;
    q->z2 = q->b2 * x - q->a2 * y;
    return y;
}

/* Bruit : générateur congruentiel à graine fixe, limité à la bande 500–4000 Hz, fondu aux deux bouts,
 * ramené à la crête voulue. Les filtres partent de zéro : c'est une table, la même partout. Deux passes
 * du même calcul, la première pour trouver la crête : pas de table intermédiaire à garder. */
static void make_noise(void)
{
    const double pi = 3.14159265358979323846;
    double peak = 0;
    for (int pass = 0; pass < 2; pass++) {
        biquad_t hp, lp;
        biquad(&hp, BIPS_NOISE_LOW, true);
        biquad(&lp, BIPS_NOISE_HIGH, false);
        uint32_t x = 0x1975ABCDu;
        for (uint32_t i = 0; i < BIPS_NOISE; i++) {
            x = x * 1664525u + 1013904223u;
            double v = run(&lp, run(&hp, (double)(int32_t)(x >> 8 & 0xFFFF) / 32768.0 - 1.0));
            uint32_t edge = i < BIPS_NOISE - 1 - i ? i : BIPS_NOISE - 1 - i;
            if (edge < BIPS_FADE)
                v *= 0.5 - 0.5 * cos(pi * (double)edge / BIPS_FADE);
            if (!pass) {
                if (fabs(v) > peak)
                    peak = fabs(v);
            } else {
                noise[i] = (int16_t)lrint(v * BIPS_PEAK / peak);
            }
        }
    }
}

void bips_init(void)
{
    if (ready)
        return;
    make_sweep(sweep_up, BIPS_SWEEP, BIPS_SWEEP_LOW, BIPS_SWEEP_HIGH);
    make_sweep(sweep_down, BIPS_SWEEP, BIPS_SWEEP_HIGH, BIPS_SWEEP_LOW);
    make_sweep(flash_up, BIPS_FLASH, BIPS_SWEEP_LOW, BIPS_SWEEP_HIGH);
    make_sweep(flash_down, BIPS_FLASH, BIPS_SWEEP_HIGH, BIPS_SWEEP_LOW);
    make_noise();
    for (uint32_t i = 0; i < BIPS_HOLD_PERIOD; i++)
        hold[i] = (int16_t)lrint(BIPS_HOLD_PEAK * sin(2.0 * 3.14159265358979323846 * i / BIPS_HOLD_PERIOD));
    ready = true;
}

int16_t bips_hold(uint32_t pos, bool loud)
{
    /* tant que les tables ne sont pas faites : zéro */
    return hold[(loud ? (pos % BIPS_HOLD_PERIOD) * BIPS_HOLD_LOUD : pos) % BIPS_HOLD_PERIOD];
}

void bips_flash(uint32_t pos, int16_t *local, int16_t *remote, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        uint32_t p = pos + i;
        bool in = ready && p < BIPS_FLASH;      /* tables pas encore faites : du silence */
        local[i] = in ? flash_up[p] : 0;
        remote[i] = in ? flash_down[p] : 0;
    }
}

void bips_render(uint32_t pos, int16_t *local, int16_t *remote, uint32_t n, bool ear)
{
    if (!ready) {               /* tables pas encore faites : du silence, jamais n'importe quoi */
        memset(local, 0, n * sizeof local[0]);
        memset(remote, 0, n * sizeof remote[0]);
        return;
    }
    for (uint32_t i = 0; i < n; i++) {
        uint32_t p = (pos + i) % BIPS_CYCLE;
        int16_t l = 0, r = 0;
        if (ear) {
            uint32_t s = p % BIPS_EAR_STEP;
            if (p < BIPS_EAR_SWEEPS * BIPS_EAR_STEP) {
                if (s < BIPS_SWEEP)
                    l = r = sweep_up[s];
            } else if (p >= BIPS_EAR_LOCAL && p < BIPS_EAR_LOCAL + BIPS_NOISE) {
                l = noise[p - BIPS_EAR_LOCAL];
            } else if (p >= BIPS_EAR_REMOTE && p < BIPS_EAR_REMOTE + BIPS_NOISE) {
                r = noise[p - BIPS_EAR_REMOTE];
            }
        } else if (p < BIPS_SWEEP) {
            l = sweep_up[p];
            r = sweep_down[p];
        } else if (p >= BIPS_NOISE_LOCAL && p < BIPS_NOISE_LOCAL + BIPS_NOISE) {
            l = noise[p - BIPS_NOISE_LOCAL];
        } else if (p >= BIPS_NOISE_REMOTE && p < BIPS_NOISE_REMOTE + BIPS_NOISE) {
            r = noise[BIPS_NOISE - 1u - (p - BIPS_NOISE_REMOTE)];
        }
        local[i] = l;
        remote[i] = r;
    }
}
