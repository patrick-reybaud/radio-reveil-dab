#include "audio_out.h"

#include <math.h>
#include <string.h>

#include "FreeRTOS.h"
#include "amp.h"
#include "bips.h"
#include "eq.h"
#include "i2c_bus.h"
#include "log.h"
#include "stm32h747i_discovery_audio.h"
#include "task.h"

#define DMA_FRAMES 480                       /* 10 ms par moitié à 48 kHz */
#define RING_FRAMES (48000 * 2)              /* 2 s */

/* PLL2 : 25 MHz / 25 = 1 MHz × (344 + 524/8192) = 344,064 MHz ; P = 7 → 49,152 MHz = 1024 × 48 kHz */
#define PLL2_N 344
#define PLL2_FRACN_NOMINAL 524
#define FRACN_PER_PPM (344.064 * 8192.0 / 1e6 / 1.0)  /* unités FRACN pour 1 ppm ≈ 2,82 */
#define MAX_PPM 150

static int16_t dma_buf[2][DMA_FRAMES * 2] __attribute__((section(".dma_buffers"), aligned(32)));
static int16_t ring[RING_FRAMES * 2] __attribute__((section(".sdram"), aligned(32)));
static volatile uint32_t ring_rd, ring_wr;   /* en trames, modulo 2^32 */

static volatile int32_t gain_target = 0, gain_cur = 0;   /* Q15 */

#define OV_FRAMES 9600   /* 200 ms */
static int16_t ov_ring[OV_FRAMES * 2] __attribute__((section(".sdram"), aligned(32)));
static volatile uint32_t ov_rd, ov_wr;
static volatile int32_t ov_gain;      /* Q15 */
static volatile uint32_t underruns;
static bool had_data;
static uint32_t rate = 48000;
static int32_t ppm_now;
static float integ;
static bool running;
static volatile bool want_on = true;   /* état voulu par audio_out_power() */

/* Son de touche : « tic » de 12 ms à 2 kHz amorti, mixé par-dessus la sortie. Son niveau suit le
 * volume d'écoute, avec la même courbe : il garde la même place par rapport à la radio, discret à
 * bas volume, encore audible quand elle joue fort. Crête CLICK_AMPL (-10 dBFS) au volume 100, soit
 * une dizaine de décibels au-dessus du niveau moyen d'une émission. */
#define CLICK_FRAMES 576
#define CLICK_AMPL 10000.0f
static int16_t click_wave[CLICK_FRAMES];
static volatile uint32_t click_pos = CLICK_FRAMES;
static volatile int32_t click_gain;     /* Q15, fixé au départ de chaque son */

/* Recopie vers l'enceinte Bluetooth et silence du haut-parleur du poste (btspk.c, btctl.c).
 * La recopie a son propre gain, plus doux que celui du haut-parleur : l'enceinte a son volume à
 * elle, et la courbe du poste (-50 dB à 0 dB) la laissait presque muette à mi-volume. */
static void (*volatile tap_fn)(const int16_t *, uint32_t);
static volatile bool mute_internal;
/* Poste et enceinte ensemble : retard du haut-parleur du poste (1 s au plus) et partage des voies */
#define DUO_RING 65536u
static int16_t duo_ring[DUO_RING * 2] __attribute__((section(".sdram"), aligned(32)));
static duo_t duo;
static duo_mode_t duo_mode;
static uint16_t duo_ms;
static volatile int32_t duo_att_local = 32768, duo_att_remote = 32768;      /* Q15 : volume propre à chaque côté */
static volatile int32_t duo_tap_target;     /* Q15 : gain de l'enceinte quand elle joue avec le poste */
static uint8_t duo_local_tenths, duo_remote_tenths;     /* l'équilibre demandé (audio_out_duo_volumes) */
static bool duo_ringing;
/* Bips de mesure : position dans la suite (négative pendant le silence de départ), et sa fin. Seule
 * l'interruption les écrit ; une tâche dépose une demande (numéro et nombre de cycles), qu'elle prend au
 * bloc suivant. */
#define BIPS_LEAD ((int32_t)BIPS_RATE)
static volatile int32_t bips_pos, bips_end;
static volatile uint32_t bips_req, bips_seen;
static volatile int32_t bips_gain_local, bips_gain_remote;      /* Q15 : leur niveau, de chaque côté */
static volatile bool bips_ear;          /* essai à l'oreille : ceux du poste passent par son retard */
static int16_t bips_local[DMA_FRAMES] __attribute__((section(".sdram"), aligned(32)));    /* la mémoire interne est comptée */
static int16_t bips_remote[DMA_FRAMES] __attribute__((section(".sdram"), aligned(32)));

/* Mesure par les micros du module (bt/duoctl.h) : un silence, demandé et levé par une tâche, et dedans des
 * bips éclair, demandés un par un. Comme pour les bips, seule l'interruption écrit les positions.
 * `flash_pos` : trames depuis le début du silence ; FLASH_IDLE : pas de silence. `flash_beep` : position dans
 * le bip en cours, -1 sans bip. */
