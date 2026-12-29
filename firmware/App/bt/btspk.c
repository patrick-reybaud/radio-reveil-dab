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
/* Phases du filtre, interpolées deux à deux. 64 suffisent : l'erreur d'interpolation reste sous -75 dB à
 * 18 kHz, et tests/btspk mesure la même pureté qu'avec 512, au dixième de décibel. Jusqu'à la radio 0.19, 512 phases : une
 * table de 65 Ko, logée en SDRAM faute de place, dont chaque trame convertie lisait deux lignes prises au
 * hasard. Le cache du processeur (16 Ko) n'en gardait rien : seize lectures de la SDRAM par trame, un
 * cinquième de seconde par seconde de son, et le double pendant que l'écran se redessine (il lit son image
 * dans cette même mémoire). La tâche de liaison n'avait alors plus le temps de porter le son de l'enceinte
 * et celui du téléphone ensemble : coupures dès qu'on touchait l'écran (poste du 28/12/2026). */
#define PHASES 64
#define CUTOFF 0.84f            /* fraction de la demi-fréquence d'entrée (24 kHz) : 20 kHz */
#define KAISER_BETA 8.0f
#define MAX_PPM 3000            /* écart vu sur la carte : -900 à -980 ppm, avec les deux piles du modem */

#ifndef BTSPK_SDRAM   /* l'essai sur le poste (tests/btspk) le remplace */
#define BTSPK_SDRAM __attribute__((section(".sdram"), aligned(32)))
#define BTSPK_DTCM __attribute__((section(".dtcm"), aligned(32)))
#else
#define BTSPK_DTCM
#endif
static int16_t ring[RING * 2] BTSPK_SDRAM;
static volatile uint32_t wr;    /* trames écrites (interruption de la sortie audio) */
static uint32_t ipos;           /* trame d'entrée sous le point de sortie courant */
static float frac;              /* position du point de sortie entre ipos et ipos + 1 */
/* 8 Ko, en mémoire DTCM : lue à chaque trame, sans attente et sans passer par le cache (le reste de la
 * mémoire interne est plein à 4 Ko près) */
static float coef[PHASES + 1][TAPS] BTSPK_DTCM;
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
#define IDLE_MS 60              /* au-delà, on regarde ce qu'il fait du son resté ici pendant ce temps (watching) */
static bool emptied;            /* ce qui manque au module a bondi : il a vidé son anneau (btspk_peer_need) */
#define EMPTIED 2048u           /* la moitié de son avance, d'une demande à la suivante */
/* Reprise après un silence du module. Pendant qu'il ne demandait rien, la radio a continué de jouer : ce son
 * est resté ici, en plus de l'avance. Deux cas, que rien ne distingue au moment de la reprise :
 *   - la liaison Bluetooth était bloquée. Le module doit à l'enceinte tout ce temps-là, une demi-seconde au
 *     plus (bt.c, tx_timer_cb), et le lui envoie ensuite d'un trait, plus vite qu'il ne se joue. Ce son en
 *     trop est exactement ce qu'il vient chercher : il faut le lui donner, sans rien sauter ;
 *   - le module a laissé tomber ce temps-là (son suspendu pendant qu'un téléphone se relie) et reprend à la
 *     cadence ordinaire. Ce son en trop est du vieux son : il faut repartir comme au départ.
 * Jusqu'à la radio 0.19, on repartait toujours comme au départ. Dans le premier cas, le plus fréquent, la
 * radio sautait donc ce son, puis le module venait prendre son dû sur l'avance de la radio : le retard vers
 * l'enceinte tombait de la durée du blocage (190 ms devenaient 110 après 80 ms de blocage), et mettait des
 * dizaines de secondes à revenir, à 0,3 % par seconde. Poste et enceinte ne jouaient plus ensemble après
 * chaque coupure (poste du 28/12/2026 ; banc tests/btveille, test_son).
 * On regarde donc : tant que ce son en trop fond (le module le prend), on le lui donne, correction gelée ;
 * s'il ne fond pas en 200 ms, c'est du vieux son, et on repart comme au départ. */
