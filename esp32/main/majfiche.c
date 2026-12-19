#include "majfiche.h"

#include <string.h>

#include "mbedtls/pk.h"
#include "mbedtls/sha256.h"

static int hex_digit(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* Lit exactement `n` chiffres hexadécimaux (n pair) */
static bool hex(uint8_t *dst, const char *s, size_t n)
{
    for (size_t i = 0; i < n; i += 2) {
        int h = hex_digit(s[i]), l = hex_digit(s[i + 1]);
        if (h < 0 || l < 0)
            return false;
        dst[i / 2] = (uint8_t)(h << 4 | l);
    }
    return true;
}

/* Copie le mot qui commence en *p (au plus `size` - 1 caractères) et avance après l'espace */
static bool word(const char **p, const char *end, char *dst, size_t size)
{
    size_t n = 0;
    while (*p < end && **p != ' ') {
        if (n + 1 >= size)
            return false;
        dst[n++] = *(*p)++;
    }
    dst[n] = 0;
    if (*p < end)
        (*p)++;
    return n > 0;
}

/* « <version> <taille> <empreinte> » */
static bool file_line(const char *p, const char *end, maj_file_t *f)
{
    char size[12];
    if (f->size || !word(&p, end, f->version, sizeof f->version) || !maj_version(f->version) ||
        !word(&p, end, size, sizeof size) || end - p != 64 || !hex(f->sha256, p, 64))
        return false;
    uint32_t n = 0;
    for (const char *s = size; *s; s++) {
        if (*s < '0' || *s > '9' || n > 100000000u)
            return false;
        n = n * 10u + (uint32_t)(*s - '0');
    }
    f->size = n;
    return n > 0;
}

/* L'étiquette entre dans une adresse : rien qui puisse y désigner autre chose */
static bool tag_ok(const char *s)
{
    for (; *s; s++)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '.' ||
              *s == '-' || *s == '_'))
            return false;
    return true;
}

bool maj_fiche_read(const char *text, size_t len, maj_fiche_t *f)
{
    static const char magic[] = "RRMAJ1\n";
    memset(f, 0, sizeof *f);
    if (len > MAJ_FICHE_MAX || len < sizeof magic - 1 || memcmp(text, magic, sizeof magic - 1) || memchr(text, 0, len))
        return false;
    const char *end = text + len, *p = text + sizeof magic - 1;
    while (p < end) {
        const char *eol = memchr(p, '\n', (size_t)(end - p));
        size_t n;
        if (!eol)
            return false;                /* fiche coupée */
        n = (size_t)(eol - p);
        if (n > 4 && !memcmp(p, "tag ", 4)) {
            const char *q = p + 4;
            if (f->tag[0] || !word(&q, eol, f->tag, sizeof f->tag) || q != eol || !tag_ok(f->tag))
                return false;
        } else if (n > 6 && !memcmp(p, "radio ", 6)) {
            if (!file_line(p + 6, eol, &f->radio))
                return false;
        } else if (n > 7 && !memcmp(p, "module ", 7)) {
            if (!file_line(p + 7, eol, &f->module))
                return false;
        } else if (n > 5 && !memcmp(p, "note ", 5)) {
            size_t k = n - 5 < sizeof f->note - 1 ? n - 5 : sizeof f->note - 1;
            while (k && k < n - 5 && ((unsigned char)p[5 + k] & 0xC0) == 0x80)
                k--;                     /* ne pas couper un caractère accentué */
            memcpy(f->note, p + 5, k);
            f->note[k] = 0;
        } else if (n > 4 && !memcmp(p, "sig ", 4)) {
            size_t h = n - 4;
            if (h % 2 || h / 2 > sizeof f->sig || !hex(f->sig, p + 4, h) || eol + 1 != end)
                return false;            /* la signature clôt la fiche */
            f->sig_len = h / 2;
            f->signed_len = (size_t)(p - text);
        }
        p = eol + 1;
    }
    return f->tag[0] && f->radio.size && f->module.size && f->sig_len;
}

bool maj_fiche_signed(const char *text, const maj_fiche_t *f, const unsigned char *pem, size_t pem_size)
{
    uint8_t h[32];
    mbedtls_pk_context pk;
    mbedtls_pk_init(&pk);
    bool ok = f->sig_len && mbedtls_sha256((const unsigned char *)text, f->signed_len, h, 0) == 0 &&
              mbedtls_pk_parse_public_key(&pk, pem, pem_size) == 0 && mbedtls_pk_can_do(&pk, MBEDTLS_PK_ECDSA) &&
              mbedtls_pk_verify(&pk, MBEDTLS_MD_SHA256, h, sizeof h, f->sig, f->sig_len) == 0;
    mbedtls_pk_free(&pk);
    return ok;
}
