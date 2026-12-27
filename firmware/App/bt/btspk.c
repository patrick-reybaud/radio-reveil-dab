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
static uint32_t wr_on;          /* trames déjà écrites quand la recopie a été lancée : avant, du vieux son */
static uint32_t peer_need;      /* ce qui manque au module pour avoir son avance (btspk_peer_need) */
static TickType_t settle;       /* le module finit de prendre son avance : pas de mesure avant */
#define SETTLE_MS 500
static bool idle;               /* le module ne demande rien (flux en pause, liaison Bluetooth encombrée) */
static TickType_t idle_since;
#define IDLE_MS 60              /* au-delà, il aura laissé fondre ou vidé son avance : on repart comme au départ */
static bool emptied;            /* ce qui manque au module a bondi : il a vidé son anneau (btspk_peer_need) */
#define EMPTIED 2048u           /* la moitié de son avance, d'une demande à la suivante */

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

void btspk_init(void)
{
    if (!coef_ready)
        make_coefs();
}

/* ---------------------------------------------------------------- conversion */

void btspk_enable(bool en)
{
    if (en == on)
        return;
    if (en) {
        btspk_init();       /* déjà fait au démarrage */
        started = false;
        idle = false;
        wr_on = wr;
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
 * Régulateur PI réglé pour une pulsation propre de 2π/120 s, amorti (ζ = 1).
 *
 * La correction n'a plus de pente limitée (20 ppm par seconde jusqu'à la radio 0.16) : cette limite
 * rendait la boucle instable dès qu'elle jouait, c'est-à-dire à chaque départ. Le module prenait
 * d'un coup ses 93 ms d'avance sur celle de la radio, l'écart demandait bien plus de 20 ppm par
 * seconde, et la correction oscillait sans fin entre ses deux butées : le retard du son vers
 * l'enceinte allait et venait de 5 à 390 ms en quelques minutes, et l'enceinte se trouvait par
 * moments sans son. Trois choses à la place : ce que le module prend au départ est mis de côté avant
 * de commencer (btspk_produce), l'intégrale n'accumule pas quand la correction est en butée, et elle
 * est gardée d'une écoute à l'autre, car l'écart d'horloge avec le module ne change pas. La hauteur
 * du son bouge de quelques ppm par seconde en régime établi : inaudible. Essais : tests/btspk. */
#define REG_W (2.0f * 3.14159265f / 120.0f)
#define REG_KI (REG_W * REG_W)
#define REG_KP (2.0f * REG_W)
static float lvl_sum, ppm_f;
static uint32_t lvl_n;

static void regulate(uint32_t level)
{
    TickType_t now = xTaskGetTickCount();
    if ((int32_t)(settle - now) > 0) {
        /* le module prend son avance : l'avance de la radio fond d'autant, ce n'est pas une dérive */
        last_reg = now;
        lvl_sum = 0;
        lvl_n = 0;
        return;
    }
    lvl_sum += (float)level;
    lvl_n++;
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
    const float lim = MAX_PPM * 1e-6f / REG_KI;
    float want = (REG_KP * err + REG_KI * integ) * 1e6f;
    /* en butée, l'intégrale n'accumule pas dans le sens qui l'y enfonce */
    if (!(want >= MAX_PPM && err > 0) && !(want <= -MAX_PPM && err < 0))
        integ += err * dt;
    if (integ > lim)
        integ = lim;
    if (integ < -lim)
        integ = -lim;
    ppm_f = (REG_KP * err + REG_KI * integ) * 1e6f;
    if (ppm_f > MAX_PPM)
        ppm_f = MAX_PPM;
    if (ppm_f < -MAX_PPM)
        ppm_f = -MAX_PPM;
    ppm = (int32_t)lroundf(ppm_f);
}

void btspk_peer_need(uint32_t frames)
{
    if (frames > BTSPK_PEER_AHEAD)
        frames = BTSPK_PEER_AHEAD;
    if (frames >= peer_need + EMPTIED)
        emptied = true;
    peer_need = frames;
}

/* (Re)départ de la conversion à la trame `w` : la radio garde TARGET trames d'avance, plus ce que
 * le module va prendre d'un coup pour la sienne */
static void restart(uint32_t w, uint32_t ahead)
{
    ipos = w - ahead;
    frac = 0;
    lvl_sum = 0;
    lvl_n = 0;
    /* la correction repart de ce que l'écoute précédente avait trouvé : l'écart d'horloge avec le
     * module est le même */
    ppm_f = REG_KI * integ * 1e6f;
    ppm = (int32_t)lroundf(ppm_f);
    last_reg = xTaskGetTickCount();
    settle = last_reg + pdMS_TO_TICKS(SETTLE_MS);
}

uint32_t btspk_produce(int16_t *dst, uint32_t max)
{
    if (!on)
        return 0;
    uint32_t w = wr;
    /* trames d'entrée que le module va prendre d'un coup pour son avance */
    uint32_t ahead = TARGET + (uint32_t)((uint64_t)peer_need * 48000u / 44100u);
    TickType_t now = xTaskGetTickCount();
    if (started && w - ipos > 3 * TARGET) {
        /* Rien n'a été pris depuis longtemps (flux en pause, liaison occupée par un fichier) :
         * l'anneau a pu se remplir, et la recopie cesser d'y écrire. Ce qu'il contient est vieux :
         * on repart du son joué à partir de maintenant, comme au départ. */
        started = false;
        wr_on = w;
    }
    /* Le module va reprendre son avance d'un coup : il ne demandait plus rien depuis un moment et
     * redemande du son (flux mis en pause par l'enceinte, liaison Bluetooth encombrée), ou ce qui
     * lui manque vient de bondir (il a vidé son anneau à la reprise du flux). On repart comme au
     * départ, avec ce qu'il faut de côté : sinon ce serait pris sur l'avance de la radio, et la
     * correction irait en butée une demi-minute. Le son gardé depuis `wr_on` est récent : pas
     * d'attente. */
    if (!max) {
        if (!idle) {
            idle = true;
            idle_since = now;
        }
    } else {
        if (idle && (now - idle_since) * portTICK_PERIOD_MS >= IDLE_MS)
            started = false;
        idle = false;
    }
    if (emptied) {
        emptied = false;
        started = false;
    }
    if (!started) {
        /* départ : on attend ce son-là, joué depuis que la recopie est lancée, puis on lit avec ce
         * retard (ce qui précède dans l'anneau date de l'écoute d'avant) */
        if (w - wr_on < ahead + TAPS)
            return 0;
        restart(w, ahead);
        started = true;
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
    if (n < max && (int32_t)(w - (ipos + TAPS / 2 + 1)) < 0) {
        /* À sec : la radio n'a plus de son d'avance, sa sortie audio s'est arrêtée un instant (codec
         * relancé). On repart comme au départ dès que le son revient, plutôt que de laisser la
         * correction refaire l'avance à sa butée, ce qui prenait plus d'une minute. */
        started = false;
        wr_on = w;
        return n;
    }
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