static bool watching;
static TickType_t watch_at;
static uint32_t watch_level;
#define WATCH_STEP_MS 200
#define WATCH_FALL 1500u        /* en 200 ms, un module qui rattrape en prend plus de 4000 ; ne rattrape pas : aucune */
#define WATCH_NEAR 1440u        /* à 30 ms de l'avance visée : il n'y a plus rien en trop */
/* Le même regard, sans que le module ait cessé de demander. Quand il est occupé ailleurs (son Wi-Fi démarre),
 * la liaison tient mais porte moins de son qu'il ne s'en joue : son avance fond, il envoie du silence à
 * l'enceinte, et le son qu'il n'a pas pris reste ici. À la reprise il refait son avance, pas plus : il n'a rien
 * rattrapé, le silence est joué. Ce qui reste ici en trop était alors joué en retard, et la correction mettait
 * une demi-minute à le résorber, à 0,3 % par seconde : poste et enceinte ne jouaient plus ensemble tout ce temps
 * (poste du 29/12/2026 : 63 ms de silence à l'allumage du Wi-Fi ; banc tests/btveille, test_son, 3). Jusqu'à la
 * radio 0.20.1, ce son en trop n'était regardé qu'après un silence du module, ou sauté quand ce qui lui manque
 * bondissait d'une demande à la suivante, ce qui n'arrive pas quand la liaison ralentit sans s'arrêter. Dès
 * qu'il y a 40 ms de trop ici, on regarde donc s'il fond ; sinon il est sauté.
 * Seulement si le module a vidé son anneau entre-temps (ce qui lui manque a atteint toute son avance) : c'est
 * le signe qu'il a joué du silence. Sans cela le son en trop vient d'un blocage de sa liaison Bluetooth, anneau
 * plein : il le doit à l'enceinte et viendra le chercher, parfois lentement, et le sauter faisait tomber le
 * retard de 39 ms pour vingt secondes ; ou d'une liaison retenue 40 ms de temps en temps, et le regard,
 * relancé à chaque fois, empêchait la correction de tourner (relecture du 29/12/2026). */
#define WATCH_START 1920u
#define WATCH_EMPTY (BTSPK_PEER_AHEAD - 240u)   /* à un paquet près de toute son avance */
static bool peer_empty;         /* il a vidé son anneau depuis qu'il y a du son en trop ici */
/* La sortie audio de la radio s'est arrêtée (codec relancé : la station change de fréquence d'échantillonnage)
 * et la conversion s'est trouvée à sec : quand, pour la liaison (btspk_dry_age_ms) */
static TickType_t dry_at;
static bool dry_ever;
/* Le module ne peut pas devoir plus d'une demi-seconde (24000 trames à 48 kHz) : ce qui reste ici au-delà,
 * avance comprise, est vieux quoi qu'il arrive. Pendant un long silence du module, seul ce son-là, le plus
 * récent, est gardé (l'anneau en tient 680 ms). */
#define KEEP (TARGET + 24000u)
#define STALE (KEEP + 2400u)
static uint32_t ov_seen;        /* blocs que la recopie n'a pas pu écrire, au dernier regard */
static bool jumped;             /* du son a été sauté ici depuis la dernière demande : ce qui était converti d'avance date d'avant */
/* Pour le journal : pourquoi la conversion repart comme au départ, et ce qu'elle saute ou rejoue alors. Les six
 * premières fois depuis la connexion de l'enceinte, puis une sur seize. (Poste du 29/12/2026 : le journal ne
 * disait rien de ce que la radio avait fait du son pendant et après une interruption.) */
