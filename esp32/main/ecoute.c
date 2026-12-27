#include "ecoute.h"

#include <math.h>
#include <string.h>

#define N 4096u                         /* taille des transformées de Fourier */
#define M (ECOUTE_FE * 80u / 1000u)     /* un balayage : 80 ms (BIPS_SWEEP à 48 kHz) */
#define PAS (N - M)                     /* corrélations justes par transformée */
#define F_BAS 1000.0f                   /* BIPS_SWEEP_LOW, BIPS_SWEEP_HIGH */
#define F_HAUT 5000.0f
#define PI 3.14159265358979f
/* Ressemblance en dessous de laquelle ce n'est pas un bip. Sur 300 écoutes sans enceinte, le bruit et le
 * programme n'ont jamais dépassé 0,19 (tests/micro) ; un bip dix fois moins fort que le bruit reçu avec lui
 * donne encore 0,3. */
#define SEUIL 0.30f
#define RECUL (ECOUTE_FE * 8u / 1000u)  /* le son direct peut précéder de 8 ms un écho plus fort */
#define RECUL_PART 0.6f
#define TRANCHE (ECOUTE_FE * 20u / 1000u)   /* le bruit de fond se lit par tranches de 20 ms */
#define PLEIN 32000                     /* à partir de là, le micro sature */
#define SATURES 8

_Static_assert((N & (N - 1u)) == 0 && M < N / 2u, "transformée : puissance de 2, plus de deux balayages");

/* Transformée de Fourier sur place : N nombres complexes, partie réelle puis imaginaire. `tw` : cosinus
 * puis sinus de 2πk/N, pour k de 0 à N/2. */
static void fourier(float *z, const float *tw)
{
    for (uint32_t i = 1, j = 0; i < N; i++) {
        uint32_t bit = N >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j) {
            float a = z[2 * i], b = z[2 * i + 1];
            z[2 * i] = z[2 * j];
            z[2 * i + 1] = z[2 * j + 1];
            z[2 * j] = a;
            z[2 * j + 1] = b;
        }
    }
    for (uint32_t len = 2; len <= N; len <<= 1) {
        uint32_t half = len >> 1, step = N / len;
        for (uint32_t i = 0; i < N; i += len) {
            for (uint32_t k = 0; k < half; k++) {
                float c = tw[k * step], s = -tw[N / 2 + k * step];
                float *u = &z[2 * (i + k)], *v = &z[2 * (i + k + half)];
                float re = v[0] * c - v[1] * s, im = v[0] * s + v[1] * c;
                v[0] = u[0] - re;
                v[1] = u[1] - im;
                u[0] += re;
                u[1] += im;
            }
        }
    }
}

/* Modèle d'un balayage, tel que la radio le joue (bips.c, make_sweep) : fréquence qui va de `fa` à `fb`
 * sous une fenêtre de Hann. Complexe : la corrélation donne alors sa force quelle que soit la phase du son
 * reçu. Rendu transformé, prêt à multiplier ; retourne la somme des carrés de la fenêtre. */
static float modele(float *h, const float *tw, float fa, float fb)
{
    const float T = (float)M / ECOUTE_FE;
    float w2 = 0;
    memset(h, 0, 2u * N * sizeof h[0]);
    for (uint32_t j = 0; j < M; j++) {
        float t = (float)j / ECOUTE_FE;
        float ph = 2.0f * PI * (fa * t + (fb - fa) * t * t / (2.0f * T));
        float w = 0.5f - 0.5f * cosf(2.0f * PI * (float)j / (float)(M - 1u));
        h[2 * j] = w * cosf(ph);
        h[2 * j + 1] = w * sinf(ph);
        w2 += w * w;
    }
    fourier(h, tw);
    return w2;
}

/* Force de la corrélation du son `f` avec le modèle `h`, pour chaque position de `de` à `a` (exclu), dans
 * `env`. Par blocs : une transformée du son, le produit avec le modèle, une transformée de retour. */
