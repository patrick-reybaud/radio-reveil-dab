/* Reed-Solomon RS(120,110) du DAB+ (ETSI TS 102 563 §6) : code RS(255,245) raccourci,
 * GF(2^8) de polynôme 0x11D, générateur 2, première racine alpha^0
 * (même convention que reedsolo : RSCodec(10, nsize=255, fcr=0, prim=0x11D)). */
#ifndef DAB_RS_H
#define DAB_RS_H

#include <stdint.h>

#define DAB_RS_NSYM 10      /* octets de parité : corrige jusqu'à 5 octets */

/* Corrige en place un mot de code de n octets (n <= 255, parité en fin).
 * Retourne le nombre d'octets corrigés (0 = mot intact), ou -1 s'il n'est pas corrigeable
 * (le mot est alors laissé tel quel). */
int dab_rs_decode(uint8_t *cw, int n);

/* Calcule les DAB_RS_NSYM octets de parité de k = n - DAB_RS_NSYM octets (tests, émission). */
void dab_rs_encode(const uint8_t *msg, int k, uint8_t *parity);

#endif
