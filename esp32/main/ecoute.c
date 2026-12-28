#include "ecoute.h"

#include <math.h>
#include <stdbool.h>
#include <string.h>

/* Le calcul se fait sur une version réduite du son : la bande des balayages (1000 à 5000 Hz) ramenée autour
 * de zéro, en nombres complexes, à 4000 échantillons par seconde au lieu de 16000. Elle garde tout ce qu'il
 * faut pour reconnaître un balayage et le situer, et le calcul y est cent fois plus court qu'avec les
 * transformées de Fourier de la version 0.18.0 du module : celles-ci prenaient deux secondes par micro, en
 * mémoire externe, et privaient pendant ce temps le Bluetooth de l'accès à cette mémoire (son de l'enceinte
 * haché, retard qui bouge sous la mesure : journal du poste du 27/12/2026). Ici, chaque étape lit le son dans
 * l'ordre, ce que le cache de la mémoire externe sert sans peine. */
#define D 4u                            /* un échantillon réduit pour quatre */
#define FB (ECOUTE_FE / D)              /* 4000 par seconde */
#define NT 63u                          /* filtre passe-bas avant réduction */
#define PRE ((NT - 1u) / 2u / D)        /* le filtre fait commencer le modèle un peu avant le balayage */
/* Durée du balayage, donnée par la radio avec chaque écoute : 20 ms depuis sa version 0.20.0 (BIPS_FLASH à
 * 48 kHz), 80 ms avant. Une analyse à la fois (la tâche de l'écoute) : ces deux longueurs valent pour elle. */
static uint32_t M16;                    /* un balayage à 16 kHz */
static uint32_t MT;                     /* longueur du modèle réduit, avec ce qui déborde du filtre */
#define F_BAS 1000.0f                   /* BIPS_SWEEP_LOW, BIPS_SWEEP_HIGH */
#define F_HAUT 5000.0f
#define F_MIL 3000.0f                   /* milieu de la bande, ramené à zéro ; 3000 / 16000 = 3 / 16 */
#define FC 2000.0f                      /* demi-largeur de la bande gardée */
#define PI 3.14159265358979f
/* Ressemblance en dessous de laquelle ce n'est pas un bip (réglée sur tests/micro : le bruit et le programme
 * seuls restent en dessous ; un bip plus faible que le bruit reçu avec lui la dépasse encore) */
#define SEUIL 0.30f
/* Un balayage court ressemble plus facilement à du bruit : sur une écoute de bruit seul, la ressemblance la
 * plus haute atteint 0,36 avec 20 ms, 0,20 avec 80 ms (tests/micro, 300 écoutes). Un bip court doit donc aussi
 * sortir du lot : sa corrélation, au moins tant de fois la corrélation médiane de tout ce qui a été fouillé.
 * Du bruit seul n'y arrive pas une fois sur cent mille ; un bip joué dans le silence la dépasse de loin.
 * La médiane, et non la moyenne : le bip de l'enceinte, à fond, tombe dans la zone où l'on cherche celui du
 * poste, trente décibels plus fort que lui, et relevait la moyenne au point de le faire rejeter (relecture
 * du 28/12/2026). Il n'occupe qu'un dixième de cette zone : la médiane ne le voit pas. */
#define SORT_DU_LOT 5.5f
#define POSTE_MAX_MS 600u               /* le bip du poste arrive dans les premières centaines de ms de l'écoute */
#define RECUL (FB * 8u / 1000u)         /* le son direct peut précéder de 8 ms un écho plus fort */
#define RECUL_PART 0.6f
#define TRANCHE (FB * 20u / 1000u)      /* le bruit de fond se lit par tranches de 20 ms */
#define PLEIN 32000                     /* à partir de là, le micro sature */
#define SATURES 8

typedef struct {
    float re, im;
} cplx;

/* Filtre passe-bas de demi-largeur FC à 16 kHz (sinus cardinal sous fenêtre de Hann), gain 1 en continu */
static void filtre(float *fir)
{
    float s = 0;
    for (uint32_t t = 0; t < NT; t++) {
        float m = (float)t - (float)(NT - 1u) / 2.0f, x = 2.0f * PI * FC * m / ECOUTE_FE;
        float sinc = m == 0 ? 1.0f : sinf(x) / x;
        fir[t] = sinc * (0.5f - 0.5f * cosf(2.0f * PI * (float)t / (float)(NT - 1u)));
        s += fir[t];
    }
    for (uint32_t t = 0; t < NT; t++)
        fir[t] /= s;
}

