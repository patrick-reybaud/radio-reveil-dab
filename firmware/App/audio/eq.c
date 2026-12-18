#include "eq.h"

#include <math.h>
#include <string.h>

#include "eq_presets.h"

#define STAGES 6                /* 4 du préréglage, graves, aigus */
#define BLOCK 480               /* trames traitées d'un coup (une moitié de tampon de sortie) */
#define LIMIT 32000.0f          /* plafond du limiteur, juste sous la pleine échelle */
#define RELEASE_S 0.15f         /* retour du limiteur */
#define PI 3.14159265358979323846

typedef struct {
    float b0, b1, b2, a1, a2;
} biquad_t;

typedef struct {
    biquad_t s[STAGES];
    uint8_t on;                 /* bit i : l'étage i filtre (sinon il laisse passer tel quel) */
    float release;              /* pas de retour du limiteur, par échantillon */
} coeffs_t;

/* Deux jeux : eq_set() écrit celui qui ne sert pas, puis bascule. L'interruption lit `cur` une fois
 * par bloc et ne peut pas être interrompue par eq_set(). */
static coeffs_t sets[2];
static volatile uint8_t cur;
static bool ready;

/* État, propre à l'interruption */
static float z1[STAGES], z2[STAGES];
static float lim_gain = 1.0f;
static volatile float lim_now = 1.0f;
static volatile uint32_t n_resets;
static float dry[BLOCK];

uint8_t eq_preset_count(void)
{
    return EQ_PRESET_COUNT;
}

const char *eq_preset_name(uint8_t preset)
{
    return eq_presets[preset < EQ_PRESET_COUNT ? preset : EQ_NORMAL].name;
}

const char *eq_preset_hint(uint8_t preset)
{
    return eq_presets[preset < EQ_PRESET_COUNT ? preset : EQ_NORMAL].hint;
}

/* Filtres du second ordre de R. Bristow-Johnson (Audio EQ Cookbook) ; mêmes formules dans
 * tools/egalisation.py. Calcul en double : à 88 Hz pour 48 kHz, les pôles sont à 0,01 rad de 1. */
static bool design(const eq_filter_t *f, double fs, biquad_t *out)
{
    if (f->kind == EQ_NONE || f->hz <= 0 || f->hz >= fs * 0.45 || f->q <= 0)
        return false;
    if (f->kind != EQ_HP && fabs((double)f->db) < 0.05)
        return false;           /* gain nul : rien à filtrer */
    double a = pow(10.0, (double)f->db / 40.0);
    double w0 = 2.0 * PI * (double)f->hz / fs;
    double al = sin(w0) / (2.0 * (double)f->q), c = cos(w0);
    double b0, b1, b2, a0, a1, a2;
    if (f->kind == EQ_HP) {
        b0 = (1 + c) / 2, b1 = -(1 + c), b2 = (1 + c) / 2;
        a0 = 1 + al, a1 = -2 * c, a2 = 1 - al;
    } else if (f->kind == EQ_PK) {
        b0 = 1 + al * a, b1 = -2 * c, b2 = 1 - al * a;
        a0 = 1 + al / a, a1 = -2 * c, a2 = 1 - al / a;
    } else {
        double r = 2.0 * sqrt(a) * al;
        if (f->kind == EQ_LS) {
            b0 = a * ((a + 1) - (a - 1) * c + r), b1 = 2 * a * ((a - 1) - (a + 1) * c), b2 = a * ((a + 1) - (a - 1) * c - r);
            a0 = (a + 1) + (a - 1) * c + r, a1 = -2 * ((a - 1) + (a + 1) * c), a2 = (a + 1) + (a - 1) * c - r;
        } else {
            b0 = a * ((a + 1) + (a - 1) * c + r), b1 = -2 * a * ((a - 1) + (a + 1) * c), b2 = a * ((a + 1) + (a - 1) * c - r);
            a0 = (a + 1) - (a - 1) * c + r, a1 = 2 * ((a - 1) - (a + 1) * c), a2 = (a + 1) - (a - 1) * c - r;
        }
    }
    out->b0 = (float)(b0 / a0);
    out->b1 = (float)(b1 / a0);
    out->b2 = (float)(b2 / a0);
    out->a1 = (float)(a1 / a0);
    out->a2 = (float)(a2 / a0);
    return true;
}

/* Les six filtres voulus pour ces réglages : quatre du préréglage, puis graves et aigus */
static void wanted(const eq_user_t *u, uint8_t volume, eq_filter_t f[STAGES])
{
    const eq_preset_t *p = &eq_presets[u->preset < EQ_PRESET_COUNT ? u->preset : EQ_NORMAL];
    for (int i = 0; i < 4; i++)
        f[i] = i < p->n ? p->f[i] : (eq_filter_t){EQ_NONE, 0, 0, 0};
    float bass = u->bass, treble = u->treble;
    if (bass > EQ_TONE_MAX) bass = EQ_TONE_MAX;
    if (bass < -EQ_TONE_MAX) bass = -EQ_TONE_MAX;
    if (treble > EQ_TONE_MAX) treble = EQ_TONE_MAX;
    if (treble < -EQ_TONE_MAX) treble = -EQ_TONE_MAX;
    /* Bas volume : l'oreille entend moins le grave et l'aigu. Rien à EQ_LOUD_VOLUME, le maximum
     * 40 pas plus bas (20 dB) ; rien non plus poste muet. */
    if (u->loudness && volume > 0 && volume < EQ_LOUD_VOLUME) {
        float k = (float)(EQ_LOUD_VOLUME - volume) / 40.0f;
        if (k > 1.0f)
            k = 1.0f;
        bass += k * EQ_LOUD_BASS_DB;
        treble += k * EQ_LOUD_TREBLE_DB;
    }
    f[4] = (eq_filter_t){EQ_PK, EQ_BASS_HZ, EQ_BASS_Q, bass};
    f[5] = (eq_filter_t){EQ_HS, EQ_TREBLE_HZ, EQ_TREBLE_Q, treble};
}

