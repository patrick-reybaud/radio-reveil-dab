/* Jeux de caractères DAB (ETSI TS 101 756) → UTF-8. */
#include <string.h>

#include "dab_charset.h"

/* EBU Latin (jeu 0), octets 0x80 à 0xFF ; 0x00 à 0x7F : identique à l'ASCII */
static const uint16_t ebu_latin_high[128] = {
    0x00E1, 0x00E0, 0x00E9, 0x00E8, 0x00ED, 0x00EC, 0x00F3, 0x00F2,
    0x00FA, 0x00F9, 0x00D1, 0x00C7, 0x015E, 0x00DF, 0x00A1, 0x0132,
    0x00E2, 0x00E4, 0x00EA, 0x00EB, 0x00EE, 0x00EF, 0x00F4, 0x00F6,
    0x00FB, 0x00FC, 0x00F1, 0x00E7, 0x015F, 0x011F, 0x0131, 0x0133,
    0x00AA, 0x03B1, 0x00A9, 0x2030, 0x011E, 0x011B, 0x0148, 0x0151,
    0x03C0, 0x20AC, 0x00A3, 0x0024, 0x2190, 0x2191, 0x2192, 0x2193,
    0x00BA, 0x00B9, 0x00B2, 0x00B3, 0x00B1, 0x0130, 0x0144, 0x0171,
    0x00B5, 0x00BF, 0x00F7, 0x00B0, 0x00BC, 0x00BD, 0x00BE, 0x00A7,
    0x00C1, 0x00C0, 0x00C9, 0x00C8, 0x00CD, 0x00CC, 0x00D3, 0x00D2,
    0x00DA, 0x00D9, 0x0158, 0x010C, 0x0160, 0x017D, 0x0110, 0x013F,
    0x00C2, 0x00C4, 0x00CA, 0x00CB, 0x00CE, 0x00CF, 0x00D4, 0x00D6,
    0x00DB, 0x00DC, 0x0159, 0x010D, 0x0161, 0x017E, 0x0111, 0x0140,
    0x00C3, 0x00C5, 0x00C6, 0x0152, 0x0177, 0x00DD, 0x00D5, 0x00D8,
    0x00DE, 0x014A, 0x0154, 0x0106, 0x015A, 0x0179, 0x0166, 0x00F0,
    0x00E3, 0x00E5, 0x00E6, 0x0153, 0x0175, 0x00FD, 0x00F5, 0x00F8,
    0x00FE, 0x014B, 0x0155, 0x0107, 0x015B, 0x017A, 0x0167, 0x0020,
};

/* Ajoute un point de code ; retourne 0 s'il ne tient pas (avec le 0 final). */
static size_t put_cp(uint32_t cp, char *out, size_t pos, size_t out_size)
{
    uint8_t b[4];
    size_t n;
    if (cp < 0x80) {
        b[0] = (uint8_t)cp;
        n = 1;
    } else if (cp < 0x800) {
        b[0] = (uint8_t)(0xC0 | cp >> 6);
        b[1] = (uint8_t)(0x80 | (cp & 0x3F));
        n = 2;
    } else {
        b[0] = (uint8_t)(0xE0 | cp >> 12);
        b[1] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F));
        b[2] = (uint8_t)(0x80 | (cp & 0x3F));
        n = 3;
    }
    if (pos + n + 1 > out_size)
        return 0;
    memcpy(out + pos, b, n);
    return n;
}

/* Longueur d'une séquence UTF-8 valide en in[0..len), 0 si invalide */
static size_t utf8_seq(const uint8_t *in, size_t len)
{
    size_t n;
    uint8_t c = in[0];
    if (c < 0x80)
        return 1;
    if (c >= 0xC2 && c <= 0xDF)
        n = 2;
    else if (c >= 0xE0 && c <= 0xEF)
        n = 3;
    else if (c >= 0xF0 && c <= 0xF4)
        n = 4;
    else
        return 0;
    if (n > len)
        return 0;
    for (size_t i = 1; i < n; i++)
        if ((in[i] & 0xC0) != 0x80)
            return 0;
    return n;
}

size_t dab_to_utf8(uint8_t charset, const uint8_t *in, size_t len, char *out, size_t out_size)
{
    size_t pos = 0;
    if (out_size == 0)
        return 0;
    for (size_t i = 0; i < len; i++) {
        uint8_t c = in[i];
        size_t n;
        if (c == 0)
            continue;
        if (charset == DAB_CHARSET_UTF8) {
            size_t seq = utf8_seq(in + i, len - i);
            if (seq == 0) {
                n = put_cp(0xFFFD, out, pos, out_size);
            } else {
                if (pos + seq + 1 > out_size)
                    break;
                memcpy(out + pos, in + i, seq);
                n = seq;
                i += seq - 1;
            }
        } else if (charset == DAB_CHARSET_EBU_LATIN && c >= 0x80) {
            n = put_cp(ebu_latin_high[c - 0x80], out, pos, out_size);
        } else {
            n = put_cp(c, out, pos, out_size);
        }
        if (n == 0)
            break;
        pos += n;
    }
    out[pos] = 0;
    return pos;
}

static int is_blank(char c)
{
    return c == ' ' || (c >= 0x09 && c <= 0x0D) || (c >= 0x1C && c <= 0x1F);
}

size_t dab_label_to_utf8(uint8_t charset, const uint8_t *in, size_t len, char *out, size_t out_size)
{
    size_t n = dab_to_utf8(charset, in, len, out, out_size);
    while (n > 0 && is_blank(out[n - 1]))
        out[--n] = 0;
    size_t start = 0;
    while (start < n && is_blank(out[start]))
        start++;
    if (start) {
        memmove(out, out + start, n - start + 1);
        n -= start;
    }
    return n;
}