/* Son réduit : y[m] = somme sur t de fir[t] · x[4m + t] · e^(−2πi·3000·(4m + t)/16000). `x(i)` lit l'échantillon i
 * (0 au-delà de `n`), `n_out` sorties à partir de m = `m0` (négatif : le filtre déborde avant le début). */
typedef float (*lecture_t)(const void *src, int32_t i, size_t n);

static float lit_son(const void *src, int32_t i, size_t n)
{
    return i >= 0 && (size_t)i < n ? (float)((const int16_t *)src)[i] : 0.0f;
}

static float lit_bip(const void *src, int32_t i, size_t n)
{
    return i >= 0 && (size_t)i < n ? ((const float *)src)[i] : 0.0f;
}

static void reduit(cplx *y, int32_t m0, size_t n_out, const void *src, size_t n, lecture_t lit, const float *fir, const cplx *rot)
{
    for (size_t k = 0; k < n_out; k++) {
        int32_t base = 4 * (m0 + (int32_t)k);
        float re = 0, im = 0;
        for (uint32_t t = 0; t < NT; t++) {
            int32_t i = base + (int32_t)t;
            float v = lit(src, i, n) * fir[t];
            const cplx *r = &rot[(uint32_t)i & 15u];
            re += v * r->re;
            im += v * r->im;
        }
        y[k].re = re;
        y[k].im = im;
    }
}

/* Modèle d'un balayage, tel que la radio le joue (bips.c, make_sweep) : fréquence qui va de `fa` à `fb` sous
 * une fenêtre de Hann, réduit comme le son. `tmp` : M16 nombres. Rend la somme des carrés du modèle. */
static float modele(cplx *h, float *tmp, float fa, float fb, const float *fir, const cplx *rot)
{
    const float T = (float)M16 / ECOUTE_FE;
    for (uint32_t j = 0; j < M16; j++) {
        float t = (float)j / ECOUTE_FE;
        float ph = 2.0f * PI * (fa * t + (fb - fa) * t * t / (2.0f * T));
        tmp[j] = (0.5f - 0.5f * cosf(2.0f * PI * (float)j / (float)(M16 - 1u))) * cosf(ph);
    }
    reduit(h, -(int32_t)PRE, MT, tmp, M16, lit_bip, fir, rot);
    float e = 0;
    for (uint32_t j = 0; j < MT; j++)
        e += h[j].re * h[j].re + h[j].im * h[j].im;
    return e;
}

/* Force de la corrélation du son réduit avec le modèle, à la position k */
static float force(const cplx *y, const cplx *h, size_t k)
{
    float re = 0, im = 0;
    for (uint32_t j = 0; j < MT; j++) {
        const cplx *a = &y[k + j], *b = &h[j];
        re += a->re * b->re + a->im * b->im;    /* a · conj(b) */
        im += a->im * b->re - a->re * b->im;
    }
    return sqrtf(re * re + im * im);
}

/* Position de `de` à `a` (exclu) où le son ressemble le plus au modèle, et cette ressemblance : la force de la
 * corrélation rapportée à tout ce que le micro a reçu pendant le balayage (1 : le balayage seul). L'énergie
 * glisse en double précision : exacte même quand un son très fort en précède un très faible. */
static float cherche(const cplx *y, const cplx *h, float eh, size_t de, size_t a, size_t *ou, float *crete, float *forces)
{
    double e = 0;
    float best = 0;
    *ou = de;
    *crete = 0;
    for (size_t j = de; j < de + MT; j++)
        e += (double)y[j].re * y[j].re + (double)y[j].im * y[j].im;
    for (size_t k = de; k < a; k++) {
        /* moins d'un pas de quantification en moyenne : rien que le souffle du convertisseur */
        forces[k - de] = 0;     /* (le silence compte pour zéro) */
        if (e > (double)MT * 0.25) {
            float c = force(y, h, k), rho = c / sqrtf((float)e * eh);
            forces[k - de] = c;
            if (rho > best) {
                best = rho;
                *ou = k;
                *crete = c;
            }
        }
        const cplx *in = &y[k + MT], *out = &y[k];      /* (l'appelant garde MT positions après `a`) */
        e += (double)in->re * in->re + (double)in->im * in->im - (double)out->re * out->re - (double)out->im * out->im;
        if (e < 0)
            e = 0;
    }
    return best;
}