static void correle(float *env, const float *f, size_t n, const float *h, float *z, const float *tw, size_t de, size_t a)
{
    for (size_t s = de; s < a; s += PAS) {
        size_t got = n - s < N ? n - s : N;
        for (size_t i = 0; i < got; i++) {
            z[2 * i] = f[s + i];
            z[2 * i + 1] = 0;
        }
        memset(&z[2 * got], 0, 2u * (N - got) * sizeof z[0]);
        fourier(z, tw);
        /* conj(X)·H : sa transformée est la conjuguée de la corrélation, dont seule la force compte */
        for (uint32_t k = 0; k < N; k++) {
            float xr = z[2 * k], xi = -z[2 * k + 1], hr = h[2 * k], hi = h[2 * k + 1];
            z[2 * k] = xr * hr - xi * hi;
            z[2 * k + 1] = xr * hi + xi * hr;
        }
        fourier(z, tw);
        size_t out = a - s < PAS ? a - s : PAS;
        for (size_t i = 0; i < out; i++)
            env[s + i] = sqrtf(z[2 * i] * z[2 * i] + z[2 * i + 1] * z[2 * i + 1]) / (float)N;
    }
}

/* Cellule du second ordre de Butterworth, passe-haut ou passe-bas, appliquée sur place */
static void cellule(float *x, size_t n, float hz, bool haut)
{
    const float w = 2.0f * PI * hz / ECOUTE_FE, c = cosf(w), alpha = sinf(w) / (2.0f * 0.70710678f), a0 = 1.0f + alpha;
    const float b0 = (haut ? (1.0f + c) / 2.0f : (1.0f - c) / 2.0f) / a0, b1 = (haut ? -(1.0f + c) : (1.0f - c)) / a0;
    const float a1 = -2.0f * c / a0, a2 = (1.0f - alpha) / a0;
    float z1 = 0, z2 = 0;
    for (size_t i = 0; i < n; i++) {
        float y = b0 * x[i] + z1;
        z1 = b1 * x[i] - a1 * y + z2;
        z2 = b0 * x[i] - a2 * y;
        x[i] = y;
    }
}

static int64_t carre(float v)
{
    int32_t q = (int32_t)lrintf(v);
    return (int64_t)q * q;
}

/* Position de `de` à `a` (exclu) où le son ressemble le plus au modèle, et cette ressemblance : la force
 * de la corrélation rapportée à tout ce que le micro a reçu pendant le balayage. Somme glissante en
 * entiers : exacte, même quand un son très fort en précède un très faible. */
static float cherche(const float *env, const float *f, size_t de, size_t a, float w2, size_t *ou)
{
    int64_t e = 0;
    float best = 0;
    *ou = de;
    for (size_t i = de; i < de + M; i++)
        e += carre(f[i]);
    for (size_t i = de; i < a; i++) {
        /* moins de deux pas de quantification en moyenne : rien que le souffle du convertisseur */
        if (e > (int64_t)M * 4) {
            float rho = env[i] / sqrtf((float)e * w2 / 2.0f);
            if (rho > best) {
                best = rho;
                *ou = i;
            }
        }
        e += carre(f[i + M]) - carre(f[i]);     /* (l'appelant garde M échantillons après `a`) */
    }
    return best;
}

/* Le son direct, s'il précède de peu un écho plus fort que lui */
static size_t direct(const float *env, size_t de, size_t pic)
{
    size_t a = pic > de + RECUL ? pic - RECUL : de;
    for (size_t i = a + 1; i < pic; i++)
        if (env[i] >= RECUL_PART * env[pic] && env[i] >= env[i - 1] && env[i] >= env[i + 1])
            return i;
    return pic;
}

static int16_t dixiemes(float amplitude)
{
    float db = amplitude > 0.03f ? 200.0f * log10f(amplitude / 32768.0f) : -1200.0f;
    return (int16_t)lrintf(db < -1200.0f ? -1200.0f : db > 0 ? 0 : db);
}

static int satures(const int16_t *son, size_t de)
{
    int k = 0;
    for (size_t i = de; i < de + M; i++)
        k += son[i] >= PLEIN || son[i] <= -PLEIN;
    return k;
}

const char *ecoute_mot(ecoute_raison_t raison)
{
    static const char *const mots[] = {"OK", "MUET", "POSTE", "ENCEINTE", "MEMOIRE"};
    return (unsigned)raison < sizeof mots / sizeof mots[0] ? mots[raison] : "?";
}

