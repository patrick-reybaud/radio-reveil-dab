#include "tones.h"

#include <math.h>
#include <string.h>

#define PI 3.14159265f

const char *tone_name(uint8_t id)
{
    static const char *const names[TONE_COUNT] = {
        "Réveil à cloches", "Réveil digital 80", "Synthé planant", "Carillon doux", "Bip simple",
    };
    return id < TONE_COUNT ? names[id] : names[0];
}

static float rnd(tone_gen_t *g)   /* bruit blanc -1..1 */
{
    g->rnd = g->rnd * 1664525u + 1013904223u;
    return (float)(int32_t)g->rnd / 2147483648.0f;
}

static float mtof(float note)
{
    return 440.0f * powf(2.0f, (note - 69.0f) / 12.0f);
}

/* --- Résonateurs : un mode de vibration (cloche, lame) = filtre à deux pôles ------------ */

static void res_add(tone_gen_t *g, float freq, float t60, float gain, uint8_t ch)
{
    if (g->nres >= TONE_RES_MAX || freq >= 0.45f * (float)g->rate)
        return;
    tone_res_t *r = &g->res[g->nres++];
    float w = 2.0f * PI * freq / (float)g->rate;
    float rr = powf(10.0f, -3.0f / (t60 * (float)g->rate));
    r->a1 = 2.0f * rr * cosf(w);
    r->a2 = -rr * rr;
    r->in_gain = gain * sinf(w);   /* amplitude de la réponse ≈ gain */
    r->y1 = r->y2 = 0;
    r->ch = ch;
}

static inline float res_tick(tone_res_t *r, float x)
{
    float y = r->a1 * r->y1 + r->a2 * r->y2 + x * r->in_gain;
    r->y2 = r->y1;
    r->y1 = y;
    return y;
}

/* Frappe des résonateurs [first, first+count) */
static void strike(tone_gen_t *g, int first, int count, float force)
{
    for (int i = first; i < first + count && i < g->nres; i++)
        g->res[i].y1 += force * g->res[i].in_gain;   /* impulsion : amplitude ≈ force × gain */
}

static void res_out(tone_gen_t *g, float *l, float *r)
{
    for (int i = 0; i < g->nres; i++) {
        float y = res_tick(&g->res[i], 0);
        if (g->res[i].ch != 1)
            *l += y;
        if (g->res[i].ch != 0)
            *r += y;
    }
}

/* --- Réveil mécanique : un marteau bat entre deux petites cloches ------------------------- */

static const float BELL_RATIO[4] = {1.0f, 2.32f, 3.75f, 5.2f};
static const float BELL_T60[4] = {0.9f, 0.35f, 0.18f, 0.1f};
static const float BELL_GAIN[4] = {1.0f, 0.45f, 0.3f, 0.15f};

static void bell_init(tone_gen_t *g)
{
    for (int b = 0; b < 2; b++)
        for (int m = 0; m < 4; m++)
            res_add(g, (b ? 2480.0f : 2150.0f) * BELL_RATIO[m], BELL_T60[m], BELL_GAIN[m], (uint8_t)b);
}

static void bell_frame(tone_gen_t *g, float *l, float *r)
{
    const uint32_t period = g->rate * 4, ring = g->rate * 26 / 10, hit = g->rate / 18;
    uint32_t t = g->n % period;
    if (t < ring && t % hit == 0) {
        int b = (int)(t / hit) & 1;
        strike(g, b * 4, 4, 0.9f + 0.2f * rnd(g));
        g->click_env = 1.0f;
    }
    float L = 0, R = 0;
    res_out(g, &L, &R);
    /* claquement du marteau : bruit très bref */
    float click = rnd(g) * g->click_env * 0.12f;
    g->click_env *= 0.985f;
    *l = 0.28f * (L + 0.35f * R) + click;
    *r = 0.28f * (R + 0.35f * L) + click;
}

/* --- Réveil digital des années 80 : buzzer piézo en salves de quatre bips ----------------- */

static float env_gate(uint32_t t, uint32_t on, uint32_t len, uint32_t ramp)
{
    if (t < on || t >= on + len)
        return 0;
    uint32_t a = t - on, b = on + len - t;
    float e = 1.0f;
    if (a < ramp)
        e = (float)a / (float)ramp;
    if (b < ramp)
        e = (float)b / (float)ramp;
    return e;
}

static void digital_frame(tone_gen_t *g, float *l, float *r)
{
    const uint32_t ms = g->rate / 1000;
    uint32_t t = g->n % g->rate;   /* période 1 s */
    float e = 0;
    for (int i = 0; i < 4; i++)
        e += env_gate(t, (uint32_t)i * 140 * ms, 70 * ms, ms);
    g->osc_ph += 2.0f * PI * 3150.0f / (float)g->rate;
    if (g->osc_ph > 2.0f * PI)
        g->osc_ph -= 2.0f * PI;
    /* carré limité aux harmoniques 1, 3 et 5 (pas de repliement) ; sin 3p et sin 5p par
     * les polynômes de Tchebychev */
    float x = sinf(g->osc_ph), x2 = x * x;
    float s = x + (3 * x - 4 * x * x2) / 3 + (5 * x - 20 * x * x2 + 16 * x * x2 * x2) / 5;
    *l = *r = 0.3f * e * s;
}

