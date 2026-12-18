/* Rééchantillonnage 44,1 kHz → 48 kHz, stéréo 16 bits (rapport 160/147).
 *
 * Le téléphone envoie en général du 44,1 kHz ; le codec de la radio tourne à 48 kHz. Filtre
 * polyphase : sinus cardinal fenêtré (Kaiser), 32 points par phase, 160 phases. Code portable,
 * essayé sur le poste par tests/resample.
 */
#ifndef RESAMPLE_H
#define RESAMPLE_H

#include <stdint.h>

#define RS_TAPS 32

typedef struct {
    int16_t hist[RS_TAPS][2];   /* dernières trames reçues, la plus récente en tête */
    int phase;                  /* position de la prochaine trame de sortie, en 160es de trame d'entrée */
} rs441_t;

void rs441_init(rs441_t *r);

/* Trames de sortie produites au plus pour n trames d'entrée */
#define RS441_MAX_OUT(n) ((n) * 160u / 147u + 2u)

/* Convertit n trames stéréo ; `out` reçoit au plus RS441_MAX_OUT(n) trames. Retourne leur nombre. */
uint32_t rs441_process(rs441_t *r, const int16_t *in, uint32_t n, int16_t *out);

#endif