/* Est-ce un bip ? Assez ressemblant, et, pour un bip court, bien au-dessus du reste de ce qui a été fouillé :
 * plus de la moitié des `n` positions fouillées restent sous sa corrélation divisée par SORT_DU_LOT */
static bool trouve(float net, float crete, const float *forces, size_t n)
{
    if (net < SEUIL)
        return false;
    if (M16 >= ECOUTE_FE * ECOUTE_BIP_AVANT_MS / 1000u)
        return true;
    float bar = crete / SORT_DU_LOT;
    size_t dessus = 0;
    for (size_t i = 0; i < n; i++)
        dessus += forces[i] > bar;
    return 2u * dessus <= n;
}

/* Le son direct, s'il précède de peu un écho plus fort que lui */
static size_t direct(const cplx *y, const cplx *h, size_t de, size_t pic, float fpic)
{
    size_t a = pic > de + RECUL ? pic - RECUL : de;
    float prev = a > de ? force(y, h, a - 1) : 0, cur = force(y, h, a);
    for (size_t i = a; i < pic; i++) {
        float next = force(y, h, i + 1);
        if (cur >= RECUL_PART * fpic && cur >= prev && cur >= next)
            return i;
        prev = cur;
        cur = next;
    }
    return pic;
}

/* Position fine du maximum, entre deux échantillons réduits : parabole sur les trois forces autour */
static float affine(const cplx *y, const cplx *h, size_t k, size_t lo, size_t hi)
{
    if (k <= lo || k + 1 >= hi)
        return (float)k;
    float a = force(y, h, k - 1), b = force(y, h, k), c = force(y, h, k + 1), den = a - 2.0f * b + c;
    float d = den < 0 ? 0.5f * (a - c) / den : 0;
    return (float)k + (d > 0.5f ? 0.5f : d < -0.5f ? -0.5f : d);
}

static int16_t dixiemes(float amplitude)
{
    float db = amplitude > 0.03f ? 200.0f * log10f(amplitude / 32768.0f) : -1200.0f;
    return (int16_t)lrintf(db < -1200.0f ? -1200.0f : db > 0 ? 0 : db);
}

/* Échantillons au bord de la saturation pendant un balayage qui commence à `k` (position réduite) */
static int satures(const int16_t *son, size_t n, size_t k)
{
    size_t de = D * (k + PRE), a = de + M16 < n ? de + M16 : n;
    int c = 0;
    for (size_t i = de; i < a; i++)
        c += son[i] >= PLEIN || son[i] <= -PLEIN;
    return c;
}

const char *ecoute_mot(ecoute_raison_t raison)
{
    static const char *const mots[] = {"OK", "MUET", "POSTE", "ENCEINTE", "MEMOIRE"};
    return (unsigned)raison < sizeof mots / sizeof mots[0] ? mots[raison] : "?";
}

