#include "btspk.h"

#include <math.h>
#include <string.h>

#include "FreeRTOS.h"
#include "audio_out.h"
#include "log.h"
#include "stm32h7xx_hal.h"
#include "task.h"

#define RING 32768u             /* 0,68 s à 48 kHz ; puissance de 2 : les index peuvent faire le tour */
#define TARGET 4800u            /* 100 ms d'avance visés entre la sortie audio et la conversion */
#define TAPS 32
#define PHASES 512              /* interpolées deux à deux : bruit d'interpolation sous -65 dB jusqu'à 18 kHz */
#define CUTOFF 0.84f            /* fraction de la demi-fréquence d'entrée (24 kHz) : 20 kHz */
#define KAISER_BETA 8.0f
#define MAX_PPM 3000            /* écart vu sur la carte : -900 à -980 ppm, avec les deux piles du modem */

#ifndef BTSPK_SDRAM   /* l'essai sur le poste (tests/btspk) le remplace */
#define BTSPK_SDRAM __attribute__((section(".sdram"), aligned(32)))
#endif
static int16_t ring[RING * 2] BTSPK_SDRAM;
static volatile uint32_t wr;    /* trames écrites (interruption de la sortie audio) */
static uint32_t ipos;           /* trame d'entrée sous le point de sortie courant */
static float frac;              /* position du point de sortie entre ipos et ipos + 1 */
static float coef[PHASES + 1][TAPS] BTSPK_SDRAM;   /* 65 Ko : en SDRAM, la mémoire interne est comptée */
static bool coef_ready;
static volatile bool on;
static bool started;
static float integ;
static int32_t ppm;
static uint32_t out_frames;
static volatile uint32_t overruns;
static TickType_t last_reg;

/* ---------------------------------------------------------------- recopie (interruption) */

static void tap(const int16_t *pcm, uint32_t n)
{
    /* La conversion lit les trames à partir de ipos - TAPS / 2 : on n'écrase pas plus loin */
    uint32_t keep = ipos - TAPS / 2;
    if (started && wr - keep + n > RING) {
        overruns += n;
        return;
    }
    uint32_t w = wr;
    for (uint32_t i = 0; i < n; i++, w++) {
        int16_t *d = &ring[(w % RING) * 2];
        d[0] = pcm[2 * i];
        d[1] = pcm[2 * i + 1];
    }
    __DMB();
    wr = w;
}

/* ---------------------------------------------------------------- filtre */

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
    const float pi = 3.14159265358979f, half = TAPS / 2.0f, i0b = bessel_i0(KAISER_BETA);
    for (int p = 0; p <= PHASES; p++) {
        float sum = 0;
        for (int j = 0; j < TAPS; j++) {
            /* écart, en trames d'entrée, entre le point de sortie et la trame j */
            float t = (float)(j - (TAPS / 2 - 1)) - (float)p / PHASES;
            float x = pi * CUTOFF * t;
            float sinc = fabsf(x) < 1e-6f ? 1.0f : sinf(x) / x;
            float u = t / half;
            float w = fabsf(u) >= 1.0f ? 0.0f : bessel_i0(KAISER_BETA * sqrtf(1.0f - u * u)) / i0b;
            coef[p][j] = sinc * w;
            sum += coef[p][j];
        }
        for (int j = 0; j < TAPS; j++)
            coef[p][j] /= sum;   /* gain unité en continu */
    }
    coef_ready = true;
}

/* ---------------------------------------------------------------- conversion */

void btspk_enable(bool en)
{
    if (en == on)
        return;
    if (en) {
        if (!coef_ready)
            make_coefs();
        started = false;
        on = true;
        audio_out_tap(tap);
        LOG("btspk", "son envoyé vers l'enceinte");
    } else {
        audio_out_tap(NULL);
        on = false;
        LOG("btspk", "fin de l'envoi vers l'enceinte");
    }
}

/* Corrige le rapport de conversion pour garder TARGET trames d'avance : si l'avance grandit,
 * l'ESP32 consomme moins vite que la radio ne joue, on convertit plus de trames d'entrée par
 * trame de sortie.
 *
 * L'avance est moyennée sur une seconde : la sortie audio l'augmente par blocs de 480 trames
 * toutes les 10 ms, une mesure instantanée ferait sauter la correction, donc la hauteur du son.
 * Régulateur PI réglé pour une pulsation propre de 2π/120 s, amorti (ζ = 1) ; la correction
 * varie au plus de 20 ppm par seconde. Il reste un petit cycle dû aux blocs (±50 ppm au plus,
 * trois millièmes de demi-ton) : inaudible. Essai sur le poste : tests/btspk. */
