/* Effets sur la radio : bande, tête de lecture, boucle, scratch, mode Ambient (fx.h). */
#include "fx.h"

#include <math.h>
#include <string.h>

#ifdef FX_SDRAM             /* sur la carte (CMakeLists.txt) : la bande et la réverbération en SDRAM */
#define FX_BIG __attribute__((section(".sdram"), aligned(32)))
#else
#define FX_BIG
#endif

#define N FX_TAPE_FRAMES
#define MASK ((uint64_t)N - 1u)
#define VMAX 8.0f           /* vitesse la plus grande de la tête sous le doigt */
#define XF_MAX 480          /* fondu au raccord d'une boucle, en trames */
#define MOTOR_S 0.09f       /* inertie du « moteur » : temps pour prendre une nouvelle vitesse */
#define STOP_S 0.18f        /* … et pour s'arrêter à la pause, comme une bande qu'on freine */
#define MOTOR_LIN_S 2.0f    /* pente la plus douce du moteur (0 à ×1 en 2 s) : la fin de course est franche */
#define SCR_S 0.006f        /* sous le doigt, la tête n'a presque plus d'inertie */
#define SCR_FF_S 0.012f     /* lissage de la vitesse du doigt (le tactile est lu toutes les 10 ms) */
#define SCR_POS_S 0.08f     /* temps pour résorber l'écart de position avec le doigt */
#define FADE_V 12.0f        /* le son s'efface sous 1/12 de la vitesse normale : à l'arrêt, silence */
#define DECLICK 0.994f      /* après un saut de la tête, la marche du signal s'efface en ~4 ms */

static int16_t tape[N * 2] FX_BIG;

/* --- Réglages, écrits par l'interface ------------------------------------------------------- */

static volatile uint16_t p_speed = 1000, p_loop_ms;
static volatile bool p_open, p_reverse, p_ambient, p_scratch;
static volatile uint8_t p_depth = 60;
static volatile int32_t p_scr_in;       /* cumul des rotations du doigt, en FX_TURN_UNITS */
static volatile int32_t p_scr_vel;      /* sa vitesse, en unités par seconde */
static volatile uint32_t p_scr_seq;     /* compte les appels de fx_scratch : l'écran lit-il encore le doigt ? */

/* --- État du moteur (tâche audio) ----------------------------------------------------------- */

static uint32_t rate = 48000;
static uint64_t w, w_top;       /* trames écrites depuis la remise à zéro ; plus haut atteint */
static int64_t cut;             /* la bande ne fait suite à elle-même qu'à partir d'ici (fx_tape_cut) */
static int64_t ip;              /* tête de lecture : trame entière… */
static float frac;              /* … et fraction, 0 ≤ frac < 1 */
static float v = 1.0f;          /* vitesse de la tête, signée, 1 = normale */
static bool engaged, hold, starved;
static uint32_t reserve;
static bool loop_on;
static int64_t la, lb;          /* boucle : [la, lb) */
static uint32_t loop_len, loop_xf;
static uint16_t loop_ms_cur;
static float pend, scr_v;       /* scratch : écart de position à résorber (trames), vitesse lissée */
static int32_t scr_seen;
static uint32_t scr_seq, scr_quiet;     /* dernier appel vu, trames rendues depuis */
static bool scr_was;
static float last_l, last_r, jl, jr;
static bool declick;

/* État montré à l'interface */
static volatile uint16_t s_angle, s_speed_now, s_loop_ms;
static volatile uint32_t s_behind_ms, s_ends;
static volatile bool s_at_live;

/* --- Mode Ambient --------------------------------------------------------------------------- */

#define GRAINS 8
typedef struct {
    bool on;
    int64_t ip;
    float frac, step;       /* position et pas de lecture (hauteur ; négatif = à l'envers) */
    float gl, gr, inv_len;
    uint32_t n, len;
    bool in_loop;           /* pris dans la boucle : il y tourne, quelle que soit sa longueur */
} grain_t;
static grain_t grains[GRAINS];
static int32_t spawn_in;
static uint32_t rng = 0x2F6E2B1u;
static float amb;                   /* niveau du mode, 0..1 : monte et descend en fondu */
static float amb_depth = -1.0f;     /* profondeur pour laquelle les réglages ci-dessous sont calculés */
static float dry_g, cloud_g, rev_g, in_lp_k, in_hp_k;
static float in_lp_l, in_lp_r, in_hp_l, in_hp_r;