void ecoute_analyse(const int16_t *son, size_t n, unsigned min_ms, unsigned max_ms, unsigned bip_ms, const ecoute_mem_t *mem, ecoute_t *r)
{
    memset(r, 0, sizeof *r);
    r->niv_poste = r->niv_enceinte = r->fond = -1200;
    if (bip_ms < ECOUTE_BIP_MIN_MS)
        bip_ms = ECOUTE_BIP_MIN_MS;
    if (bip_ms > ECOUTE_BIP_MAX_MS)
        bip_ms = ECOUTE_BIP_MAX_MS;
    M16 = ECOUTE_FE * bip_ms / 1000u;
    MT = (M16 + NT - 1u) / D + 1u;
    int crete = 0;
    for (size_t i = 0; i < n; i++) {
        int v = son[i] < 0 ? -son[i] : son[i];
        if (v > crete)
            crete = v;
    }
    r->crete = dixiemes((float)crete);
    if (crete < 8) {
        r->raison = ECOUTE_MUET;
        return;
    }
    if (min_ms < ECOUTE_ECART_MIN_MS)
        min_ms = ECOUTE_ECART_MIN_MS;
    const size_t ecart = (size_t)min_ms * FB / 1000u, nb = n >= NT ? (n - NT) / D + 1u : 0;
    /* trop courte pour tenir un bip, l'écart le plus court et l'autre bip, avec la marge des recherches */
    if (n > ECOUTE_MAX_MS * ECOUTE_FE / 1000u || nb < 2u * MT + ecart + 4u) {
        r->raison = ECOUTE_POSTE;
        return;
    }
    cplx *y = mem->prendre(nb * sizeof(cplx) + MT * sizeof(cplx) + M16 * sizeof(float) + NT * sizeof(float) + nb * sizeof(float));
    if (!y) {
        r->raison = ECOUTE_MEMOIRE;
        return;
    }
    cplx *h = y + nb, rot[16];
    float *tmp = (float *)(h + MT), *fir = tmp + M16, *forces = fir + NT;   /* (une force par position fouillée) */
    for (uint32_t i = 0; i < 16; i++) {
        rot[i].re = cosf(2.0f * PI * F_MIL * (float)i / ECOUTE_FE);
        rot[i].im = -sinf(2.0f * PI * F_MIL * (float)i / ECOUTE_FE);
    }
    filtre(fir);
    reduit(y, 0, nb, son, n, lit_son, fir, rot);
    const size_t fin = nb - MT - 2u;    /* dernière position qui laisse un balayage entier, et l'affinage */

    /* 1. Le bip du poste : assez tôt pour que celui de l'enceinte tienne encore dans l'écoute */
    size_t fin_p = fin - ecart, np, ne = 0;
    if (fin_p > POSTE_MAX_MS * FB / 1000u)
        fin_p = POSTE_MAX_MS * FB / 1000u;
    float eh = modele(h, tmp, F_BAS, F_HAUT, fir, rot), cp, ce;
    float net_p = cherche(y, h, eh, 0, fin_p, &np, &cp, forces);
    bool bip_p = trouve(net_p, cp, forces, fin_p);
    np = direct(y, h, 0, np, cp);
    float fp = affine(y, h, np, 0, fin);
    r->net_poste = (int16_t)lrintf(net_p * 1000.0f);
    r->niv_poste = dixiemes(force(y, h, np) / eh);
    r->ms_poste = (uint16_t)(np * 1000u / FB);
    if (!bip_p) {
        r->raison = ECOUTE_POSTE;
        goto fin;
    }

    /* 2. Celui de l'enceinte, là où il est attendu après lui */
    size_t de = np + ecart, a = np + (size_t)max_ms * FB / 1000u + 1u;
    if (a > fin)
        a = fin;
    if (a < de + 1u || max_ms < min_ms) {
        r->raison = ECOUTE_ENCEINTE;
        goto fin;
    }
    /* bruit de fond : la tranche la plus calme de ce qui suit le bip du poste ; le son réduit garde la moitié
     * de la puissance de la bande, d'où le facteur 2 pour revenir à la valeur efficace du micro */
    float calme = -1.0f;
    for (size_t s = np + MT; s + TRANCHE <= a + MT; s += TRANCHE) {
        float e = 0;
        for (size_t i = s; i < s + TRANCHE; i++)
            e += y[i].re * y[i].re + y[i].im * y[i].im;
        if (calme < 0 || e < calme)
            calme = e;
    }
    if (calme >= 0)
        r->fond = dixiemes(sqrtf(2.0f * calme / (float)TRANCHE));
    eh = modele(h, tmp, F_HAUT, F_BAS, fir, rot);
    float net_e = cherche(y, h, eh, de, a, &ne, &ce, forces);
    bool bip_e = trouve(net_e, ce, forces, a - de);
    ne = direct(y, h, de, ne, ce);
    float fe = affine(y, h, ne, de, fin);
    r->net_enceinte = (int16_t)lrintf(net_e * 1000.0f);
    r->niv_enceinte = dixiemes(force(y, h, ne) / eh);
    if (!bip_e) {
        r->raison = ECOUTE_ENCEINTE;
        goto fin;
    }
    /* (même modèle à la fréquence près, même filtre : ce qui décale l'un décale l'autre, l'écart reste juste) */
    r->retard = (int32_t)lrintf((fe - fp) * 10000.0f / (float)FB);
fin:
    /* (même quand un bip manque : saturé, c'est peut-être pour cela qu'il n'a pas été reconnu) */
    if (r->net_poste && satures(son, n, np) > SATURES)
        r->sature |= 1u;
    if (r->net_enceinte && satures(son, n, ne) > SATURES)
        r->sature |= 2u;
    mem->rendre(y);
}