#define REG_W (2.0f * 3.14159265f / 120.0f)
static float lvl_sum, ppm_f;
static uint32_t lvl_n;

static void regulate(uint32_t level)
{
    lvl_sum += (float)level;
    lvl_n++;
    TickType_t now = xTaskGetTickCount();
    uint32_t dt_ms = (now - last_reg) * portTICK_PERIOD_MS;
    if (dt_ms < 1000)
        return;
    last_reg = now;
    float mean = lvl_sum / (float)lvl_n, dt = (float)dt_ms / 1000.0f;
    lvl_sum = 0;
    lvl_n = 0;
    if (dt > 2.0f)
        dt = 2.0f;   /* reprise après une longue absence d'appels : pas d'à-coup */
    float err = (mean - (float)TARGET) / 48000.0f;    /* secondes d'avance en trop */
    integ += err * dt;
    const float ki = REG_W * REG_W, kp = 2.0f * REG_W, lim = MAX_PPM * 1e-6f / ki;
    if (integ > lim)
        integ = lim;
    if (integ < -lim)
        integ = -lim;
    float want = (kp * err + ki * integ) * 1e6f, d = want - ppm_f;
    if (d > 20.0f)
        d = 20.0f;
    if (d < -20.0f)
        d = -20.0f;
    ppm_f += d;
    if (ppm_f > MAX_PPM)
        ppm_f = MAX_PPM;
    if (ppm_f < -MAX_PPM)
        ppm_f = -MAX_PPM;
    ppm = (int32_t)lroundf(ppm_f);
}

uint32_t btspk_produce(int16_t *dst, uint32_t max)
{
    if (!on)
        return 0;
    uint32_t w = wr;
    if (!started) {
        /* départ : on attend TARGET trames, puis on lit avec ce retard */
        if (w < TARGET + TAPS)
            return 0;
        ipos = w - TARGET;
        frac = 0;
        integ = 0;
        ppm = 0;
        ppm_f = 0;
        lvl_sum = 0;
        lvl_n = 0;
        last_reg = xTaskGetTickCount();
        started = true;
    }
    if (w - ipos > 3 * TARGET) {
        /* la radio a joué sans que l'enceinte prenne le son (pause du flux, veille) : on
         * repart avec le retard visé plutôt que de rattraper lentement */
        ipos = w - TARGET;
        frac = 0;
        lvl_sum = 0;
        lvl_n = 0;
    }
    const float step = 48000.0f / 44100.0f * (1.0f + ppm_f * 1e-6f);
    uint32_t n = 0;
    while (n < max) {
        /* il faut les trames ipos - TAPS/2 + 1 … ipos + TAPS/2 */
        if ((int32_t)(w - (ipos + TAPS / 2 + 1)) < 0)
            break;
        float ph = frac * PHASES;
        int p0 = (int)ph;
        float b = ph - (float)p0, a = 1.0f - b;
        const float *c0 = coef[p0], *c1 = coef[p0 + 1];
        float l = 0, r = 0;
        uint32_t k = ipos - (TAPS / 2 - 1);
        for (int j = 0; j < TAPS; j++, k++) {
            float c = a * c0[j] + b * c1[j];
            const int16_t *s = &ring[(k % RING) * 2];
            l += c * (float)s[0];
            r += c * (float)s[1];
        }
        dst[2 * n] = (int16_t)(l > 32767.0f ? 32767 : l < -32768.0f ? -32768 : lrintf(l));
        dst[2 * n + 1] = (int16_t)(r > 32767.0f ? 32767 : r < -32768.0f ? -32768 : lrintf(r));
        n++;
        frac += step;
        uint32_t adv = (uint32_t)frac;
        ipos += adv;
        frac -= (float)adv;
    }
    out_frames += n;
    regulate(w - ipos);
    return n;
}

void btspk_stats(btspk_stats_t *s)
{
    s->on = on;
    s->level = on && started ? wr - ipos : 0;
    s->ppm = ppm;
    s->out_frames = out_frames;
    s->in_frames = wr;
    s->overruns = overruns;
}