/* Réverbération : huit lignes à retard bouclées par une matrice de Hadamard */
#define RV_LINES 8
#define RV_MAX 4096
static float rv[RV_LINES][RV_MAX] FX_BIG;
static uint32_t rv_len[RV_LINES], rv_pos[RV_LINES];
static float rv_lp[RV_LINES], rv_g[RV_LINES], rv_damp;

static float rnd(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return (float)(rng >> 8) * (1.0f / 16777216.0f);
}

/* Plus ancienne trame accessible : ce que la bande n'a pas encore recouvert, et pas avant la
 * dernière coupe (ce qui la précède n'est plus dans la continuité de l'écoute) */
static int64_t oldest(void)
{
    int64_t o = w_top > N ? (int64_t)(w_top - N) : 0;
    return o > cut ? o : cut;
}

/* Lecture de la bande à la position i + x (0 ≤ x < 1), interpolation de Hermite sur 4 points.
 * L'indice est replié : quelle que soit la position, la lecture reste dans la bande. */
static inline void tape_read(int64_t i, float x, float *l, float *r)
{
    const int16_t *s1 = &tape[((uint64_t)i & MASK) * 2];
    if (x == 0.0f) {
        *l = s1[0];
        *r = s1[1];
        return;
    }
    const int16_t *s0 = &tape[((uint64_t)(i - 1) & MASK) * 2];
    const int16_t *s2 = &tape[((uint64_t)(i + 1) & MASK) * 2];
    const int16_t *s3 = &tape[((uint64_t)(i + 2) & MASK) * 2];
    for (int c = 0; c < 2; c++) {
        float ym = s0[c], y0 = s1[c], y1 = s2[c], y2 = s3[c];
        float c1 = 0.5f * (y1 - ym);
        float c2 = ym - 2.5f * y0 + 2.0f * y1 - 0.5f * y2;
        float c3 = 0.5f * (y2 - ym) + 1.5f * (y0 - y1);
        float o = ((c3 * x + c2) * x + c1) * x + y0;
        if (c)
            *r = o;
        else
            *l = o;
    }
}

/* Lecture dans la boucle : ses dernières trames se fondent dans celles qui précèdent son début, si
 * bien que le raccord ne s'entend pas, dans un sens comme dans l'autre. */
static inline void loop_read(int64_t i, float x, float *l, float *r)
{
    tape_read(i, x, l, r);
    if (i >= lb - (int64_t)loop_xf) {
        float t = ((float)(i - (lb - (int64_t)loop_xf)) + x) / (float)loop_xf;
        float l2, r2;
        tape_read(i - (int64_t)loop_len, x, &l2, &r2);
        *l += (l2 - *l) * t;
        *r += (r2 - *r) * t;
    }
}

static inline void head_read(float *l, float *r)
{
    if (loop_on)
        loop_read(ip, frac, l, r);
    else
        tape_read(ip, frac, l, r);
}