static const char *why;
static uint32_t restarts;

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
        watching = jumped = false;
        peer_empty = false;
        dry_ever = false;
        why = NULL;
        restarts = 0;
        ov_seen = overruns;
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
    bool quiet = idle && (now - idle_since) * portTICK_PERIOD_MS >= IDLE_MS;
    if ((int32_t)(settle - now) > 0 || watching || quiet) {
        /* le module prend son avance, ne prend plus rien depuis un moment, ou reprend ce qu'il doit après un
         * blocage : l'avance de la radio fond ou gonfle d'autant, ce n'est pas une dérive */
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
    if (frames >= WATCH_EMPTY)
        peer_empty = true;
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
    uint32_t ov = overruns;
    if (started && ov != ov_seen) {
        /* La conversion n'a pas été appelée depuis longtemps (liaison occupée par un fichier) : l'anneau
         * s'est rempli, et la recopie a cessé d'y écrire. Ce qu'il contient est vieux : on repart du
         * son joué à partir de maintenant, comme au départ. */
        started = false;
        watching = false;
        wr_on = w;
        why = "la liaison n'a rien porté, l'anneau de la radio a débordé";
    } else if (started && w - ipos > STALE) {
        /* Le module ne prend plus rien depuis longtemps (liaison Bluetooth bloquée, son suspendu) : on ne
         * garde que le son le plus récent, ce qu'il peut devoir à l'enceinte plus l'avance. S'il ne vient
         * pas le chercher à la reprise, il sera jeté (watching). */
        ipos = w - KEEP;
        jumped = true;
    }
    ov_seen = ov;
    /* Le module va reprendre son avance d'un coup : ce qui lui manque vient de bondir (il a vidé son
     * anneau à la reprise du flux). On repart comme au départ, avec ce qu'il faut de côté : sinon ce
     * serait pris sur l'avance de la radio, et la correction irait en butée une demi-minute. Le son
     * gardé depuis `wr_on` est récent : pas d'attente. Quand il redemande du son après un silence
     * sans avoir rien vidé, on regarde d'abord ce qu'il fait de celui qui est resté ici (watching). */
    if (!max) {
        if (!idle) {
            idle = true;
            idle_since = now;
        }
    } else {
        if (idle && started && (now - idle_since) * portTICK_PERIOD_MS >= IDLE_MS) {
            /* il redemande du son après un silence : que fait-il de ce qui est resté ici ? (plus haut)
             * (au plus ce qu'il peut devoir : le reste, entre deux regards, est déjà de trop) */
            if (w - ipos > KEEP)
                ipos = w - KEEP;
            watching = true;
            watch_at = now;
            watch_level = w - ipos;
        }
        idle = false;
        jumped = false;         /* (la liaison a regardé btspk_restarting() avant cette demande) */
    }
    if (emptied) {
        emptied = false;
        if (started)
            why = "le module a vidé son avance";
        started = false;
        watching = false;
    }
    /* du son en trop ici alors qu'il demande toujours, et qu'il a vidé son anneau (plus haut, WATCH_START). Au
     * départ aussi : il prend alors son avance en 100 ms, et le regard s'arrête de lui-même. */
    if (started && w - ipos <= TARGET + WATCH_NEAR)
        peer_empty = false;             /* plus rien en trop : ce qu'il a vidé est refait */
    if (started && !watching && max && peer_empty && w - ipos > TARGET + WATCH_START) {
        watching = true;
        watch_at = now;
        watch_level = w - ipos;
    }
    if (watching && started) {
        uint32_t level = w - ipos;
        if (level <= TARGET + WATCH_NEAR) {
            watching = false;           /* plus rien en trop : la correction reprend */
            last_reg = now;
        } else if ((now - watch_at) * portTICK_PERIOD_MS >= WATCH_STEP_MS) {
            if (level + WATCH_FALL > watch_level) {
                started = false;        /* il ne le prend pas : du vieux son, on repart comme au départ */
                watching = false;
                why = "le module n'a pas repris le son resté ici";
            } else {
                watch_at = now;
                watch_level = level;
            }
        }
    }
    if (!started) {
        /* départ : on attend ce son-là, joué depuis que la recopie est lancée, puis on lit avec ce
         * retard (ce qui précède dans l'anneau date de l'écoute d'avant) */
        if (w - wr_on < ahead + TAPS)
            return 0;
        if (why) {
            int32_t skip = (int32_t)(w - ahead - ipos);         /* trames sautées ; négatif : rejouées */
            if (restarts < 6 || restarts % 16u == 0)
                LOG("btspk", "le son vers l'enceinte repart (%s) : %ld ms %s, %lu fois depuis sa connexion", why,
                    (long)((skip < 0 ? -skip : skip) / 48), skip < 0 ? "rejoués" : "sautés", (unsigned long)restarts + 1u);
            restarts++;
            why = NULL;
        }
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
        why = "la sortie audio de la radio s'est arrêtée";
        dry_at = now;
        dry_ever = true;
        return n;
    }
    regulate(w - ipos);
    return n;
}

uint32_t btspk_dry_age_ms(void)
{
    return dry_ever ? (uint32_t)(xTaskGetTickCount() - dry_at) * portTICK_PERIOD_MS : UINT32_MAX;
}

bool btspk_restarting(void)
{
    /* les mêmes raisons que dans btspk_produce() ; pas le simple silence du module : au retour d'un blocage
     * de la liaison Bluetooth, le son converti d'avance est la suite du flux, comme celui resté ici */
    return !on || !started || emptied || jumped || overruns != ov_seen;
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