#define FLASH_IDLE INT32_MAX
#define FLASH_MAX (30 * (int32_t)BIPS_RATE)     /* trente secondes : un silence oublié se lève de lui-même */
static volatile bool flash_mute;        /* le silence est demandé (tâche) */
static volatile bool flash_expired;     /* il a duré trop longtemps : levé d'office, jusqu'à ce que la tâche le retire */
static volatile int32_t flash_pos = FLASH_IDLE, flash_beep = -1;
static volatile uint32_t flash_req, flash_seen;
static int32_t flash_gate = 32768;      /* Q15 : le haut-parleur du poste, après son retard (interruption seule) */
/* Le son qui tient l'enceinte éveillée tant qu'elle ne reçoit rien d'autre que des bips (bips_hold) : inaudible,
 * ou celui de recours, qui s'entend (audio_out_hold_loud). Il monte et descend en fondu d'un bloc, et l'un
 * descend avant que l'autre ne monte : jamais de marche dans le son, qui s'entendrait, elle. */
static uint32_t hold_pos;               /* sa position (interruption seule) */
static int32_t hold_gain;               /* Q15 (interruption seule) */
static bool hold_is_loud;               /* celui qui joue est celui de recours (interruption seule) */
static volatile bool hold_loud;         /* celui de recours est demandé (tâche) */
/* L'enceinte attend sa mesure : elle ne reçoit ni le programme ni les sonneries, seulement les bips (tâche) */
static volatile bool tap_hold;

/* Des bips sont demandés ou en cours (depuis une tâche) */
static bool bips_active(void)
{
    uint32_t rq = bips_req;
    return rq != bips_seen ? (rq & 0xFFu) != 0 : bips_pos < bips_end;
}
static bool flash_busy(void)
{
    return (flash_mute && !flash_expired) || flash_req != flash_seen || flash_pos != FLASH_IDLE;
}
/* Ampli du haut-parleur (amp.c) : le son ne lui parvient que « porte » ouverte, en fondu */
static volatile bool amp_open;
static int32_t amp_gain;            /* Q15, lu et écrit dans l'interruption DMA seulement */
#define AMP_RAMP_STEP 14            /* par trame : 0 à 1 en 50 ms */
#define CLICK_HOLD_MS 4000          /* ampli gardé allumé après un son de touche */
static volatile int32_t tap_gain_target, tap_gain_cur;   /* Q15 */
static volatile uint8_t tap_volume;
static volatile bool tap_full;      /* l'enceinte est réglée à son propre maximum (audio_out_tap_full) */
static int16_t tap_buf[DMA_FRAMES * 2];

/* Égaliseur du haut-parleur (eq.h) : réglages de l'utilisateur et volume, dont dépend la compensation
 * à bas volume. Les filtres sont recalculés quand l'un d'eux ou la fréquence de sortie change. */
static eq_user_t eq_user;
static uint8_t eq_volume;
/* Recherche du bruit de fond (ui_bruit.c) : rien n'est envoyé au haut-parleur, ampli allumé */
static volatile bool test_silence;

static void eq_apply(void)
{
    /* Appelée par plusieurs tâches (radio pour le volume et la fréquence, interface pour les
     * réglages) : une à la fois. L'ordonnanceur est suspendu le temps du calcul, une centaine de
     * microsecondes ; les interruptions, elles, ne sont pas masquées (la liaison avec le modem
     * tient à leur ponctualité), et celle du son ne lit que le jeu de filtres déjà complet. */
    vTaskSuspendAll();
    eq_set(&eq_user, eq_volume, rate);
    xTaskResumeAll();
}

void audio_out_eq(const eq_user_t *u)
{
    eq_user = *u;
    eq_apply();
}

void audio_out_silence(bool on)
{
    test_silence = on;
}

HAL_StatusTypeDef MX_SAI1_ClockConfig(SAI_HandleTypeDef *hsai, uint32_t SampleRate)
{
    (void)hsai;
    (void)SampleRate;
    RCC_PeriphCLKInitTypeDef clk = {0};
    clk.PeriphClockSelection = RCC_PERIPHCLK_SAI1;
    clk.Sai1ClockSelection = RCC_SAI1CLKSOURCE_PLL2;
    clk.PLL2.PLL2M = 25;
    clk.PLL2.PLL2N = PLL2_N;
    clk.PLL2.PLL2FRACN = PLL2_FRACN_NOMINAL;
    clk.PLL2.PLL2P = 7;
    clk.PLL2.PLL2Q = 1;
    clk.PLL2.PLL2R = 1;
    clk.PLL2.PLL2RGE = RCC_PLL2VCIRANGE_0;
    clk.PLL2.PLL2VCOSEL = RCC_PLL2VCOMEDIUM;
    return HAL_RCCEx_PeriphCLKConfig(&clk);
}

static void set_ppm(int32_t ppm)
{
    if (ppm > MAX_PPM)
        ppm = MAX_PPM;
    if (ppm < -MAX_PPM)
        ppm = -MAX_PPM;
    if (ppm == ppm_now)
        return;
    ppm_now = ppm;
    int32_t frac = PLL2_FRACN_NOMINAL + (int32_t)lroundf((float)ppm * (float)FRACN_PER_PPM);
    /* Mise à jour « à la volée » du fractionnaire (RM0399 §8.5.5) */
    __HAL_RCC_PLL2FRACN_DISABLE();
    __HAL_RCC_PLL2FRACN_CONFIG((uint32_t)frac);
    __HAL_RCC_PLL2FRACN_ENABLE();
}