/* --- Bip simple ---------------------------------------------------------------------------- */

static void beep_frame(tone_gen_t *g, float *l, float *r)
{
    const uint32_t ms = g->rate / 1000;
    uint32_t t = g->n % (g->rate * 2);
    float e = 0;
    for (int i = 0; i < 3; i++)
        e += env_gate(t, (uint32_t)i * 300 * ms, 200 * ms, 5 * ms);
    g->osc_ph += 2.0f * PI * 880.0f / (float)g->rate;
    if (g->osc_ph > 2.0f * PI)
        g->osc_ph -= 2.0f * PI;
    *l = *r = 0.35f * e * sinf(g->osc_ph);
}

/* --- Carillon doux : trois lames montantes ------------------------------------------------- */

static const float CHIME_NOTE[3] = {1046.5f, 1318.5f, 1568.0f};

static void chime_init(tone_gen_t *g)
{
    static const uint8_t pan[3] = {0, 2, 1};
    for (int n = 0; n < 3; n++) {
        res_add(g, CHIME_NOTE[n], 2.0f, 1.0f, pan[n]);
        res_add(g, CHIME_NOTE[n] * 2.76f, 0.6f, 0.25f, pan[n]);
        res_add(g, CHIME_NOTE[n] * 5.40f, 0.25f, 0.1f, pan[n]);
    }
}

static void chime_frame(tone_gen_t *g, float *l, float *r)
{
    uint32_t t = g->n % (g->rate * 3);
    for (int n = 0; n < 3; n++)
        if (t == (uint32_t)n * g->rate * 28 / 100)
            strike(g, n * 3, 3, 1.0f);
    float L = 0, R = 0;
    res_out(g, &L, &R);
    *l = 0.42f * L;
    *r = 0.42f * R;
}

/* --- Changement de source : trois notes de cloche, une seule fois ---------------------------
 * Sol, si, ré : un accord parfait, plus grave et plus court que le carillon du réveil, pour qu'on ne les
 * confonde pas. Frappe douce (peu d'harmoniques), les trois notes sur les deux voies : le haut-parleur du
 * poste et une enceinte en stéréo les entendent toutes. */

static const float SWITCH_NOTE[3] = {783.99f, 987.77f, 1174.66f};
#define SWITCH_STEP_MS 170u
#define SWITCH_LEVEL 0.20f

static void switch_init(tone_gen_t *g)
{
    for (int n = 0; n < 3; n++) {
        float f = SWITCH_NOTE[g->id == TONE_SWITCH_UP ? n : 2 - n];
        res_add(g, f, 1.0f, 1.0f, 2);
        res_add(g, f * 2.76f, 0.35f, 0.16f, 2);
        res_add(g, f * 5.40f, 0.12f, 0.05f, 2);
    }
}

static void switch_frame(tone_gen_t *g, float *l, float *r)
{
    for (int n = 0; n < 3; n++)
        if (g->n == (uint32_t)n * (g->rate * SWITCH_STEP_MS / 1000u))
            strike(g, n * 3, 3, 1.0f);
    float L = 0, R = 0;
    res_out(g, &L, &R);
    *l = SWITCH_LEVEL * L;
    *r = SWITCH_LEVEL * R;
}

/* --- Synthétiseur planant : nappe filtrée, arpège et écho stéréo --------------------------- */

/* Dents de scie à bande limitée (PolyBLEP) */
static float saw(float *ph, float inc)
{
    *ph += inc;
    if (*ph >= 1.0f)
        *ph -= 1.0f;
    float t = *ph, v = 2.0f * t - 1.0f;
    if (t < inc) {
        t /= inc;
        v -= t + t - t * t - 1.0f;
    } else if (t > 1.0f - inc) {
        t = (t - 1.0f) / inc;
        v -= t * t + t + t + 1.0f;
    }
    return v;
}

/* Filtre d'état variable (Chamberlin), sortie passe-bas ; k = 2 sin(π fc / fs) */
static float svf(tone_svf_t *f, float in, float k, float q)
{
    f->lp += k * f->bp;
    float hp = in - f->lp - q * f->bp;
    f->bp += k * hp;
    return f->lp;
}

/* Accords (notes MIDI) : la mineur, fa, ré mineur, mi */
static const uint8_t CHORDS[4][3] = {{57, 60, 64}, {53, 57, 60}, {50, 53, 57}, {52, 56, 59}};
static const uint8_t ARP[16] = {0, 1, 2, 3, 4, 5, 6, 5, 3, 4, 2, 3, 1, 2, 0, 4};

