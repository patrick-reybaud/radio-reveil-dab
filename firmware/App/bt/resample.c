#include "resample.h"

#include <math.h>
#include <string.h>

#define PHASES 160
#define STEP 147
#define CUTOFF 0.95f       /* en fraction de la demi-fréquence d'entrée (22,05 kHz) : 20,9 kHz */
#define KAISER_BETA 9.0f

static float coef[PHASES][RS_TAPS];
static int coef_ready;

/* Fonction de Bessel modifiée d'ordre 0 (fenêtre de Kaiser) */
static float bessel_i0(float x)
{
    float sum = 1.0f, term = 1.0f, q = x * x / 4.0f;
    for (int k = 1; k < 30; k++) {
        term *= q / (float)(k * k);
        sum += term;
    }
    return sum;
}

static void make_coefs(void)
{
    const float pi = 3.14159265358979f, half = RS_TAPS / 2.0f;
    float i0b = bessel_i0(KAISER_BETA);
    for (int p = 0; p < PHASES; p++) {
        float sum = 0;
        for (int j = 0; j < RS_TAPS; j++) {
            /* distance, en trames d'entrée, entre le point de sortie et la trame j */
            float t = (float)(j - (RS_TAPS / 2 - 1)) - (float)p / PHASES;
            float x = pi * CUTOFF * t;
            float sinc = fabsf(x) < 1e-6f ? 1.0f : sinf(x) / x;
            float u = t / half;
            float w = fabsf(u) >= 1.0f ? 0.0f : bessel_i0(KAISER_BETA * sqrtf(1.0f - u * u)) / i0b;
            coef[p][j] = CUTOFF * sinc * w;
            sum += coef[p][j];
        }
        for (int j = 0; j < RS_TAPS; j++)
            coef[p][j] /= sum;   /* gain unité en continu, quelle que soit la phase */
    }
    coef_ready = 1;
}

void rs441_init(rs441_t *r)
{
    if (!coef_ready)
        make_coefs();
    memset(r, 0, sizeof *r);
}

static inline int16_t sat16(float v)
{
    return (int16_t)(v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : lrintf(v));
}

uint32_t rs441_process(rs441_t *r, const int16_t *in, uint32_t n, int16_t *out)
{
    uint32_t made = 0;
    for (uint32_t i = 0; i < n; i++) {
        memmove(r->hist[1], r->hist[0], sizeof r->hist - sizeof r->hist[0]);
        r->hist[0][0] = in[2 * i];
        r->hist[0][1] = in[2 * i + 1];
        /* La trame « centrale » est hist[RS_TAPS / 2] ; les sorties tombent entre elle et la
         * suivante, à phase / 160 de trame. */
        while (r->phase < PHASES) {
            const float *c = coef[r->phase];
            float l = 0, rr = 0;
            for (int j = 0; j < RS_TAPS; j++) {
                l += c[j] * (float)r->hist[RS_TAPS - 1 - j][0];
                rr += c[j] * (float)r->hist[RS_TAPS - 1 - j][1];
            }
            out[2 * made] = sat16(l);
            out[2 * made + 1] = sat16(rr);
            made++;
            r->phase += STEP;
        }
        r->phase -= PHASES;
    }
    return made;
}
