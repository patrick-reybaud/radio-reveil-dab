/* La tâche audio de la radio (firmware/App/radio/radio.c), telle qu'elle est écrite : le Makefile en
 * extrait le texte (du décodage à la fin de audio_task) dans build/tache_audio.inc, inclus ici. Elle
 * tourne contre les vrais fx.c et timeshift.c, avec une horloge simulée, l'interruption de sortie
 * (480 trames toutes les 10 ms), une tâche radio qui dépose trois unités toutes les 120 ms, un
 * décodeur qui coûte un temps fixe par unité, et un écran qui agit à des instants donnés.
 *
 * Le son décodé porte son numéro de trame : on sait à tout moment quel instant de l'émission sort
 * du haut-parleur, et si la suite est continue.
 *
 *   - écoute ordinaire, pause, sauts de 10 s, changement de station, sonnerie, téléphone : comme avant
 *     les effets, sans trou ;
 *   - ouvrir et fermer la fenêtre des effets ne s'entend pas, quel que soit le passé ;
 *   - effets en service : pause, retour au direct, sauts de 10 s jusque bien au-delà de la bande ;
 *   - la tâche rend toujours la main, même bande à remplir sous un doigt qui tourne vite ;
 *   - le retard affiché est le bon.
 */
#include <math.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fx.h"
#include "timeshift.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); } } while (0)
#define NEAR(a, b, tol) do { checks++; if (fabs((double)(a) - (double)(b)) > (tol)) { fails++; \
    printf("ÉCHEC ligne %d : %s = %.3f, attendu %.3f ± %.3f\n", __LINE__, #a, (double)(a), (double)(b), (double)(tol)); } } while (0)

/* --- Temps simulé --------------------------------------------------------------------------- */

static uint64_t now_us, end_us, next_isr_us;
static jmp_buf done;
static uint64_t busy_start_us, max_busy_us, busy_from_us;   /* plus long passage sans rendre la main */
static uint32_t t_dec_us, t_render_us;

/* --- Tampon de sortie (la logique de audio_out.c) -------------------------------------------- */

#define RING_FRAMES (48000 * 2)
static int16_t ring[RING_FRAMES * 2];
static uint32_t ring_rd, ring_wr, hw_rate;
static bool had_data;
static uint32_t underruns, reg_target;

typedef struct {
    int16_t l, r;
    uint8_t gap;        /* silence mis par l'interruption, tampon vide */
} fr_t;
static fr_t *played;
static uint64_t played_n, played_max;

uint32_t audio_out_level(void) { return ring_wr - ring_rd; }
uint32_t audio_out_free(void) { return RING_FRAMES - (ring_wr - ring_rd); }
uint32_t audio_out_write(const int16_t *f, uint32_t n)
{
    uint32_t space = audio_out_free();
    if (n > space)
        n = space;
    for (uint32_t i = 0; i < n; i++, ring_wr++) {
        ring[(ring_wr % RING_FRAMES) * 2] = f[2 * i];
        ring[(ring_wr % RING_FRAMES) * 2 + 1] = f[2 * i + 1];
    }
    return n;
}
uint32_t audio_out_trim(uint32_t keep)
{
    uint32_t level = ring_wr - ring_rd, drop = level > keep ? level - keep : 0;
    ring_wr -= drop;
    return drop;
}
void audio_out_flush(void)
{
    ring_rd = ring_wr;
    had_data = false;
}
void audio_out_regulate(uint32_t level, uint32_t target)
{
    (void)level;
    reg_target = target;
}
void audio_out_set_rate(uint32_t r)
{
    if (r == hw_rate)
        return;
    hw_rate = r;
    audio_out_flush();
}
uint32_t audio_out_rate(void) { return hw_rate; }

static void isr(void)
{
    uint32_t avail = ring_wr - ring_rd, n = avail < 480 ? avail : 480;
    for (uint32_t i = 0; i < 480 && played_n < played_max; i++, played_n++) {
        if (i < n) {
            played[played_n] = (fr_t){ring[(ring_rd % RING_FRAMES) * 2], ring[(ring_rd % RING_FRAMES) * 2 + 1], 0};
            ring_rd++;
        } else {
            played[played_n] = (fr_t){0, 0, 1};
        }
    }
    if (n < 480 && had_data)
        underruns++;        /* le son s'est tari en cours de route : cela s'entend */
    had_data = n == 480;
}

static void cpu(uint64_t us)
{
    now_us += us;
    while (next_isr_us <= now_us) {
        isr();
        next_isr_us += 480ull * 1000000 / hw_rate;
    }
    if (now_us >= end_us)
        longjmp(done, 1);
}

/* --- Tâche radio et écran : ils n'ont la main que quand la tâche audio dort ------------------- */

static volatile bool paused, live_req, new_station, playing, tone_on;
static volatile int32_t seek_req;
static bool phone;
static uint32_t au_seq;
static uint64_t next_sf_us, radio_resume_us;
#define AU0 1000u       /* numéro de la première unité : l'émission commence à la trame AU0 × 1920 */

static void radio_step(void)
{
    if (now_us < radio_resume_us)
        return;
    playing = true;
    while (next_sf_us <= now_us) {
        for (int k = 0; k < 3; k++) {
            uint8_t au[200] = {0};
            memcpy(au, &au_seq, 4);
            ts_write(au, sizeof au, 1);
            au_seq++;
        }
        next_sf_us += 120000;
    }
}

typedef struct {
    uint64_t t_us;
    void (*fn)(int32_t);
    int32_t arg;
} ev_t;
static ev_t evs[64];
static int n_ev, ev_i;
static void at(double s, void (*fn)(int32_t), int32_t arg)
{
    evs[n_ev++] = (ev_t){(uint64_t)(s * 1e6), fn, arg};
}

/* Le doigt tourne sur le disque, que l'écran ait le temps de le lire ou non */
static bool scr_on;
static double scr_turns_per_s, scr_carry;
static uint64_t scr_last_us, scr_next_us;

static void ui_step(void)
{
    while (ev_i < n_ev && evs[ev_i].t_us <= now_us) {
        evs[ev_i].fn(evs[ev_i].arg);
        ev_i++;
    }
    if (scr_on && now_us >= scr_next_us) {
        uint32_t dt = (uint32_t)((now_us - scr_last_us) / 1000);
        if (dt) {
            /* l'écran mesure un angle : au plus un demi-tour entre deux lectures */
            double d = scr_carry + scr_turns_per_s * FX_TURN_UNITS * (double)(now_us - scr_last_us) / 1e6;
            while (d > FX_TURN_UNITS / 2)
                d -= FX_TURN_UNITS;
            while (d < -FX_TURN_UNITS / 2)
                d += FX_TURN_UNITS;
            int32_t units = (int32_t)d;
            scr_carry = d - units;
            fx_scratch(true, units, dt);
            scr_last_us = now_us;
        }
        scr_next_us = now_us + 10000;
    }
}

static struct { bool paused; uint32_t delay_s, buffer_s; } status;
/* Le poste entier s'arrête un moment (un secteur de sa mémoire flash s'efface) : la tâche audio ne reprend la
 * main qu'après, pendant que l'émetteur, lui, continue (le récepteur garde ses unités audio et les rend d'un
 * coup). Et ce que l'écran a montré de pire comme retard, lu à chaque milliseconde. */
static uint64_t freeze_until_us;
static uint32_t shown_max, shown_prev, shown_flips;     /* le pire retard montré, et le nombre de fois où il a changé */
static void a_freeze(int32_t ms) { freeze_until_us = now_us + (uint64_t)ms * 1000u; }

void vTaskDelay(uint32_t ticks)
{
    if (busy_start_us >= busy_from_us && now_us - busy_start_us > max_busy_us)
        max_busy_us = now_us - busy_start_us;
    uint64_t t_end = now_us + ticks * 1000ull;
    while (now_us < t_end || now_us < freeze_until_us) {
        radio_step();
        ui_step();
        if (status.delay_s > shown_max)
            shown_max = status.delay_s;
        if (status.delay_s != shown_prev) {
            shown_prev = status.delay_s;
            shown_flips++;
        }
        cpu(1000);
    }
    radio_step();
    ui_step();
    busy_start_us = now_us;
}
static uint32_t xTaskGetTickCount(void) { return (uint32_t)(now_us / 1000); }
#define pdMS_TO_TICKS(x) (x)
#define taskENTER_CRITICAL()
#define taskEXIT_CRITICAL()
#define LOCK()
#define UNLOCK()
#define LOG(tag, ...) ((void)0)
#define LOGW(tag, ...) ((void)0)
#define LOGE(tag, ...) ((void)0)

/* --- Décodeur et le reste de radio.c dont la tâche a besoin ----------------------------------- */

typedef struct {
    uint32_t out_rate;
    bool sbr;
} dab_sf_format_t;
static dab_sf_format_t formats[16] = {[1] = {48000, true}};
static size_t dab_sf_asc(const dab_sf_format_t *f, uint8_t *asc) { (void)f; (void)asc; return 2; }
typedef int *NeAACDecHandle;
typedef struct { int outputFormat, downMatrix; } cfg_t, *NeAACDecConfigurationPtr;
typedef struct { int error; uint32_t samples; int channels; } NeAACDecFrameInfo;
#define FAAD_FMT_16BIT 1
static int dec_obj;
static cfg_t dec_cfg;
static NeAACDecHandle NeAACDecOpen(void) { return &dec_obj; }
static void NeAACDecClose(NeAACDecHandle h) { (void)h; }
static NeAACDecConfigurationPtr NeAACDecGetCurrentConfiguration(NeAACDecHandle h) { (void)h; return &dec_cfg; }
static void NeAACDecSetConfiguration(NeAACDecHandle h, NeAACDecConfigurationPtr c) { (void)h; (void)c; }
static int NeAACDecInit2(NeAACDecHandle h, uint8_t *asc, unsigned long n, unsigned long *rate, unsigned char *ch)
{
    (void)h; (void)asc; (void)n;
    *rate = 48000;
    *ch = 2;
    return 0;
}
static int16_t dec_pcm[1920 * 2];
static int16_t *NeAACDecDecode(NeAACDecHandle h, NeAACDecFrameInfo *info, uint8_t *au, uint16_t len)
{
    (void)h; (void)len;
    uint32_t seq;
    memcpy(&seq, au, 4);
    for (uint32_t i = 0; i < 1920; i++) {
        uint32_t idx = seq * 1920 + i;
        dec_pcm[2 * i] = (int16_t)(idx & 0x7fff);
        dec_pcm[2 * i + 1] = (int16_t)((idx >> 15) & 0x7fff);
    }
    info->error = 0;
    info->samples = 3840;
    info->channels = 2;
    cpu(t_dec_us);
    return dec_pcm;
}
typedef struct { int x; } dab_pad_t;
typedef struct { void *a, *b, *c; } dab_pad_callbacks_t;
static void dab_pad_feed_au(dab_pad_t *p, const uint8_t *au, uint16_t len) { (void)p; (void)au; (void)len; }
static void dab_pad_init(dab_pad_t *p, const dab_pad_callbacks_t *cb) { (void)p; (void)cb; }
static void dab_pad_reset(dab_pad_t *p) { (void)p; }
static void on_dls(void) {}
static void on_slide(void) {}
static dab_pad_t pad;
static uint8_t au_buf[TS_AU_MAX];
static int16_t stereo[2048 * 2];
#define LIVE_LATENCY_MS 600
#define PCM_TARGET_MS 300
static void apply_volume(void) {}
static void overlay_fill(void) {}
static void other_fill(int16_t v)       /* sonnerie (-1) ou téléphone (-2) : pas le son de la radio */
{
    int16_t b[960];
    for (int i = 0; i < 960; i++)
        b[i] = v;
    while (audio_out_free() > 480 && audio_out_level() < 9600)
        audio_out_write(b, 480);
}
static void tone_fill(void) { other_fill(-1); }
static bool btaudio_active(void) { return phone; }
static bool replay_audio_active(void) { return false; }
static void btaudio_pump(void) { other_fill(-2); }
static void replay_audio_pump(void) {}
static void replay_audio_release(void) {}

static void fx_render_timed(int16_t *out, uint32_t n)
{
    fx_render(out, n);
    cpu(t_render_us);
}
#define fx_render fx_render_timed

#include "tache_audio.inc"
#undef fx_render

/* --- Gestes de l'écran ------------------------------------------------------------------------ */

static void a_open(int32_t v) { fx_open(v != 0); }
static void a_pause(int32_t v) { paused = v != 0; }
static void a_amb(int32_t v) { fx_set_ambient(v != 0); }
static void a_speed(int32_t v) { fx_set_speed((uint16_t)v); }
static void a_rev(int32_t v) { fx_set_reverse(v != 0); }
static void a_live(int32_t v) { (void)v; live_req = true; }
static void a_seek(int32_t v) { seek_req += v; }
static void a_tone(int32_t v) { tone_on = v != 0; }
static void a_phone(int32_t v) { phone = v != 0; }
static void a_station(int32_t v)
{
    (void)v;
    playing = false;
    new_station = true;
    ts_reset();
    au_seq += 100000;
    radio_resume_us = now_us + 800000;
    next_sf_us = radio_resume_us;
}
static void a_spin(int32_t milli_turns_per_s)       /* INT32_MAX : doigt levé */
{
    if (milli_turns_per_s == INT32_MAX) {
        scr_on = false;
        fx_scratch(false, 0, 0);
        return;
    }
    if (!scr_on) {
        fx_scratch(true, 0, 0);
        scr_last_us = now_us;
        scr_next_us = now_us + 10000;
        scr_carry = 0;
    }
    scr_on = true;
    scr_turns_per_s = milli_turns_per_s / 1000.0;
}
/* Mesure du plus long passage sans rendre la main : de a_busy(1) à a_busy(0) */
static void a_busy(int32_t on)
{
    if (on)
        max_busy_us = 0;
    busy_from_us = on ? now_us : UINT64_MAX;
}

/* --- Déroulement et lecture du résultat ------------------------------------------------------- */

/* Remet tout à neuf ; `off_s` décale le départ de l'émetteur par rapport à l'horloge du poste */
static void fresh(uint32_t dec_us, double off_s)
{
    now_us = next_isr_us = busy_start_us = busy_from_us = max_busy_us = 0;
    t_dec_us = dec_us;
    t_render_us = 400;
    ring_rd = ring_wr = 0;
    hw_rate = 48000;
    had_data = false;
    underruns = reg_target = 0;
    played_n = 0;
    paused = live_req = new_station = playing = tone_on = false;
    seek_req = 0;
    freeze_until_us = 0;
    shown_max = shown_prev = shown_flips = 0;
    phone = false;
    au_seq = AU0;
    next_sf_us = (uint64_t)(off_s * 1e6);
    radio_resume_us = 0;
    n_ev = ev_i = 0;
    scr_on = false;
    cur_fmt = -1;
    frames_per_au = 1920;
    out_rate = 48000;
    memset(&status, 0, sizeof status);
}

static void run(double seconds)
{
    end_us = (uint64_t)(seconds * 1e6);
    played_max = (uint64_t)(seconds * 48000) + 96000;
    free(played);
    played = calloc(played_max, sizeof *played);
    ts_init();
    fx_init();
    if (!setjmp(done))
        audio_task(NULL);
}

static bool silent(uint64_t i)
{
    return played[i].gap || (played[i].l == 0 && played[i].r == 0);
}

static int64_t idx_of(uint64_t i)       /* numéro de trame de l'émission, -1 si ce n'est pas la radio */
{
    if (played[i].l < 0 || played[i].r < 0)
        return -1;
    return ((int64_t)played[i].r << 15) | played[i].l;
}

/* Ruptures dans ce qui a été joué entre t0 et t1 : toute trame qui n'est pas la suivante de celle
 * d'avant, silences compris. Les pas d'au plus 100 trames (vitesse qui change) ne comptent pas. */
static int breaks(double t0, double t1)
{
    uint64_t a = (uint64_t)(t0 * 48000), b = (uint64_t)(t1 * 48000);
    int n = 0;
    for (uint64_t i = a + 1; i < b && i < played_n; i++) {
        bool pz = silent(i - 1), qz = silent(i);
        if (pz && qz)
            continue;
        if (pz != qz) {
            n++;
            continue;
        }
        int64_t d = idx_of(i) - idx_of(i - 1) - 1;
        if (d > 100 || d < -100)
            n++;
    }
    return n;
}

/* Instant de l'émission (en secondes) joué à l'instant t, là où la lecture est exacte : on cherche
 * à partir de t la première suite de 64 trames consécutives. *when reçoit l'instant où elle commence. */
static double source_at(double t, double *when)
{
    uint64_t i = (uint64_t)(t * 48000);
    int ok = 0;
    while (i + 1 < played_n && ok < 64) {
        ok = !silent(i) && idx_of(i) >= 0 && idx_of(i + 1) == idx_of(i) + 1 ? ok + 1 : 0;
        i++;
    }
    if (ok < 64) {
        if (when)
            *when = -1;
        return -1e9;
    }
    if (when)
        *when = (double)(i - 64) / 48000;
    return (double)(idx_of(i - 64) - (int64_t)AU0 * 1920) / 48000;
}

/* Retard sur le direct à l'instant t : l'émetteur en est à t, le haut-parleur à source_at(t) */
static double lag_at(double t)
{
    double when, s = source_at(t, &when);
    return when - s;
}

/* --- Essais ----------------------------------------------------------------------------------- */

static void t_ordinaire(void)
{
    fresh(6000, 0);
    run(20);
    CHECK(breaks(2, 20) == 0 && underruns == 0);
    NEAR(lag_at(10), 0.6, 0.15);                    /* le retard de 0,6 s visé en direct */
    CHECK(reg_target == 28800 && status.delay_s == 0 && !status.paused);

    /* pause de 3 s : la reprise est à la trame près */
    fresh(6000, 0);
    at(5, a_pause, 1);
    at(8, a_pause, 0);
    run(15);
    CHECK(breaks(2, 15) == 2 && underruns == 0);    /* le silence de la pause, rien d'autre */
    NEAR(lag_at(12) - lag_at(3), 3.0, 0.06);
    CHECK(status.delay_s == 3);

    /* Radio 0.20.2. Le poste s'arrête une seconde et demie (poste du 29/12/2026 : un secteur de la mémoire flash
     * s'effaçait, deux secondes après la mesure du retard de l'enceinte). Les unités audio reçues entre-temps
     * arrivent d'un coup : sans rien faire, le poste reste 2,1 s derrière le direct, au lieu de 0,6, et l'écran
     * montre un retard que personne n'a demandé. Il doit revenir au direct de lui-même, sans rien afficher. */
    fresh(6000, 0);
    at(10, a_freeze, 1500);
    run(20);
    NEAR(lag_at(9), 0.6, 0.15);
    NEAR(lag_at(15), 0.6, 0.15);
    NEAR(lag_at(19), 0.6, 0.15);
    CHECK(shown_max == 0 && status.delay_s == 0 && reg_target == 28800);
    /* un arrêt plus court laisse le poste sous le seuil : la régulation du direct le rattrape, sans saut */
    fresh(6000, 0);
    at(10, a_freeze, 400);
    run(20);
    CHECK(shown_max == 0 && status.delay_s == 0 && reg_target == 28800 && breaks(12, 20) == 0);
    /* Un retard demandé, lui, se garde et s'affiche : pause de 3 s, puis le même arrêt du poste */
    fresh(6000, 0);
    at(5, a_pause, 1);
    at(8, a_pause, 0);
    at(12, a_freeze, 1500);
    run(22);
    NEAR(lag_at(11) - lag_at(3), 3.0, 0.06);
    /* (le son déjà décodé a continué de jouer pendant l'arrêt : 1,2 s de plus, pas 1,5) */
    NEAR(lag_at(20) - lag_at(3), 4.2, 0.2);
    CHECK(status.delay_s >= 4 && status.delay_s <= 5 && shown_max <= 5);
    /* de même après un saut de dix secondes en arrière */
    fresh(6000, 0);
    at(30, a_seek, -10);
    at(34, a_freeze, 1500);
    run(44);
    NEAR(lag_at(42) - lag_at(29), 11.2, 0.2);
    CHECK(status.delay_s >= 11 && status.delay_s <= 12);
    /* Effets en service sans qu'aucun ne déplace la tête (mode Ambient laissé allumé, fenêtre fermée) : le même
     * arrêt du poste. Le retard restait, s'affichait, et l'écran changeait cent cinquante fois en quarante
     * secondes entre « EN DIRECT » et « −00:01 » (relecture du 29/12/2026). Rien ne doit s'afficher, et le
     * poste revient au direct. */
    static const int32_t gel[] = {700, 1500};
    for (unsigned g = 0; g < 2; g++) {
        fresh(6000, 0);
        at(3, a_amb, 1);
        at(10, a_freeze, gel[g]);
        at(30, a_amb, 0);           /* (le son du mode Ambient ne se compare pas à l'émission : éteint pour finir) */
        run(40);
        /* (700 ms : le poste reste juste sous le seuil, c'est la régulation du direct qui le ramène, ce que ce
         * banc ne joue pas ; 1500 ms : il revient d'un coup) */
        if (g)
            NEAR(lag_at(38), 0.6, 0.2);
        else
            CHECK(lag_at(38) < 1.3);
        CHECK(shown_max == 0 && shown_flips == 0 && status.delay_s == 0 && reg_target == 28800);
    }
    /* fenêtre des effets ouverte sans rien régler, arrêt du poste, fenêtre refermée cinq secondes après */
    fresh(6000, 0);
    at(3, a_open, 1);
    at(10, a_freeze, 1800);
    at(17, a_open, 0);
    run(30);
    NEAR(lag_at(28), 0.6, 0.2);
    CHECK(shown_max == 0 && status.delay_s == 0);
    /* un effet qui déplace la tête (demi-vitesse pendant quatre secondes) : le retard pris est voulu, il se garde
     * et s'affiche, même après un arrêt du poste */
    fresh(6000, 0);
    at(5, a_speed, 500);
    at(9, a_speed, 1000);
    at(14, a_freeze, 1500);
    run(26);
    CHECK(lag_at(24) - lag_at(3) > 2.5 && status.delay_s >= 3);
    /* une pause d'un instant ne fait pas un retard demandé pour toujours : revenu au direct, il ne l'est plus */
    fresh(6000, 0);
    at(5, a_pause, 1);
    at(5.3, a_pause, 0);
    at(12, a_freeze, 1500);
    run(22);
    NEAR(lag_at(21), 0.6, 0.15);
    CHECK(status.delay_s == 0);
    /* et « DIRECT » rend au retard son statut : un arrêt du poste ensuite est rattrapé comme le premier */
    fresh(6000, 0);
    at(30, a_seek, -10);
    at(34, a_live, 0);
    at(38, a_freeze, 1500);
    run(48);
    NEAR(lag_at(47), 0.6, 0.15);
    CHECK(status.delay_s == 0);

    /* −10 s, +10 s, puis −10 s deux fois */
    fresh(6000, 0);
    at(30, a_seek, -10);
    at(35, a_seek, 10);
    at(40, a_seek, -10);
    at(41, a_seek, -10);
    run(48);
    NEAR(lag_at(32) - lag_at(29), 10.0, 0.06);
    NEAR(lag_at(37) - lag_at(29), 0.0, 0.06);
    NEAR(lag_at(40.5) - lag_at(29), 10.0, 0.06);
    NEAR(lag_at(43) - lag_at(29), 20.0, 0.06);
    CHECK(breaks(42, 48) == 0 && underruns == 0 && status.delay_s == 20);

    /* saut pendant une pause */
    fresh(6000, 0);
    at(20, a_pause, 1);
    at(22, a_seek, -10);
    at(24, a_pause, 0);
    run(30);
    NEAR(lag_at(26) - lag_at(19), 14.0, 0.06);

    /* changement de station, sonnerie, téléphone : la radio reprend en direct, sans hachures */
    fresh(6000, 0);
    at(6, a_station, 0);
    at(12, a_tone, 1);
    at(14, a_tone, 0);
    at(18, a_phone, 1);
    at(20, a_phone, 0);
    run(26);
    CHECK(underruns == 0);
    CHECK(breaks(8, 11.9) == 0 && breaks(15.5, 17.9) == 0 && breaks(21.5, 26) == 0);
}

static void t_fenetre(void)
{
    /* Ouverte puis fermée, sans rien toucher : pas une trame de travers, à douze phases de l'émetteur */
    for (int k = 0; k < 12; k++) {
        fresh(6000, k * 0.01);
        at(5, a_open, 1);
        at(10, a_open, 0);
        run(16);
        CHECK(breaks(2, 16) == 0 && underruns == 0);
        fx_status_t st;
        fx_get(&st);
        CHECK(!st.engaged);
    }
    /* Ouverte dès le départ de la station, fermée plus tard : l'attente du démarrage, périmée, ne
     * doit pas ressurgir à la fermeture */
    for (int k = 0; k < 12; k++) {
        fresh(6000, k * 0.01);
        at(0, a_open, 1);
        at(6, a_open, 0);
        run(12);
        CHECK(breaks(3, 12) == 0 && underruns == 0);
    }
    /* Ambient laissé en route, changement de station, puis Ambient éteint */
    for (int k = 0; k < 12; k++) {
        fresh(6000, 0);
        at(4, a_amb, 1);
        at(8, a_station, 0);
        at(14 + k * 0.01, a_amb, 0);
        run(22);
        CHECK(breaks(15.5, 22) == 0 && underruns == 0);
    }
    /* Le téléphone prend la main pendant Ambient, la rend, puis Ambient est éteint */
    for (int k = 0; k < 12; k++) {
        fresh(6000, 0);
        at(4, a_amb, 1);
        at(8, a_phone, 1);
        at(11, a_phone, 0);
        at(16 + k * 0.01, a_amb, 0);
        run(24);
        CHECK(breaks(17.5, 24) == 0 && underruns == 0);
    }
    /* Ouverte pendant une pause ordinaire, reprise fenêtre ouverte, puis fermée */
    fresh(6000, 0);
    at(4, a_pause, 1);
    at(6, a_open, 1);
    at(8, a_pause, 0);
    at(12, a_open, 0);
    run(18);
    CHECK(breaks(12.5, 18) == 0 && underruns == 0);
    NEAR(lag_at(15) - lag_at(3), 4.0, 0.3);         /* la bande repart avec l'inertie d'un moteur */
    /* Pause fenêtre ouverte, fenêtre fermée pendant la pause, reprise ordinaire */
    fresh(6000, 0);
    at(4, a_open, 1);
    at(5, a_pause, 1);
    at(6, a_open, 0);
    at(9, a_pause, 0);
    run(16);
    CHECK(underruns == 0 && breaks(9.5, 16) == 0);
    NEAR(lag_at(12) - lag_at(3), 4.0, 0.3);
    /* Sonnerie pendant que la fenêtre est ouverte */
    fresh(6000, 0);
    at(4, a_open, 1);
    at(8, a_tone, 1);
    at(10, a_tone, 0);
    run(16);
    CHECK(underruns == 0 && breaks(11.5, 16) == 0);
    NEAR(lag_at(13), 0.6, 0.2);
}

static void t_sauts(void)
{
    /* Effets en service : quatre fois −10 s. Les deux premiers se font sur la bande, les suivants
     * au-delà de ce qu'elle contient, par la file différée. */
    fresh(6000, 0);
    at(40, a_open, 1);
    at(42, a_seek, -10);
    at(44, a_seek, -10);
    at(46, a_seek, -10);
    at(48, a_seek, -10);
    run(54);
    double l0 = lag_at(41);
    NEAR(lag_at(43) - l0, 10.0, 0.08);
    NEAR(lag_at(45) - l0, 20.0, 0.08);
    NEAR(lag_at(47) - l0, 30.0, 0.08);
    NEAR(lag_at(49) - l0, 40.0, 0.08);
    CHECK(breaks(49, 54) == 0 && status.delay_s == 40);

    /* +10 s puis −10 s, puis fermeture : on revient au même endroit, et la fermeture ne saute pas */
    fresh(6000, 0);
    at(3, a_pause, 1);
    at(33, a_pause, 0);
    at(35, a_open, 1);
    at(37, a_seek, 10);
    at(39, a_seek, -10);
    at(40, a_open, 0);
    run(46);
    l0 = lag_at(36);
    NEAR(lag_at(38) - l0, -10.0, 0.08);
    NEAR(lag_at(39.5) - l0, 0.0, 0.08);
    CHECK(breaks(39.9, 46) == 0 && underruns == 0);
    NEAR(lag_at(44) - l0, 0.0, 0.08);

    /* −10 s hors effets, puis effets, puis −10 s : la bande a été coupée par le premier saut */
    fresh(6000, 0);
    at(30, a_seek, -10);
    at(33, a_open, 1);
    at(34, a_seek, -10);
    run(40);
    l0 = lag_at(29);
    NEAR(lag_at(32) - l0, 10.0, 0.08);
    NEAR(lag_at(35) - l0, 20.0, 0.08);
    CHECK(breaks(35, 40) == 0);

    /* Trente secondes d'écoute (la bande est pleine), une minute de pause, DIRECT fenêtre ouverte,
     * puis −10 s : dix secondes avant le direct, et non un morceau d'il y a une minute resté sur la
     * bande d'avant le retour au direct */
    fresh(6000, 0);
    at(30, a_pause, 1);
    at(90, a_pause, 0);
    at(92, a_open, 1);
    at(94, a_live, 0);
    at(97, a_seek, -10);
    run(108);
    NEAR(lag_at(95.5), 0.6, 0.2);
    NEAR(lag_at(98), 10.6, 0.2);
    CHECK(breaks(98, 108) == 0);
    CHECK(status.delay_s == 10);
    /* de même hors effets : DIRECT, puis la fenêtre, puis −10 s */
    fresh(6000, 0);
    at(30, a_pause, 1);
    at(90, a_pause, 0);
    at(92, a_live, 0);
    at(94, a_open, 1);
    at(97, a_seek, -10);
    run(108);
    NEAR(lag_at(98), 10.6, 0.2);
    CHECK(breaks(98, 108) == 0);

    /* À l'envers 3 s puis à l'endroit, fenêtre fermée : le moteur rend la main, la suite est continue */
    fresh(6000, 0);
    at(25, a_rev, 1);
    at(28, a_rev, 0);
    run(40);
    fx_status_t st;
    fx_get(&st);
    CHECK(!st.engaged && breaks(30, 40) == 0 && underruns == 0);
    NEAR(lag_at(35) - lag_at(24), 6.0, 0.5);
    NEAR(status.delay_s, 6, 1);

    /* ×2 avec 30 s de retard : 25 s rattrapées en 25 s */
    fresh(6000, 0);
    at(3, a_pause, 1);
    at(33, a_pause, 0);
    at(35, a_speed, 2000);
    run(60);
    NEAR(status.delay_s, 5, 1);
    CHECK(underruns == 0);
}

static void t_main(void)
{
    /* Trente secondes de retard, fenêtre ouverte, le doigt tourne en avant plus vite que le décodeur
     * ne peut suivre (10 ms par unité, 9 tours par seconde demandés) : la tâche audio rend la main
     * à chaque tour, l'écran continue de lire le doigt, la radio de recevoir */
    static const struct { uint32_t dec_us; int32_t spin; } cases[] = {
        {6000, 6000}, {8000, 9000}, {10000, 9000}, {14000, 9000}, {10000, -9000}};
    for (unsigned k = 0; k < sizeof cases / sizeof cases[0]; k++) {
        fresh(cases[k].dec_us, 0);
        at(3, a_pause, 1);
        at(33, a_pause, 0);
        at(35, a_open, 1);
        at(35.5, a_busy, 1);
        at(36, a_spin, cases[k].spin);
        at(39, a_spin, INT32_MAX);
        at(40.9, a_busy, 0);            /* la fermeture rend la main au chemin ordinaire, qui rattrape d'un trait */
        at(41, a_open, 0);
        run(45);
        CHECK(max_busy_us <= 2 * cases[k].dec_us + 3000);
        fx_status_t st;
        fx_get(&st);
        CHECK(!st.engaged && !st.scratching);
        CHECK(breaks(42.5, 45) == 0);
    }
}

int main(void)
{
    t_ordinaire();
    t_fenetre();
    t_sauts();
    t_main();
    printf("tâche audio : %d vérifications, %d échec%s\n", checks, fails, fails > 1 ? "s" : "");
    return fails != 0;
}