void eq_set(const eq_user_t *u, uint8_t volume, uint32_t fs)
{
    eq_filter_t f[STAGES];
    coeffs_t c;
    memset(&c, 0, sizeof c);
    if (fs < 8000)
        fs = 48000;
    wanted(u, volume, f);
    for (int i = 0; i < STAGES; i++)
        if (design(&f[i], (double)fs, &c.s[i]))
            c.on |= (uint8_t)(1u << i);
    c.release = 1.0f / (RELEASE_S * (float)fs);
    if (ready && !memcmp(&c, &sets[cur], sizeof c))
        return;
    uint8_t next = cur ^ 1u;
    sets[next] = c;
    cur = next;
    ready = true;
}

float eq_response_db(const eq_user_t *u, uint8_t volume, float freq)
{
    const double fs = 48000.0;
    eq_filter_t f[STAGES];
    wanted(u, volume, f);
    double w = 2.0 * PI * (double)freq / fs, c1 = cos(w), s1 = sin(w), c2 = cos(2 * w), s2 = sin(2 * w);
    double db = 0;
    for (int i = 0; i < STAGES; i++) {
        biquad_t b;
        if (!design(&f[i], fs, &b))
            continue;
        double nr = b.b0 + b.b1 * c1 + b.b2 * c2, ni = -(b.b1 * s1 + b.b2 * s2);
        double dr = 1.0 + b.a1 * c1 + b.a2 * c2, di = -(b.a1 * s1 + b.a2 * s2);
        db += 10.0 * log10((nr * nr + ni * ni) / (dr * dr + di * di));
    }
    return (float)db;
}

float eq_limiter_db(void)
{
    float g = lim_now;
    return g >= 1.0f ? 0.0f : 20.0f * log10f(g);
}

uint32_t eq_resets(void)
{
    return n_resets;
}

static inline int16_t to_s16(float v)
{
    int32_t i = (int32_t)(v >= 0 ? v + 0.5f : v - 0.5f);
    return (int16_t)(i > 32767 ? 32767 : i < -32768 ? -32768 : i);
}

void eq_process(int16_t *frames, uint32_t n)
{
    const coeffs_t *c = &sets[cur];
    while (n) {
        uint32_t m = n < BLOCK ? n : BLOCK;
        if (!ready || !c->on) {
            /* aucun filtre : la somme des deux voies, sans passer par les flottants */
            for (uint32_t i = 0; i < m; i++) {
                int16_t v = (int16_t)(((int32_t)frames[2 * i] + frames[2 * i + 1]) / 2);
                frames[2 * i] = frames[2 * i + 1] = v;
            }
            lim_gain = lim_now = 1.0f;
        } else {
            for (uint32_t i = 0; i < m; i++)
                dry[i] = ((float)frames[2 * i] + (float)frames[2 * i + 1]) * 0.5f;
            float g = lim_gain, rel = c->release, last = 0;
            float s1[STAGES], s2[STAGES];
            memcpy(s1, z1, sizeof s1);
            memcpy(s2, z2, sizeof s2);
            for (uint32_t i = 0; i < m; i++) {
                float x = dry[i];
                for (int k = 0; k < STAGES; k++) {
                    if (!(c->on & (1u << k)))
                        continue;
                    const biquad_t *b = &c->s[k];
                    float y = b->b0 * x + s1[k];
                    s1[k] = b->b1 * x - b->a1 * y + s2[k];
                    s2[k] = b->b2 * x - b->a2 * y;
                    x = y;
                }
                /* limiteur : il remonte en RELEASE_S, et s'abaisse aussitôt qu'il le faut, même au
                 * milieu de sa remontée */
                float a = x < 0 ? -x : x;
                g += rel;
                if (g > 1.0f)
                    g = 1.0f;
                if (a * g > LIMIT)
                    g = LIMIT / a;
                last = x;
                int16_t v = to_s16(x * g);
                frames[2 * i] = frames[2 * i + 1] = v;
            }
            /* Garde-fou : une valeur aberrante dans un filtre (elle ne devrait jamais y entrer) le
             * rendrait muet pour toujours. On repart de zéro et ce bloc sort sans correction : un
             * réveil doit sonner quoi qu'il arrive. */
            if (!(last == last) || last > 1e7f || last < -1e7f || !(g == g)) {
                memset(z1, 0, sizeof z1);
                memset(z2, 0, sizeof z2);
                lim_gain = lim_now = 1.0f;
                n_resets++;
                for (uint32_t i = 0; i < m; i++)
                    frames[2 * i] = frames[2 * i + 1] = to_s16(dry[i]);
            } else {
                memcpy(z1, s1, sizeof s1);
                memcpy(z2, s2, sizeof s2);
                lim_gain = lim_now = g;
            }
        }
        frames += 2 * m;
        n -= m;
    }
}