/* Ajoute les bips du poste, déjà calculés, à un bloc */
static void beep_local(int16_t *dst)
{
    int32_t bg = bips_gain_local;
    for (uint32_t i = 0; i < DMA_FRAMES; i++) {
        int32_t b = (bips_local[i] * bg) >> 15;
        int32_t l = dst[2 * i] + b, r = dst[2 * i + 1] + b;
        dst[2 * i] = (int16_t)(l > 32767 ? 32767 : l < -32768 ? -32768 : l);
        dst[2 * i + 1] = (int16_t)(r > 32767 ? 32767 : r < -32768 ? -32768 : r);
    }
}

/* Remplit une moitié du tampon DMA depuis l'anneau, avec le gain */
static void fill(int16_t *dst)
{
    uint32_t avail = ring_wr - ring_rd;
    uint32_t n = avail < DMA_FRAMES ? avail : DMA_FRAMES;
    uint32_t ov_n = ov_wr - ov_rd;
    if (ov_n > DMA_FRAMES)
        ov_n = DMA_FRAMES;
    int32_t g = gain_cur, gt = gain_target;
    if (ov_n)
        gt >>= 2;   /* la radio s'efface (-12 dB) sous le son superposé */
    gt = (gt * duo_att_local) >> 15;        /* volume propre au poste quand il joue avec une enceinte */
    /* Bips de mesure : le programme se tait des deux côtés, silence de départ compris */
    uint32_t rq = bips_req;
    if (rq != bips_seen) {
        bips_seen = rq;
        bips_end = (int32_t)(rq & 0xFFu) * (int32_t)BIPS_CYCLE;
        bips_pos = rq & 0xFFu ? -BIPS_LEAD : 0;
    }
    int32_t bp = bips_pos;
    bool bips = bp < bips_end, beep = bips && bp >= 0;
    /* Mesure par les micros du module : le programme se tait de même tant que le silence est demandé, et un
     * bip éclair part au bloc qui suit sa demande. Des bips de mesure demandés entre-temps passent devant. */
    if (!flash_mute)
        flash_expired = false;
    bool flash = flash_mute && !flash_expired && !bips;
    int32_t fp = flash_pos, fb = flash_beep;
    if (bips)
        fp = FLASH_IDLE;
    else if (flash && fp == FLASH_IDLE)
        fp = 0;                 /* le silence commence */
    uint32_t fq = flash_req;
    if (fq != flash_seen) {
        flash_seen = fq;
        if (flash)
            fb = 0;
    }
    if (!flash)
        fb = -1;                /* silence levé (abandon) : le bip en cours s'arrête là */
    bool fbeep = fb >= 0;
    if (bips || flash)
        gt = 0;
    if (beep)
        bips_render((uint32_t)bp, bips_local, bips_remote, DMA_FRAMES, bips_ear);
    else if (fbeep)
        bips_flash((uint32_t)fb, bips_local, bips_remote, DMA_FRAMES);
    /* rampe de gain sur la moitié de tampon (pas de clic) */
    int32_t step = (gt - g) / DMA_FRAMES;
    void (*fn)(const int16_t *, uint32_t) = tap_fn;
    /* Seule, l'enceinte suit une pente douce ; avec le poste, une pente qui garde le même écart avec lui à
     * tous les volumes (duo_apply) : l'équilibre des deux, réglé ou mesuré à un volume, vaut alors à tous */
    int32_t tg = tap_gain_cur, tgt = duo_mode != DUO_OFF ? duo_tap_target : (tap_gain_target * duo_att_remote) >> 15;
    if (ov_n)
        tgt >>= 2;
    bool held = tap_hold;
    if (bips || flash || held)
        tgt = 0;
    int32_t tstep = (tgt - tg) / DMA_FRAMES;
    uint32_t rd = ring_rd;
    for (uint32_t i = 0; i < n; i++) {
        const int16_t *s = &ring[(rd % RING_FRAMES) * 2];
        dst[2 * i] = (int16_t)((s[0] * g) >> 15);
        dst[2 * i + 1] = (int16_t)((s[1] * g) >> 15);
        if (fn) {
            tap_buf[2 * i] = (int16_t)((s[0] * tg) >> 15);
            tap_buf[2 * i + 1] = (int16_t)((s[1] * tg) >> 15);
            tg += tstep;
        }
        rd++;
        g += step;
    }
    ring_rd = rd;
    gain_cur = gt;
    tap_gain_cur = tgt;
    if (fn && n < DMA_FRAMES)
        memset(&tap_buf[2 * n], 0, (DMA_FRAMES - n) * 4);
    if (n < DMA_FRAMES) {
        memset(&dst[2 * n], 0, (DMA_FRAMES - n) * 4);
        if (had_data)
            underruns++;   /* le flux s'est tari : coupure audible */
    }
    had_data = n == DMA_FRAMES;

    /* voie superposée */
    uint32_t orr = ov_rd;
    int32_t og = ov_gain;
    for (uint32_t i = 0; i < ov_n; i++, orr++) {
        const int16_t *o = &ov_ring[(orr % OV_FRAMES) * 2];
        int32_t l = dst[2 * i] + ((o[0] * og) >> 15), r = dst[2 * i + 1] + ((o[1] * og) >> 15);
        dst[2 * i] = (int16_t)(l > 32767 ? 32767 : l < -32768 ? -32768 : l);
        dst[2 * i + 1] = (int16_t)(r > 32767 ? 32767 : r < -32768 ? -32768 : r);
        if (fn && !held) {  /* sonneries et minuteur partent aussi vers l'enceinte, sauf si elle attend sa mesure */
            l = tap_buf[2 * i] + ((o[0] * og) >> 15);
            r = tap_buf[2 * i + 1] + ((o[1] * og) >> 15);
            tap_buf[2 * i] = (int16_t)(l > 32767 ? 32767 : l < -32768 ? -32768 : l);
            tap_buf[2 * i + 1] = (int16_t)(r > 32767 ? 32767 : r < -32768 ? -32768 : r);
        }
    }
    ov_rd = orr;

    if (fn) {
        duo_remote(&duo, tap_buf, DMA_FRAMES);     /* en stéréo, l'enceinte ne joue que sa voie */
        /* Ses bips : ceux de la mesure au téléphone, ou le bip éclair de la mesure par les micros du module */
        if (beep || fbeep) {
            int32_t bg = bips_gain_remote;
            for (uint32_t i = 0; i < DMA_FRAMES; i++) {
                int32_t b = (bips_remote[i] * bg) >> 15;
                int32_t l = tap_buf[2 * i] + b, r = tap_buf[2 * i + 1] + b;
                tap_buf[2 * i] = (int16_t)(l > 32767 ? 32767 : l < -32768 ? -32768 : l);
                tap_buf[2 * i + 1] = (int16_t)(r > 32767 ? 32767 : r < -32768 ? -32768 : r);
            }
        }
        /* Et, tant qu'elle ne reçoit rien d'autre (silences des mesures, attente de sa première mesure), le son
         * qui la tient éveillée */
        bool loud = hold_loud;
        int32_t hg = hold_gain, hgt = bips || flash || held ? 32768 : 0;
        if (loud != hold_is_loud) {
            if (hg) {
                hgt = 0;                /* l'autre son est demandé : celui-ci descend d'abord */
            } else {
                hold_is_loud = loud;
                hold_pos = 0;
            }
        }
        if (hg || hgt) {
            int32_t hstep = (hgt - hg) / DMA_FRAMES;
            for (uint32_t i = 0; i < DMA_FRAMES; i++) {
                hg += hstep;
                int32_t b = (bips_hold(hold_pos + i, hold_is_loud) * hg) >> 15;
                int32_t l = tap_buf[2 * i] + b, r = tap_buf[2 * i + 1] + b;
                tap_buf[2 * i] = (int16_t)(l > 32767 ? 32767 : l < -32768 ? -32768 : l);
                tap_buf[2 * i + 1] = (int16_t)(r > 32767 ? 32767 : r < -32768 ? -32768 : r);
            }
            hold_pos = (hold_pos + DMA_FRAMES) % BIPS_HOLD_PERIOD;
            hold_gain = hgt;
        } else {
            hold_pos = 0;               /* il repartira de zéro, sans marche */
        }
        fn(tap_buf, DMA_FRAMES);   /* sans le son des touches : il n'a de sens que dans le poste */
    } else {
        hold_gain = 0;
        hold_pos = 0;
    }
    if (beep && bips_ear)       /* essai à l'oreille : ceux du poste sont retardés comme le programme */
        beep_local(dst);
    /* Le poste joue avec l'enceinte : son haut-parleur est retardé pour tomber avec elle, et en
     * stéréo il ne joue que sa voie. Sans enceinte, retard nul : le bloc ressort tel quel. */
    duo_local(&duo, dst, DMA_FRAMES);
    /* Bips de mesure du poste : remis à sa sortie au même échantillon que ceux de l'enceinte à la recopie,
     * après le retard. L'écart qu'entend le micro du téléphone est donc le retard à donner au poste, tel quel. */
    if (beep && !bips_ear)
        beep_local(dst);
    if (bips)
        bips_pos = bp + (int32_t)DMA_FRAMES;
    /* Silence de la mesure. Le retard du poste garde encore du programme d'avant : joué, il couvrirait les
     * bips pour des micros enfermés avec le haut-parleur. Le poste est donc coupé à sa sortie, après le
     * retard, pendant tout le silence. Silence levé, il rend ce que son retard garde : ce qui reste du
     * programme d'avant si le silence a été plus court que lui, le silence, puis le programme repris, chaque
     * chose à l'heure où l'enceinte la joue. */
    int32_t fg = flash_gate, fgt = flash ? 0 : 32768;
    if (fg != 32768 || fgt != 32768) {
        int32_t fstep = (fgt - fg) / DMA_FRAMES;
        for (uint32_t i = 0; i < DMA_FRAMES; i++) {
            fg += fstep;
            dst[2 * i] = (int16_t)((dst[2 * i] * fg) >> 15);
            dst[2 * i + 1] = (int16_t)((dst[2 * i + 1] * fg) >> 15);
        }
        flash_gate = fgt;
    }
    if (fbeep)
        beep_local(dst);        /* au même échantillon que celui de l'enceinte à la recopie */
    if (fbeep) {
        fb += DMA_FRAMES;
        if (fb >= (int32_t)BIPS_FLASH)
            fb = -1;
    }
    flash_beep = fb;
    if (flash) {
        if (fp < FLASH_MAX)
            fp += DMA_FRAMES;
        else
            flash_expired = true;
    } else {
        fp = FLASH_IDLE;
    }
    flash_pos = fp;
    /* Mixage du son de touche, à son propre niveau (celui de l'écoute, donné par audio_out_click :
     * il s'entend aussi radio en pause, en veille ou pendant un fondu). Après le retard : la touche
     * répond tout de suite sous le doigt. */
    uint32_t cp = click_pos;
    int32_t cg = click_gain;
    for (uint32_t i = 0; i < DMA_FRAMES && cp < CLICK_FRAMES; i++, cp++) {
        int32_t c = (click_wave[cp] * cg) >> 15;
        int32_t l = dst[2 * i] + c, r = dst[2 * i + 1] + c;
        dst[2 * i] = (int16_t)(l > 32767 ? 32767 : l < -32768 ? -32768 : l);
        dst[2 * i + 1] = (int16_t)(r > 32767 ? 32767 : r < -32768 ? -32768 : r);
    }
    click_pos = cp;
    /* Dernier étage, pour le haut-parleur du poste seulement : rien ne sort tant que l'ampli n'est
     * pas démarré, et le son s'efface avant que son 12 V soit coupé */
    int32_t ag = amp_gain, agt = amp_open ? 32768 : 0;
    bool muted = mute_internal && !bips && !flash;      /* le poste joue ses bips même coupé par l'enceinte */
    if (muted || (ag == 0 && agt == 0)) {
        memset(dst, 0, DMA_FRAMES * 4);
        amp_gain = muted ? 0 : ag;
        return;
    }
    /* Somme des deux voies (ampli mono) et égaliseur : tout ce que le haut-parleur joue y passe,
     * radio, sonneries et son des touches. L'enceinte Bluetooth, servie plus haut, garde la stéréo
     * et n'est pas corrigée : la correction est celle de ce coffret. */
    if (test_silence)
        memset(dst, 0, DMA_FRAMES * 4);
    else
        eq_process(dst, DMA_FRAMES);
    if (ag != 32768 || agt != 32768) {
        for (uint32_t i = 0; i < DMA_FRAMES; i++) {
            dst[2 * i] = (int16_t)((dst[2 * i] * ag) >> 15);
            dst[2 * i + 1] = (int16_t)((dst[2 * i + 1] * ag) >> 15);
            if (ag < agt)
                ag = ag + AMP_RAMP_STEP > agt ? agt : ag + AMP_RAMP_STEP;
            else if (ag > agt)
                ag = ag - AMP_RAMP_STEP < agt ? agt : ag - AMP_RAMP_STEP;
        }
        amp_gain = ag;
    }
}

