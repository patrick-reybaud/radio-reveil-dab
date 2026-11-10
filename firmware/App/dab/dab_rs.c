/* Reed-Solomon RS(120,110) : syndromes, Berlekamp-Massey, recherche de Chien, Forney. */
#include <string.h>

#include "dab_rs.h"

#define NSYM DAB_RS_NSYM
#define MAX_ERR (NSYM / 2)

static uint8_t gf_exp[512];
static uint8_t gf_log[256];
static uint8_t generator[NSYM + 1];     /* g(x), coefficient de plus haut degré en premier */
static int ready;

static void init(void)
{
    int x = 1;
    for (int i = 0; i < 255; i++) {
        gf_exp[i] = (uint8_t)x;
        gf_log[x] = (uint8_t)i;
        x <<= 1;
        if (x & 0x100)
            x ^= 0x11D;
    }
    for (int i = 255; i < 512; i++)
        gf_exp[i] = gf_exp[i - 255];

    /* g(x) = (x - a^0)(x - a^1)...(x - a^9) */
    uint8_t g[NSYM + 1] = {1};
    int len = 1;
    for (int j = 0; j < NSYM; j++) {
        uint8_t next[NSYM + 1] = {0};
        for (int i = 0; i < len; i++) {
            next[i] ^= g[i];
            if (g[i])
                next[i + 1] ^= gf_exp[gf_log[g[i]] + j];
        }
        len++;
        memcpy(g, next, sizeof(g));
    }
    memcpy(generator, g, sizeof(g));
    ready = 1;
}

static inline uint8_t gf_mul(uint8_t a, uint8_t b)
{
    return (a && b) ? gf_exp[gf_log[a] + gf_log[b]] : 0;
}

static inline uint8_t gf_div(uint8_t a, uint8_t b)
{
    return a ? gf_exp[gf_log[a] + 255 - gf_log[b]] : 0;
}

/* S_j = c(alpha^j), j = 0..NSYM-1. Retourne 1 si tous les syndromes sont nuls. */
static int syndromes(const uint8_t *cw, int n, uint8_t *s)
{
    int zero = 1;
    for (int j = 0; j < NSYM; j++) {
        uint8_t v = 0;
        for (int i = 0; i < n; i++)
            v = (uint8_t)((v ? gf_exp[gf_log[v] + j] : 0) ^ cw[i]);
        s[j] = v;
        zero &= v == 0;
    }
    return zero;
}

void dab_rs_encode(const uint8_t *msg, int k, uint8_t *parity)
{
    if (!ready)
        init();
    uint8_t rem[NSYM] = {0};
    for (int i = 0; i < k; i++) {
        uint8_t f = msg[i] ^ rem[0];
        memmove(rem, rem + 1, NSYM - 1);
        rem[NSYM - 1] = 0;
        if (f)
            for (int j = 0; j < NSYM; j++)
                rem[j] ^= gf_mul(generator[j + 1], f);
    }
    memcpy(parity, rem, NSYM);
}

int dab_rs_decode(uint8_t *cw, int n)
{
    if (!ready)
        init();
    if (n <= NSYM || n > 255)
        return -1;

    uint8_t s[NSYM];
    if (syndromes(cw, n, s))
        return 0;

    /* Berlekamp-Massey : polynôme localisateur lambda (coefficients par degré croissant) */
    uint8_t lambda[NSYM + 1] = {1}, prev[NSYM + 1] = {1}, tmp[NSYM + 1];
    int L = 0, m = 1;
    uint8_t b = 1;
    for (int r = 0; r < NSYM; r++) {
        uint8_t d = s[r];
        for (int i = 1; i <= L; i++)
            d ^= gf_mul(lambda[i], s[r - i]);
        if (d == 0) {
            m++;
            continue;
        }
        uint8_t coef = gf_div(d, b);
        memcpy(tmp, lambda, sizeof(tmp));
        for (int i = 0; i + m <= NSYM; i++)
            lambda[i + m] ^= gf_mul(coef, prev[i]);
        if (2 * L <= r) {
            L = r + 1 - L;
            memcpy(prev, tmp, sizeof(prev));
            b = d;
            m = 1;
        } else {
            m++;
        }
    }
    if (L > MAX_ERR)
        return -1;

    /* Omega(x) = S(x) lambda(x) mod x^NSYM */
    uint8_t omega[NSYM] = {0};
    for (int i = 0; i < NSYM; i++)
        for (int k = 0; k <= L && k <= i; k++)
            omega[i] ^= gf_mul(lambda[k], s[i - k]);

    /* Chien : l'octet i correspond à la puissance p = n-1-i, X = alpha^p,
     * erreur si lambda(X^-1) = 0 ; Forney (fcr = 0) : e = X omega(X^-1) / lambda'(X^-1) */
    int pos[MAX_ERR];
    uint8_t mag[MAX_ERR];
    int found = 0;
    for (int i = 0; i < n; i++) {
        int p = n - 1 - i;
        int inv = (255 - p) % 255;          /* log de X^-1 */
        uint8_t v = 0;
        for (int k = 0; k <= L; k++)
            if (lambda[k])
                v ^= gf_exp[(gf_log[lambda[k]] + inv * k) % 255];
        if (v)
            continue;
        if (found == L)
            return -1;
        uint8_t num = 0, den = 0;
        for (int k = 0; k < NSYM; k++)
            if (omega[k])
                num ^= gf_exp[(gf_log[omega[k]] + inv * k) % 255];
        for (int k = 1; k <= L; k += 2)
            if (lambda[k])
                den ^= gf_exp[(gf_log[lambda[k]] + inv * (k - 1)) % 255];
        if (den == 0)
            return -1;
        pos[found] = i;
        mag[found] = gf_mul(gf_exp[p], gf_div(num, den));
        found++;
    }
    if (found != L)
        return -1;

    for (int k = 0; k < found; k++)
        cw[pos[k]] ^= mag[k];
    if (!syndromes(cw, n, s)) {
        for (int k = 0; k < found; k++)
            cw[pos[k]] ^= mag[k];
        return -1;
    }
    return found;
}