static inline int16_t to_pcm(float x)
{
    int32_t s = (int32_t)(x >= 0.0f ? x + 0.5f : x - 0.5f);
    return (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
}

/* Écrêtage doux au-dessus de -2,7 dB : plusieurs grains et la réverbération s'additionnent */
static inline float soft(float x)
{
    const float t = 24000.0f, room = 32767.0f - t;
    if (x > t) {
        float e = (x - t) / room;
        return t + room * e / (1.0f + e);
    }
    if (x < -t) {
        float e = (-x - t) / room;
        return -t - room * e / (1.0f + e);
    }
    return x;
}

static void amb_clear(void)
{
    memset(grains, 0, sizeof grains);
    memset(rv, 0, sizeof rv);
    memset(rv_lp, 0, sizeof rv_lp);
    in_lp_l = in_lp_r = in_hp_l = in_hp_r = 0.0f;
    spawn_in = 0;
}

/* Réglages du mode selon la profondeur d (0..1) : durée de la réverbération, part de la radio */
static void amb_setup(float d)
{
    static const uint16_t base[RV_LINES] = {1481, 1783, 2083, 2399, 2707, 3011, 3323, 3671};
    float rt60 = 1.5f + 6.5f * d;
    for (int i = 0; i < RV_LINES; i++) {
        uint32_t len = ((uint32_t)base[i] * (rate / 100) / 480) | 1u;
        if (len > RV_MAX)
            len = RV_MAX;
        if (len != rv_len[i]) {
            rv_len[i] = len;
            rv_pos[i] = 0;
        }
        rv_g[i] = powf(10.0f, -3.0f * (float)len / (rt60 * (float)rate));
    }
    float fs = (float)rate;
    rv_damp = 1.0f - expf(-6.2832f * (7000.0f - 4000.0f * d) / fs);
    in_lp_k = 1.0f - expf(-6.2832f * 5000.0f / fs);
    in_hp_k = 1.0f - expf(-6.2832f * 150.0f / fs);
    float k = 1.0f - d;
    dry_g = k * sqrtf(k);
    cloud_g = 0.50f + 0.25f * d;
    rev_g = 0.16f + 0.10f * d;
    amb_depth = d;
}

/* Lance un grain dans la voie g : un fragment de 0,25 à 1,5 s pris derrière la tête (ou dans la
 * boucle), à l'octave grave, à l'unisson, à la quinte ou à l'octave, parfois à l'envers. */
static void grain_spawn(grain_t *g, float d)
{
    uint32_t len = (uint32_t)((float)rate * (0.25f + 0.35f * rnd() + 0.9f * d * rnd()));
    float p = rnd(), pitch;
    if (p < 0.05f + 0.30f * d)
        pitch = 0.5f;
    else if (p < 0.05f + 0.55f * d)
        pitch = 2.0f;
    else if (p < 0.05f + 0.65f * d)
        pitch = 1.5f;
    else
        pitch = 1.0f;
    bool rev = rnd() < 0.15f + 0.30f * d;
    float pan = rnd(), amp = 0.6f + 0.4f * rnd();
    if (loop_on) {
        /* Dans la boucle, le grain part de n'importe où et y tourne : une boucle plus courte que lui
         * donne quand même sa matière */
        g->ip = la + (int64_t)(rnd() * (float)loop_len);
        g->in_loop = true;
    } else {
        int64_t extent = (int64_t)((float)len * pitch) + 8;
        int64_t r_lo = ip - (int64_t)((float)rate * (1.0f + 7.0f * d)), r_hi = ip - 16;
        /* La bande avance pendant que le grain joue : on se tient à distance de son bout le plus ancien */
        int64_t safe = oldest() + 2 + 2 * (int64_t)len + (int64_t)rate;
        if (r_lo < safe)
            r_lo = safe;
        if (r_hi > (int64_t)w - 3)
            r_hi = (int64_t)w - 3;
        if (r_hi - r_lo < extent + 16)
            return;                         /* pas encore assez de bande */
        int64_t start = r_lo + (int64_t)(rnd() * (float)(r_hi - r_lo - extent));
        g->ip = rev ? start + extent - 4 : start + 2;
        g->in_loop = false;
    }
    g->frac = 0.0f;
    g->step = rev ? -pitch : pitch;
    g->len = len;
    g->inv_len = 1.0f / (float)len;
    g->n = 0;
    g->gl = amp * sqrtf(1.0f - pan);
    g->gr = amp * sqrtf(pan);
    g->on = true;
}

/* Une trame du mode Ambient : (l, r) est le son de la tête principale, remplacé par le mélange */
static inline void amb_frame(float *l, float *r, float d)
{
    if (--spawn_in <= 0) {
        for (int i = 0; i < GRAINS; i++)
            if (!grains[i].on) {
                grain_spawn(&grains[i], d);
                break;
            }
        float avg = 0.42f + 0.45f * d;      /* durée moyenne d'un grain : 5 à 6 se recouvrent */
        spawn_in = (int32_t)((float)rate * avg / 5.5f * (0.5f + rnd()));
    }
    float cl = 0.0f, cr = 0.0f;
    for (int i = 0; i < GRAINS; i++) {
        grain_t *g = &grains[i];
        if (!g->on)
            continue;
        float sl, sr;
        if (g->in_loop && loop_on) {
            /* la boucle a pu changer depuis son départ : il s'y replie */
            if (g->ip >= lb || g->ip < la) {
                int64_t o = (g->ip - la) % (int64_t)loop_len;
                g->ip = la + (o < 0 ? o + (int64_t)loop_len : o);
            }
            loop_read(g->ip, g->frac, &sl, &sr);
        } else {
            tape_read(g->ip, g->frac, &sl, &sr);
        }
        float x = (float)g->n * g->inv_len;
        float t = 4.0f * x * (1.0f - x);
        float m = 0.5f * (sl + sr) * t * t;
        cl += m * g->gl;
        cr += m * g->gr;
        g->frac += g->step;
        int32_t k = (int32_t)g->frac;
        if (g->frac < (float)k)
            k--;
        g->ip += k;
        g->frac -= (float)k;
        if (++g->n >= g->len)
            g->on = false;
    }
    /* Entrée de la réverbération : sans l'extrême grave, qui s'y accumulerait, ni l'extrême aigu */
    in_lp_l += (cl - in_lp_l) * in_lp_k;
    in_lp_r += (cr - in_lp_r) * in_lp_k;
    in_hp_l += (in_lp_l - in_hp_l) * in_hp_k;
    in_hp_r += (in_lp_r - in_hp_r) * in_hp_k;
    float xl = in_lp_l - in_hp_l, xr = in_lp_r - in_hp_r;

    float x[RV_LINES];
    for (int i = 0; i < RV_LINES; i++)
        x[i] = rv[i][rv_pos[i]];
    float ol = x[0] + x[2] + x[4] + x[6], orr = x[1] + x[3] + x[5] + x[7];
    for (int i = 0; i < RV_LINES; i++) {
        rv_lp[i] += (x[i] - rv_lp[i]) * rv_damp;
        x[i] = rv_lp[i] * rv_g[i];
    }
    for (int h = 1; h < RV_LINES; h <<= 1)          /* transformée de Hadamard rapide */
        for (int i = 0; i < RV_LINES; i += h << 1)
            for (int j = i; j < i + h; j++) {
                float a = x[j], b = x[j + h];
                x[j] = a + b;
                x[j + h] = a - b;
            }
    for (int i = 0; i < RV_LINES; i++) {
        rv[i][rv_pos[i]] = x[i] * 0.35355339f + ((i & 1) ? xr : xl) * 0.5f;
        if (++rv_pos[i] >= rv_len[i])
            rv_pos[i] = 0;
    }
    float dry = 1.0f + amb * (dry_g - 1.0f);
    *l = soft(*l * dry + (cl * cloud_g + ol * rev_g) * amb);
    *r = soft(*r * dry + (cr * cloud_g + orr * rev_g) * amb);
}

/* --- Réglages ------------------------------------------------------------------------------- */

void fx_open(bool open)
{
    p_open = open;
}

void fx_set_speed(uint16_t permille)
{
    p_speed = permille < FX_SPEED_MIN ? FX_SPEED_MIN : permille > FX_SPEED_MAX ? FX_SPEED_MAX : permille;
}

void fx_set_reverse(bool on)
{
    p_reverse = on;
}

void fx_set_loop(uint16_t ms)
{
    p_loop_ms = !ms ? 0 : ms < FX_LOOP_MIN_MS ? FX_LOOP_MIN_MS : ms > FX_LOOP_MAX_MS ? FX_LOOP_MAX_MS : ms;
}

void fx_set_ambient(bool on)
{
    p_ambient = on;
}

void fx_set_depth(uint8_t percent)
{
    p_depth = percent > 100 ? 100 : percent;
}

void fx_scratch(bool on, int32_t delta, uint32_t dt_ms)
{
    p_scr_seq++;
    if (on) {
        p_scr_in += delta;
        if (dt_ms)
            p_scr_vel = delta * 1000 / (int32_t)(dt_ms > 1000 ? 1000 : dt_ms);
    } else {
        p_scr_vel = 0;
    }
    p_scratch = on;
}

void fx_reset(void)
{
    p_speed = 1000;
    p_reverse = false;
    p_loop_ms = 0;
    p_ambient = false;
    p_scratch = false;
}

bool fx_neutral(void)
{
    return p_speed == 1000 && !p_reverse && !p_loop_ms && !p_ambient && !p_scratch;
}

bool fx_shifts(void)
{
    return p_speed != 1000 || p_reverse || p_loop_ms || p_scratch;
}

void fx_get(fx_status_t *st)
{
    st->engaged = engaged;
    st->speed = p_speed;
    st->speed_now = s_speed_now;
    st->reverse = p_reverse;
    st->ambient = p_ambient;
    st->scratching = p_scratch;
    st->loop_set = p_loop_ms;
    st->loop_ms = st->loop_set ? s_loop_ms : 0;
    st->depth = p_depth;
    st->angle = s_angle;
    st->behind_ms = s_behind_ms;
    st->at_live = s_at_live;
    st->ends = s_ends;
}

/* --- Moteur --------------------------------------------------------------------------------- */

void fx_init(void)
{
    memset(tape, 0, sizeof tape);
    amb_clear();
    fx_reset();
    p_open = false;
    engaged = hold = false;
    amb = 0.0f;
    fx_tape_reset(48000);
}

static void loop_off(void)
{
    loop_on = false;
    loop_ms_cur = 0;
    p_loop_ms = 0;
}

bool fx_wanted(void)
{
    if (p_open || !fx_neutral())
        return true;
    if (!engaged)
        return false;
    /* Réglages revenus au neutre : on attend que la tête ait fini de reprendre sa vitesse (ou de
     * s'arrêter, en pause) et que le mode Ambient se soit éteint */
    bool rest = hold ? v == 0.0f : v == 1.0f && frac == 0.0f;
    return !(rest && amb == 0.0f && jl == 0.0f && jr == 0.0f && !declick && !scr_was && !loop_on);
}

void fx_tape_reset(uint32_t r)
{
    w = w_top = 0;
    cut = 0;
    ip = 0;
    frac = 0.0f;
    starved = false;
    loop_off();
    p_reverse = false;
    pend = 0.0f;
    jl = jr = last_l = last_r = 0.0f;
    declick = false;
    for (int i = 0; i < GRAINS; i++)
        grains[i].on = false;
    if (r != rate) {
        rate = r;
        amb_depth = -1.0f;
        amb_clear();
    }
}

uint32_t fx_rate(void)
{
    return rate;
}

void fx_tape_write(const int16_t *frames, uint32_t n)
{
    while (n) {
        uint32_t at = (uint32_t)(w & MASK), run = N - at;
        if (run > n)
            run = n;
        memcpy(&tape[at * 2], frames, run * 4);
        frames += run * 2;
        w += run;
        n -= run;
    }
    if (w > w_top)
        w_top = w;
}

void fx_tape_rewind(uint32_t n)
{
    w -= n > w ? w : n;
    if (cut > (int64_t)w)
        cut = (int64_t)w;
    if (ip > (int64_t)w) {
        ip = (int64_t)w;
        frac = 0.0f;
    }
    if (loop_on && lb > (int64_t)w - 3)
        loop_off();
}

void fx_engage(uint32_t behind)
{
    if (behind > w)
        behind = (uint32_t)w;
    ip = (int64_t)(w - behind);
    if (ip < cut)
        ip = cut;
    frac = 0.0f;
    v = hold ? 0.0f : 1.0f;
    starved = false;
    loop_on = false;
    loop_ms_cur = 0;
    scr_was = false;
    pend = 0.0f;
    jl = jr = 0.0f;
    declick = false;
    engaged = true;
}

void fx_disengage(void)
{
    engaged = false;
    loop_on = false;
    loop_ms_cur = 0;
    scr_was = false;
    if (amb != 0.0f) {
        amb = 0.0f;
        amb_clear();
    }
    s_speed_now = 1000;
    s_at_live = false;
}

void fx_set_hold(bool h)
{
    hold = h;
}

void fx_set_reserve(uint32_t frames)
{
    reserve = frames;
}

uint32_t fx_ahead(void)
{
    return (int64_t)w > ip ? (uint32_t)((int64_t)w - ip) : 0;
}

bool fx_steady(void)
{
    return engaged && v == 1.0f && !hold && !loop_on && !scr_was && !starved;
}

/* Recopie n trames de bande à partir de la tête, qui avance */
static void copy_out(int16_t *out, uint32_t n)
{
    while (n) {
        uint32_t at = (uint32_t)((uint64_t)ip & MASK), run = N - at;
        if (run > n)
            run = n;
        memcpy(out, &tape[at * 2], run * 4);
        out += run * 2;
        ip += run;
        n -= run;
    }
}

uint32_t fx_drain(int16_t *out, uint32_t n)
{
    uint32_t avail = fx_ahead();
    if (avail > n)
        avail = n;
    frac = 0.0f;
    copy_out(out, avail);
    return avail;
}

int32_t fx_jump(int32_t frames)
{
    int64_t lo = oldest() + 1, hi = (int64_t)w - 3;
    if (hi < lo)
        return frames;
    int64_t from = ip, to = ip + frames;
    if (to > hi)
        to = hi;
    if (to < lo)
        to = lo;
    loop_off();
    ip = to;
    frac = 0.0f;
    starved = false;
    declick = true;
    return frames - (int32_t)(to - from);
}

void fx_tape_cut(void)
{
    loop_off();
    p_reverse = false;
    cut = (int64_t)w;
    ip = (int64_t)w;
    frac = 0.0f;
    pend = 0.0f;
    declick = true;
}

/* Prend en compte la boucle demandée : une nouvelle boucle finit là où est la tête, qui repart de
 * son début ; changer sa longueur en garde la fin. */
static void loop_update(uint16_t ms)
{
    if (ms == loop_ms_cur)
        return;
    loop_ms_cur = ms;
    if (!ms) {
        loop_on = false;
        return;
    }
    if (!loop_on) {
        lb = ip;
        if (lb > (int64_t)w - 3)
            lb = (int64_t)w - 3;
    }
    int64_t len = (int64_t)ms * rate / 1000, floor_a = oldest() + XF_MAX + 2;
    if (lb - len < floor_a)
        len = lb - floor_a;                 /* pas assez de bande : boucle plus courte */
    if (len < (int64_t)rate * FX_LOOP_MIN_MS / 2000) {
        loop_off();
        return;
    }
    la = lb - len;
    loop_len = (uint32_t)len;
    loop_xf = loop_len / 4 < XF_MAX ? loop_len / 4 : XF_MAX;
    if (!loop_on) {
        ip = la;
        frac = 0.0f;
    } else {
        while (ip < la)
            ip += len;
        while (ip >= lb)
            ip -= len;
    }
    declick = true;
    loop_on = true;
    s_loop_ms = (uint16_t)(len * 1000 / rate);
}

void fx_render(int16_t *out, uint32_t n)
{
    const float speed = (float)p_speed * 0.001f, fs = (float)rate;
    const bool rev = p_reverse, scratch = p_scratch, amb_want = p_ambient;
    loop_update(p_loop_ms);

    const int64_t margin = (int64_t)rate * FX_LIVE_MS / 1000, near = (int64_t)rate / 20;
    if (starved && ((int64_t)w - ip) + (int64_t)reserve >= margin)
        starved = false;        /* de quoi tenir : la lecture reprend */

    /* Au neutre, la bande part telle quelle, au bit près */
    if (!scratch && !scr_was && !hold && !rev && !loop_on && !amb_want && amb == 0.0f && speed == 1.0f &&
        v == 1.0f && frac == 0.0f && jl == 0.0f && jr == 0.0f && !declick) {
        uint32_t avail = starved ? 0 : fx_ahead();
        if (avail > n)
            avail = n;
        copy_out(out, avail);
        if (avail) {
            last_l = out[2 * avail - 2];
            last_r = out[2 * avail - 1];
        }
        if (avail < n) {
            /* Plus rien de décodé : silence, jusqu'à ce qu'il y ait de nouveau de quoi tenir */
            memset(&out[2 * avail], 0, (n - avail) * 4);
            starved = true;
            last_l = last_r = 0.0f;
        }
        s_speed_now = starved ? 0 : 1000;
        s_at_live = false;
        s_angle = (uint16_t)((uint64_t)ip % (rate / 1000 * FX_TURN_MS) * FX_TURN_UNITS / (rate / 1000 * FX_TURN_MS));
        s_behind_ms = (uint32_t)((ip - oldest()) * 1000 / rate);
        return;
    }

    const int64_t lo = oldest() + 1, hi = (int64_t)w - 3;
    if (ip > hi) {
        /* la tête est au bout de la bande (retour au direct, bande reculée) */
        ip = hi < lo ? lo : hi;
        frac = 0.0f;
        if (!scratch && !hold && !rev)
            starved = true;
    }
    float vt_nom = hold ? 0.0f : rev ? -speed : speed;
    float a = 1.0f / ((hold ? STOP_S : MOTOR_S) * fs);
    float vff = 0.0f;
    const float a_ff = 1.0f / (SCR_FF_S * fs), kp = 1.0f / (SCR_POS_S * fs), slope = 1.0f / (MOTOR_LIN_S * fs);
    if (scratch) {
        if (!scr_was) {
            pend = 0.0f;
            scr_v = v;
            scr_seen = p_scr_in;
            scr_seq = p_scr_seq;
            scr_quiet = 0;
        }
        int32_t d = p_scr_in - scr_seen;
        scr_seen += d;
        pend += (float)d * (fs * (FX_TURN_MS / 1000.0f) / FX_TURN_UNITS);
        if (pend > fs)
            pend = fs;
        if (pend < -fs)
            pend = -fs;
        vff = (float)p_scr_vel * (FX_TURN_MS / 1000.0f / FX_TURN_UNITS);
        a = 1.0f / (SCR_S * fs);
        /* L'écran donne le doigt à chaque lecture du tactile, même immobile. Sans nouvelles depuis
         * 0,2 s, c'est que sa tâche n'a pas la main : sa dernière vitesse ne vaut plus rien. */
        if (p_scr_seq != scr_seq) {
            scr_seq = p_scr_seq;
            scr_quiet = 0;
        } else if (scr_quiet < rate) {
            scr_quiet += n;
        }
        if (scr_quiet > rate / 5)
            vff = 0.0f;
    }
    scr_was = scratch;

    const float depth = (float)p_depth * 0.01f;
    const bool amb_run = amb_want || amb != 0.0f;
    if (amb_run && depth != amb_depth)
        amb_setup(depth);
    const float amb_step = 1.0f / (0.4f * fs);
    bool limited = false;

    for (uint32_t i = 0; i < n; i++) {
        const bool frozen = starved || hi < lo;
        float vt = vt_nom;
        if (scratch) {
            scr_v += (vff - scr_v) * a_ff;
            vt = scr_v + pend * kp;
            if (vt > VMAX)
                vt = VMAX;
            if (vt < -VMAX)
                vt = -VMAX;
        }
        /* On ne dépasse pas le direct : près de lui, pas plus vite que lui. Ni le décodeur : sous le
         * doigt la tête peut aller huit fois plus vite que la lecture, plus vite qu'il ne fournit. */
        if (vt > 1.0f && !loop_on) {
            int64_t ahead = (int64_t)w - ip;
            bool live = ahead + (int64_t)reserve < margin;
            if (live || ahead < near) {
                vt = 1.0f;
                limited = live;
                if (pend > 0.0f)
                    pend = 0.0f;    /* le doigt demande l'impossible : le disque glisse sous lui */
            }
        }
        float dv = (vt - v) * a;
        if (!scratch) {
            /* Le moteur finit sa course sur une pente constante, pas sur une asymptote : la vitesse
             * demandée est atteinte exactement, et la bande repart au bit près */
            float e = vt - v;
            if (e < slope && e > -slope)
                dv = e;
            else if (dv >= 0.0f && dv < slope)
                dv = slope;
            else if (dv < 0.0f && dv > -slope)
                dv = -slope;
        }
        v += dv;
        if (!scratch && dv != 0.0f && v - vt < slope * 0.01f && vt - v < slope * 0.01f)
            v = vt;
        if (v == 1.0f && frac != 0.0f)
            frac = 0.0f;        /* de retour à la vitesse normale : de nouveau sur les trames mêmes */

        float l = 0.0f, r = 0.0f;
        if (!frozen) {
            frac += v;
            int32_t k = (int32_t)frac;
            if (frac < (float)k)
                k--;
            ip += k;
            frac -= (float)k;
            if (scratch)
                pend -= v;
            if (loop_on) {
                if (ip >= lb)
                    ip -= (int64_t)loop_len;
                else if (ip < la)
                    ip += (int64_t)loop_len;
            } else if (ip > hi) {
                /* plus rien devant : la tête attend la suite */
                ip = hi;
                frac = 0.0f;
                if (pend > 0.0f)
                    pend = 0.0f;
                if (scratch || hold || v <= 0.0f)
                    v = v > 0.0f ? 0.0f : v;
                else
                    starved = true;
            } else if (ip < lo) {
                /* début de la bande : la lecture à l'envers s'arrête là et repart à l'endroit */
                ip = lo;
                frac = 0.0f;
                if (v < 0.0f)
                    v = 0.0f;
                if (pend < 0.0f)
                    pend = 0.0f;
                if (p_reverse && !scratch) {
                    p_reverse = false;
                    vt_nom = hold ? 0.0f : speed;
                    s_ends++;
                }
            }
            head_read(&l, &r);
            float g = (v < 0.0f ? -v : v) * FADE_V;
            if (g < 1.0f) {
                l *= g;
                r *= g;
            }
        }
        if (declick) {
            jl = last_l - l;
            jr = last_r - r;
            declick = false;
        }
        if (jl != 0.0f || jr != 0.0f) {
            l += jl;
            r += jr;
            jl *= DECLICK;
            jr *= DECLICK;
            if (jl < 0.5f && jl > -0.5f)
                jl = 0.0f;
            if (jr < 0.5f && jr > -0.5f)
                jr = 0.0f;
        }
        last_l = l;
        last_r = r;

        if (amb_run) {
            amb += amb_want ? amb_step : -amb_step;
            if (amb > 1.0f)
                amb = 1.0f;
            if (amb < 0.0f)
                amb = 0.0f;
            amb_frame(&l, &r, depth);
        }
        out[2 * i] = to_pcm(l);
        out[2 * i + 1] = to_pcm(r);
    }
    if (amb_run && !amb_want && amb == 0.0f)
        amb_clear();            /* éteint : la prochaine fois repartira du silence */

    float av = v < 0.0f ? -v : v;
    s_speed_now = (uint16_t)(starved ? 0.0f : av * 1000.0f + 0.5f);
    s_at_live = limited;
    uint32_t turn = rate / 1000 * FX_TURN_MS;
    s_angle = (uint16_t)(((uint64_t)ip % turn * FX_TURN_UNITS + (uint64_t)(frac * FX_TURN_UNITS)) / turn);
    s_behind_ms = (uint32_t)((ip - oldest()) * 1000 / rate);
}