static int32_t volume_gain(uint8_t volume)
{
    if (volume > 100)
        volume = 100;
    /* 0 → muet, 1..100 → -50 dB .. 0 dB */
    return volume ? (int32_t)(32767.0f * powf(10.0f, (float)(volume - 100) * 0.5f / 20.0f)) : 0;
}

/* --- Ampli du haut-parleur : 12 V coupé par le shield, commande AMP_EN sur D8 (PJ5) ------------- */

static void amp_enable(bool on)
{
    HAL_GPIO_WritePin(GPIOJ, GPIO_PIN_5, on ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

static void amp_gate(bool open)
{
    amp_open = open;
}

void audio_out_amp_poll(bool want)
{
    /* Codec coupé (veille) ou son parti vers une enceinte Bluetooth : pas d'ampli. Des bips de mesure
     * l'allument de toute façon : ils ont leur volume, où que soit celui de l'écoute. */
    amp_poll(xTaskGetTickCount(), want_on && ((want && !mute_internal) || bips_active() || flash_busy()));
}

bool audio_out_amp_on(void)
{
    return amp_state() != AMP_OFF;
}

void audio_out_amp_need(uint32_t ms)
{
    if (want_on)
        amp_hold(xTaskGetTickCount(), ms);
}

bool audio_out_amp_ready(void)
{
    return running && amp_state() == AMP_ON;
}

void audio_out_tap(void (*fn)(const int16_t *frames, uint32_t n))
{
    tap_fn = fn;
}

void audio_out_mute_internal(bool mute)
{
    mute_internal = mute;
}

/* Gain (Q15) de `db` décibels, 0 au plus */
static int32_t db_gain(float db)
{
    return db >= 0 ? 32767 : (int32_t)(32767.0f * powf(10.0f, db / 20.0f));
}

/* Gains des deux côtés, d'après le volume et l'équilibre demandé (audio_out.h). Le poste doit rester de
 * `a` dB en dessous de l'enceinte. Au volume v, de 0 à 1 : il perd a·v, elle gagne a·(1 - v). En bas de la
 * molette le poste joue donc comme sans elle, en haut c'est elle qui est à son maximum.
 * Appelée par la tâche radio (volume) et par celle de la liaison (équilibre) : une à la fois. */
static void duo_apply(void)
{
    vTaskSuspendAll();
    float a = (float)duo_local_tenths / 10.0f, b = (float)duo_remote_tenths / 10.0f, v = (float)tap_volume / 100.0f;
    duo_att_local = duo_ringing || !duo_local_tenths ? 32768 : db_gain(-a * v);
    duo_att_remote = duo_remote_tenths ? db_gain(-b) : 32768;
    duo_tap_target = tap_volume ? db_gain(-50.0f * (1.0f - v) + a * (1.0f - v) - b) : 0;
    xTaskResumeAll();
}

void audio_out_duo_volumes(uint8_t local_tenths, uint8_t remote_tenths, bool ringing)
{
    duo_local_tenths = local_tenths > AUDIO_DUO_MAX ? AUDIO_DUO_MAX : local_tenths;
    duo_remote_tenths = remote_tenths > AUDIO_DUO_MAX ? AUDIO_DUO_MAX : remote_tenths;
    duo_ringing = ringing;
    duo_apply();
}

void audio_out_bips_level(int16_t local_tenths, int16_t remote_tenths)
{
    bips_gain_local = db_gain((float)local_tenths / 10.0f);
    bips_gain_remote = db_gain((float)remote_tenths / 10.0f);
}

bool audio_out_bips(uint8_t cycles, int16_t local_tenths, int16_t remote_tenths, bool ear)
{
    if (cycles && rate != BIPS_RATE)
        return false;
    if (cycles) {
        audio_out_bips_level(local_tenths, remote_tenths);
        bips_ear = ear;
    }
    taskENTER_CRITICAL();       /* deux tâches peuvent demander : le numéro ne se perd pas */
    bips_req = ((bips_req >> 8) + 1u) << 8 | cycles;
    taskEXIT_CRITICAL();
    return true;
}

bool audio_out_flash_mute(bool on)
{
    if (on && (rate != BIPS_RATE || !running || bips_active()))
        return false;
    /* (un silence levé d'office au bout de trente secondes puis redemandé : il repart pour trente secondes) */
    if (on)
        flash_expired = false;
    flash_mute = on;
    return true;
}

bool audio_out_flash_fire(int16_t local_tenths, int16_t remote_tenths)
{
    if (!flash_mute || flash_expired || rate != BIPS_RATE || !running || bips_active())
        return false;
    audio_out_bips_level(local_tenths, remote_tenths);
    taskENTER_CRITICAL();
    flash_req++;
    taskEXIT_CRITICAL();
    return true;
}

void audio_out_tap_hold(bool on)
{
    tap_hold = on;
}

void audio_out_hold_loud(bool loud)
{
    hold_loud = loud;
}

bool audio_out_flash_muted(void)
{
    return flash_mute && !flash_expired && !bips_active();
}

bool audio_out_flash_busy(void)
{
    return flash_busy();
}

int16_t audio_out_local_level(void)
{
    int32_t t = (gain_target * duo_att_local) >> 15;
    return t > 0 ? (int16_t)lrintf(200.0f * log10f((float)t / 32768.0f)) : -900;
}

int16_t audio_out_tap_level(void)
{
    int32_t t = duo_mode != DUO_OFF ? duo_tap_target : (tap_gain_target * duo_att_remote) >> 15;
    return t > 0 ? (int16_t)lrintf(200.0f * log10f((float)t / 32768.0f)) : -900;
}

uint8_t audio_out_bips_left(void)
{
    uint32_t rq = bips_req;
    if (rq != bips_seen)
        return (uint8_t)(rq & 0xFFu);       /* demande pas encore prise par l'interruption */
    int32_t end = bips_end, pos = bips_pos;
    if (pos >= end)
        return 0;
    if (pos < 0)
        pos = 0;
    return (uint8_t)((end - pos + (int32_t)BIPS_CYCLE - 1) / (int32_t)BIPS_CYCLE);
}

void audio_out_duo(duo_mode_t mode, uint16_t delay_ms)
{
    /* d'un seul tenant : la tâche de liaison l'appelle, et la tâche audio aussi quand la fréquence change */
    taskENTER_CRITICAL();
    duo_mode = mode;
    duo_ms = delay_ms;
    duo_set(&duo, (uint32_t)delay_ms * rate / 1000u, mode);
    taskEXIT_CRITICAL();
}

void BSP_AUDIO_OUT_HalfTransfer_CallBack(uint32_t Instance)
{
    (void)Instance;
    fill(dma_buf[0]);
}

void BSP_AUDIO_OUT_TransferComplete_CallBack(uint32_t Instance)
{
    (void)Instance;
    fill(dma_buf[1]);
}

void BSP_AUDIO_OUT_Error_CallBack(uint32_t Instance)
{
    (void)Instance;
}

void DMA2_Stream1_IRQHandler(void)
{
    BSP_AUDIO_OUT_IRQHandler(0);
}

static bool start(void)
{
    /* Le son gardé pour le retard du haut-parleur du poste (duo.h) date d'avant l'arrêt, peut-être
     * d'une autre fréquence : il ne doit pas se rejouer */
    duo_flush(&duo);
    BSP_AUDIO_Init_t init = {0};
    init.Device = AUDIO_OUT_DEVICE_HEADPHONE;
    init.SampleRate = rate;
    init.BitsPerSample = AUDIO_RESOLUTION_16B;
    init.ChannelsNbr = 2;
    init.Volume = 80;
    /* (échange avec le codec coupé en plein milieu : le bus est remis en ordre, et on recommence une fois) */
    if (BSP_AUDIO_OUT_Init(0, &init) != BSP_ERROR_NONE && (!i2c_bus_repair() || BSP_AUDIO_OUT_Init(0, &init) != BSP_ERROR_NONE))
        return false;
    /* Le pilote de ST règle les quatre lignes du codec (horloge maître 12,3 MHz sur PG7 ; trame,
     * horloge bit et données sur PE4, PE5, PE6) sur leurs fronts les plus raides, prévus pour
     * 100 MHz et plus. Le cran « moyen » suffit largement et rayonne moins. */
    MODIFY_REG(GPIOE->OSPEEDR, GPIO_OSPEEDR_OSPEED4 | GPIO_OSPEEDR_OSPEED5 | GPIO_OSPEEDR_OSPEED6,
               GPIO_OSPEEDR_OSPEED4_0 | GPIO_OSPEEDR_OSPEED5_0 | GPIO_OSPEEDR_OSPEED6_0);
    MODIFY_REG(GPIOG->OSPEEDR, GPIO_OSPEEDR_OSPEED7, GPIO_OSPEEDR_OSPEED7_0);
    memset(dma_buf, 0, sizeof dma_buf);
    if (BSP_AUDIO_OUT_Play(0, (uint8_t *)dma_buf, sizeof dma_buf) != BSP_ERROR_NONE)
        return false;
    running = true;
    return true;
}

uint32_t audio_out_overlay_write(const int16_t *frames, uint32_t n)
{
    uint32_t space = OV_FRAMES - (ov_wr - ov_rd);
    if (n > space)
        n = space;
    uint32_t wr = ov_wr;
    for (uint32_t i = 0; i < n; i++, wr++) {
        int16_t *d = &ov_ring[(wr % OV_FRAMES) * 2];
        d[0] = frames[2 * i];
        d[1] = frames[2 * i + 1];
    }
    __DMB();
    ov_wr = wr;
    return n;
}

uint32_t audio_out_overlay_level(void)
{
    return ov_wr - ov_rd;
}

void audio_out_overlay_flush(void)
{
    taskENTER_CRITICAL();
    ov_rd = ov_wr;
    taskEXIT_CRITICAL();
}

void audio_out_overlay_volume(uint8_t volume)
{
    ov_gain = volume_gain(volume);
}

void audio_out_click(uint8_t volume)
{
    /* Volume d'écoute à zéro, ou sous le seuil où l'ampli est coupé : pas de son, et l'ampli n'est
     * pas rallumé pour rien */
    if (!volume)
        return;
    click_gain = volume_gain(volume);
    click_pos = 0;
    /* Poste en veille, ampli éteint : cette touche le rallume (elle-même ne s'entend pas, il met
     * 0,3 s à démarrer), les suivantes s'entendent */
    if (want_on && !mute_internal)
        amp_hold(xTaskGetTickCount(), CLICK_HOLD_MS);
}

bool audio_out_init(void)
{
    for (int i = 0; i < CLICK_FRAMES; i++) {
        float t = (float)i / 48000.0f;
        click_wave[i] = (int16_t)(CLICK_AMPL * expf(-t * 400.0f) * sinf(2.0f * 3.14159265f * 2000.0f * t));
    }
    ring_rd = ring_wr = 0;
    duo_init(&duo, duo_ring, DUO_RING);
    bips_init();    /* tables des bips : maintenant, rien ne tourne encore à côté (bips.h) */
    eq_apply();     /* préréglage « Normal » en attendant les réglages (radio_eq_update) */
    /* AMP_EN (D8, PJ5) : sortie à 0, ampli éteint. Avant cela, et pendant un reset, le chargeur ou
     * une mise à jour, R4 du shield le tient éteint. */
    __HAL_RCC_GPIOJ_CLK_ENABLE();
    HAL_GPIO_WritePin(GPIOJ, GPIO_PIN_5, GPIO_PIN_RESET);
    GPIO_InitTypeDef g = {.Pin = GPIO_PIN_5, .Mode = GPIO_MODE_OUTPUT_PP, .Pull = GPIO_NOPULL, .Speed = GPIO_SPEED_FREQ_LOW};
    HAL_GPIO_Init(GPIOJ, &g);
    amp_init(amp_enable, amp_gate);
    i2c_bus_lock();
    bool ok = start();
    i2c_bus_unlock();
    log_write(ok ? LOG_INFO : LOG_ERROR, "audio", "WM8994 %s, %lu Hz", ok ? "ok" : "ERREUR", (unsigned long)rate);
    return ok;
}

void audio_out_set_rate(uint32_t r)
{
    if (r == rate)
        return;
    rate = r;
    eq_apply();     /* les filtres se calculent pour une fréquence d'échantillonnage */
    audio_out_duo(duo_mode, duo_ms);    /* le retard est en trames */
    if (rate != BIPS_RATE) {
        audio_out_bips(0, 0, 0, false); /* les bips sont faits pour 48 kHz */
        audio_out_flash_mute(false);
    }
    /* Codec coupé pour la veille : il prendra cette fréquence quand il sera rallumé. Le relancer ici
     * le laisserait « en marche » avec une PLL arrêtée par le Stop suivant. */
    if (!want_on)
        return;
    i2c_bus_lock();
    running = false;
    BSP_AUDIO_OUT_Stop(0);
    BSP_AUDIO_OUT_DeInit(0);
    audio_out_flush();
    start();
    i2c_bus_unlock();
    LOG("audio", "fréquence %lu Hz", (unsigned long)rate);
}

uint32_t audio_out_rate(void)
{
    return rate;
}

uint32_t audio_out_level(void)
{
    return ring_wr - ring_rd;
}

uint32_t audio_out_free(void)
{
    return RING_FRAMES - (ring_wr - ring_rd);
}

uint32_t audio_out_write(const int16_t *frames, uint32_t n)
{
    uint32_t space = audio_out_free();
    if (n > space)
        n = space;
    uint32_t wr = ring_wr;
    for (uint32_t i = 0; i < n; i++) {
        int16_t *d = &ring[(wr % RING_FRAMES) * 2];
        d[0] = frames[2 * i];
        d[1] = frames[2 * i + 1];
        wr++;
    }
    __DMB();
    ring_wr = wr;
    return n;
}

uint32_t audio_out_trim(uint32_t keep)
{
    taskENTER_CRITICAL();
    uint32_t level = ring_wr - ring_rd, drop = level > keep ? level - keep : 0;
    ring_wr -= drop;
    taskEXIT_CRITICAL();
    return drop;
}

void audio_out_flush(void)
{
    taskENTER_CRITICAL();
    ring_rd = ring_wr;
    had_data = false;
    taskEXIT_CRITICAL();
    integ = 0;
}

/* Enceinte Bluetooth, quand elle joue seule : -25 dB à 0 dB au lieu de -50 dB à 0 dB, parce qu'elle a son
 * propre volume, souvent en dessous de son maximum. Quand le module l'a mise à ce maximum, cette pente-là
 * la laisserait trop forte la nuit : la même au-dessus de 50, puis plus raide, jusqu'à -49 dB. */
static void tap_apply(void)
{
    uint8_t v = tap_volume;
    float db = (float)(v - 100) * 0.25f;
    if (tap_full && v < 50)
        db -= (float)(50 - v) * 0.5f;
    tap_gain_target = v ? (int32_t)(32767.0f * powf(10.0f, db / 20.0f)) : 0;
}

void audio_out_tap_full(bool full)
{
    if (full == tap_full)
        return;
    tap_full = full;
    tap_apply();
}

void audio_out_volume(uint8_t volume)
{
    gain_target = volume_gain(volume);
    if (volume > 100)
        volume = 100;
    tap_volume = volume;
    tap_apply();
    duo_apply();
    if (volume != eq_volume) {
        eq_volume = volume;
        if (eq_user.loudness)
            eq_apply();     /* la compensation à bas volume suit le volume */
    }
}

/* Régulateur PI sur le retard total, filtré (il varie d'une superframe, 120 ms, à chaque
 * arrivée de données) : quelques ppm suffisent à compenser l'écart d'horloge. */
static float level_avg;
void audio_out_regulate(uint32_t level, uint32_t target)
{
    if (!target) {
        set_ppm(0);
        integ = 0;
        level_avg = 0;
        return;
    }
    if (level_avg == 0)
        level_avg = (float)level;
    level_avg += ((float)level - level_avg) * 0.02f;
    float err = (level_avg - (float)target) / (float)rate;   /* secondes d'avance */
    integ += err * 0.1f;
    if (integ > 2.0f)
        integ = 2.0f;
    if (integ < -2.0f)
        integ = -2.0f;
    /* Retard trop grand → on accélère la sortie (ppm > 0) */
    set_ppm((int32_t)lroundf(err * 200.0f + integ * 20.0f));
}

void audio_out_power(bool on)
{
    want_on = on;
    if (!on && amp_state() != AMP_OFF) {
        /* Le mode Stop suit, plus rien ne tournera pour éteindre l'ampli : le son s'efface, puis
         * son 12 V est coupé, avant que le codec s'arrête */
        amp_open = false;
        if (running)
            vTaskDelay(pdMS_TO_TICKS(AMP_FADE_MS));
        amp_off_now();
    }
    i2c_bus_lock();
    if (on && !running) {
        start();
    } else if (!on && running) {
        running = false;
        BSP_AUDIO_OUT_Stop(0);
        BSP_AUDIO_OUT_DeInit(0);
        audio_out_flush();
    }
    i2c_bus_unlock();
}

void audio_out_stats(audio_out_stats_t *st)
{
    st->underruns = underruns;
    st->ppm = ppm_now;
    st->limiter_db = eq_limiter_db();
    st->eq_resets = eq_resets();
}