static void synth_frame(tone_gen_t *g, float *l, float *r)
{
    const float fs = (float)g->rate;
    const uint32_t step = g->rate * 115 / 1000;      /* double croche à 130 BPM */
    uint32_t s = g->n / step, bar = s / 16;
    const uint8_t *ch = CHORDS[bar % 4];

    if (g->n == 0 || s != g->last_step) {           /* nouvelle note : fréquences */
        g->last_step = s;
        float notes[4] = {(float)ch[0] - 12, ch[0], ch[1], ch[2]};
        for (int i = 0; i < 8; i++)
            g->pad_inc[i] = mtof(notes[i / 2]) * (i & 1 ? 1.004f : 0.996f) / fs;
        uint8_t idx = ARP[s % 16];
        g->arp_inc = mtof((float)ch[idx % 3] + 12.0f * (float)(idx / 3) + 12.0f) / fs;
        g->arp_decay = expf(-1.0f / (0.12f * fs));
        if (bar >= 2)
            g->arp_env = 1.0f;
    }
    if (g->n % 64 == 0) {                            /* balayage lent du filtre de la nappe */
        g->lfo_ph += 64.0f * 0.06f / fs;
        if (g->lfo_ph >= 1.0f)
            g->lfo_ph -= 1.0f;
        float fc = 350.0f + 1500.0f * (0.5f + 0.5f * sinf(2.0f * PI * g->lfo_ph));
        g->k_pad = 2.0f * sinf(PI * fc / fs);
    }

    /* Nappe : 4 notes (fondamentale grave + accord), 2 dents de scie désaccordées chacune */
    float pl = 0, pr = 0;
    for (int i = 0; i < 8; i++) {
        float v = saw(&g->pad_ph[i], g->pad_inc[i]);
        if (i & 1)
            pr += v;
        else
            pl += v;
    }
    float fade = g->n < g->rate * 4 ? (float)g->n / (4.0f * fs) : 1.0f;
    pl = svf(&g->pad_f[0], pl, g->k_pad, 0.6f) * 0.07f * fade;
    pr = svf(&g->pad_f[1], pr, g->k_pad * 1.07f, 0.6f) * 0.07f * fade;

    /* Arpège à partir de la 3e mesure ; filtre ouvert à l'attaque de chaque note */
    float arp = 0;
    if (bar >= 2) {
        float v = saw(&g->arp_ph, g->arp_inc);
        float k = 2.0f * PI * (600.0f + 3500.0f * g->arp_env) / fs;
        arp = svf(&g->arp_f, v, k, 0.5f) * g->arp_env * 0.22f;
        g->arp_env *= g->arp_decay;
    }

    /* Écho ping-pong : 300 ms à gauche, 375 ms à droite, rebouclé en croix */
    uint32_t dl = g->rate * 300 / 1000, dr = g->rate * 375 / 1000;
    uint32_t il = (g->dpos + TONE_DELAY_MAX - dl) % TONE_DELAY_MAX;
    uint32_t ir = (g->dpos + TONE_DELAY_MAX - dr) % TONE_DELAY_MAX;
    float el = g->delay[0][il] / 32768.0f, er = g->delay[1][ir] / 32768.0f;
    float wl = arp * 0.7f + er * 0.45f, wr = el * 0.45f;
    g->delay[0][g->dpos] = (int16_t)(fmaxf(-1, fminf(1, wl)) * 32767);
    g->delay[1][g->dpos] = (int16_t)(fmaxf(-1, fminf(1, wr)) * 32767);
    g->dpos = (g->dpos + 1) % TONE_DELAY_MAX;

    *l = pl + arp * 0.8f + el * 0.5f;
    *r = pr + arp * 0.6f + er * 0.5f;
}

/* ------------------------------------------------------------------------------------------ */

void tone_init(tone_gen_t *g, uint8_t id, uint32_t rate)
{
    memset(g, 0, sizeof *g);
    g->id = id < TONE_ALL ? id : TONE_BELL;
    g->rate = rate ? rate : 48000;
    g->rnd = 12345;
    if (g->id == TONE_BELL)
        bell_init(g);
    else if (g->id == TONE_CHIME)
        chime_init(g);
    else if (g->id == TONE_SWITCH_UP || g->id == TONE_SWITCH_DOWN)
        switch_init(g);
}

void tone_render(tone_gen_t *g, int16_t *out, uint32_t frames, float gain)
{
    for (uint32_t i = 0; i < frames; i++) {
        float l = 0, r = 0;
        switch (g->id) {
        case TONE_BELL: bell_frame(g, &l, &r); break;
        case TONE_DIGITAL: digital_frame(g, &l, &r); break;
        case TONE_SYNTH: synth_frame(g, &l, &r); break;
        case TONE_CHIME: chime_frame(g, &l, &r); break;
        case TONE_SWITCH_UP:
        case TONE_SWITCH_DOWN: switch_frame(g, &l, &r); break;
        default: beep_frame(g, &l, &r); break;
        }
        g->n++;
        int32_t a = out[2 * i] + (int32_t)(l * gain * 32767.0f);
        int32_t b = out[2 * i + 1] + (int32_t)(r * gain * 32767.0f);
        out[2 * i] = (int16_t)(a > 32767 ? 32767 : a < -32768 ? -32768 : a);
        out[2 * i + 1] = (int16_t)(b > 32767 ? 32767 : b < -32768 ? -32768 : b);
    }
}
