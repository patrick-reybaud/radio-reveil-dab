/* Jeux de caractères DAB (ETSI TS 101 756) → UTF-8. */
#ifndef DAB_CHARSET_H
#define DAB_CHARSET_H

#include <stddef.h>
#include <stdint.h>

#define DAB_CHARSET_EBU_LATIN 0
#define DAB_CHARSET_LATIN1    4
#define DAB_CHARSET_UTF8      15

/* Convertit len octets en UTF-8 terminé par 0 (octets nuls ignorés, séquences UTF-8
 * invalides remplacées par U+FFFD, jamais de caractère coupé). Retourne la longueur écrite.
 * Les jeux inconnus sont traités comme du Latin-1. Avec 16 caractères, out_size = 49 suffit. */
size_t dab_to_utf8(uint8_t charset, const uint8_t *in, size_t len, char *out, size_t out_size);

/* Comme dab_to_utf8, puis supprime les blancs en début et en fin (labels FIG 1). */
size_t dab_label_to_utf8(uint8_t charset, const uint8_t *in, size_t len, char *out, size_t out_size);

#endif