void ecoute_analyse(const int16_t *son, size_t n, unsigned min_ms, unsigned max_ms, const ecoute_mem_t *mem, ecoute_t *r)
{
    memset(r, 0, sizeof *r);
    r->niv_poste = r->niv_enceinte = r->fond = -1200;
    int crete = 0;
    for (size_t i = 0; i < n; i++) {
        int v = son[i] < 0 ? -son[i] : son[i];
        if (v > crete)
            crete = v;
    }
    r->crete = dixiemes((float)crete);
    if (min_ms < ECOUTE_ECART_MIN_MS)
        min_ms = ECOUTE_ECART_MIN_MS;
    const size_t ecart_min = (size_t)min_ms * ECOUTE_FE / 1000u;
    if (crete < 8) {
        r->raison = ECOUTE_MUET;
        return;
    }
    /* trop courte pour tenir un bip, l'écart le plus court et l'autre bip */
    if (n > ECOUTE_MAX_MS * ECOUTE_FE / 1000u || n < 2u * M + ecart_min + 1u) {
        r->raison = ECOUTE_POSTE;
        return;
    }
    float *bloc = mem->prendre((2u * n + 5u * N) * sizeof(float));
    if (!bloc) {
        r->raison = ECOUTE_MEMOIRE;
        return;
    }
    float *f = bloc, *env = f + n, *z = env + n, *h = z + 2u * N, *tw = h + 2u * N;
    for (uint32_t k = 0; k < N / 2u; k++) {
        tw[k] = cosf(2.0f * PI * (float)k / (float)N);
        tw[N / 2u + k] = sinf(2.0f * PI * (float)k / (float)N);
    }
    /* Le son, sans ce qui est hors de la bande des balayages : ronflements, souffle aigu, tension continue
     * du micro. Ils ne gênent pas la corrélation, mais comptent dans « tout ce que le micro a reçu ». */
    for (size_t i = 0; i < n; i++)
        f[i] = son[i];
    cellule(f, n, 700.0f, true);
    cellule(f, n, 6000.0f, false);

    /* 1. Le bip du poste : assez tôt pour que celui de l'enceinte tienne encore dans l'écoute */
    size_t fin_p = n - 2u * M - ecart_min + 1u, np, ne = 0;
    float w2 = modele(h, tw, F_BAS, F_HAUT);
    correle(env, f, n, h, z, tw, 0, fin_p);
    float net_p = cherche(env, f, 0, fin_p, w2, &np);
    np = direct(env, 0, np);
    r->net_poste = (int16_t)lrintf(net_p * 1000.0f);
    r->niv_poste = dixiemes(2.0f * env[np] / w2);
    r->ms_poste = (uint16_t)(np * 1000u / ECOUTE_FE);
    if (net_p < SEUIL) {
        r->raison = ECOUTE_POSTE;
        goto fin;
    }

    /* 2. Celui de l'enceinte, là où il est attendu après lui */
    size_t de = np + ecart_min, a = np + (size_t)max_ms * ECOUTE_FE / 1000u + 1u;
    if (a > n - M)
        a = n - M;              /* cherche() lit un balayage entier, et un échantillon de plus, après chaque position */
    if (a < de + 1u || max_ms < min_ms) {
        r->raison = ECOUTE_ENCEINTE;
        goto fin;
    }
    /* bruit de fond : la tranche la plus calme de ce qui suit le bip du poste */
    float calme = -1.0f;
    for (size_t s = np + M; s + TRANCHE <= a + M - 1u; s += TRANCHE) {
        float e = 0;
        for (size_t i = s; i < s + TRANCHE; i++)
            e += f[i] * f[i];
        if (calme < 0 || e < calme)
            calme = e;
    }
    if (calme >= 0)
        r->fond = dixiemes(sqrtf(calme / (float)TRANCHE));
    modele(h, tw, F_HAUT, F_BAS);
    correle(env, f, n, h, z, tw, de, a);
    float net_e = cherche(env, f, de, a, w2, &ne);
    ne = direct(env, de, ne);
    r->net_enceinte = (int16_t)lrintf(net_e * 1000.0f);
    r->niv_enceinte = dixiemes(2.0f * env[ne] / w2);
    if (net_e < SEUIL) {
        r->raison = ECOUTE_ENCEINTE;
        goto fin;
    }
    r->retard = (int32_t)((ne - np) * 10000u / ECOUTE_FE);
fin:
    /* (même quand un bip manque : saturé, c'est peut-être pour cela qu'il n'a pas été reconnu) */
    if (r->net_poste && satures(son, np) > SATURES)
        r->sature |= 1u;
    if (r->net_enceinte && satures(son, ne) > SATURES)
        r->sature |= 2u;
    mem->rendre(bloc);
}
