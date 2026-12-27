/* Bips de mesure pour régler le poste et l'enceinte ensemble avec le micro d'un téléphone (duo.h).
 *
 * Un cycle de 4 s à 48 kHz, une voie pour le haut-parleur du poste, une pour l'enceinte :
 *
 *      0 ms      balayage de 80 ms, fenêtre de Hann, en même temps dans les deux voies :
 *                montant de 1000 à 5000 Hz dans le poste, descendant de 5000 à 1000 Hz dans l'enceinte.
 *                Le téléphone les entend l'un après l'autre : l'écart est le retard à donner au poste.
 *   1200 ms      bruit de 500 ms, bande 500–4000 Hz, dans le poste seul
 *   2200 ms      le même bruit dans l'enceinte seule. La différence de niveau des deux bruits donne
 *                le volume à retirer d'un côté.
 *
 * Tout est déterminé par la position dans le cycle : la même suite d'échantillons à chaque cycle et sur
 * chaque poste. Crête à -6 dBFS. Sans matériel : essayé sur Mac, qui écrit aussi les deux voies dans des
 * fichiers pour la page de mesure (make -C tests/duo). */
#ifndef BIPS_H
#define BIPS_H

#include <stdint.h>

#define BIPS_RATE 48000u
#define BIPS_CYCLE (4u * BIPS_RATE)             /* trames d'un cycle */
#define BIPS_SWEEP (BIPS_RATE * 80u / 1000u)    /* durée d'un balayage */
#define BIPS_SWEEP_LOW 1000u
#define BIPS_SWEEP_HIGH 5000u
#define BIPS_NOISE_LOCAL (BIPS_RATE * 1200u / 1000u)    /* début du bruit du poste */
#define BIPS_NOISE_REMOTE (BIPS_RATE * 2200u / 1000u)   /* début du bruit de l'enceinte */
#define BIPS_NOISE (BIPS_RATE / 2u)             /* durée d'un bruit */
#define BIPS_NOISE_LOW 500u
#define BIPS_NOISE_HIGH 4000u
#define BIPS_FADE (BIPS_RATE / 100u)            /* fondu de 10 ms à chaque bout du bruit */
#define BIPS_PEAK 16384                         /* -6 dBFS */

/* Calcule les tables (63 Ko) ; à appeler une fois, au démarrage, avant bips_render(). 41 ms de calcul sans
 * rendre la main : dans une tâche en marche, il retenait l'interface, et le tactile n'en revenait pas
 * (poste du 27/12/2026, i2c_bus.h). */
void bips_init(void);
/* `n` échantillons de chaque voie à partir de la position `pos` (comptée depuis le début des bips :
 * le cycle recommence tous les BIPS_CYCLE) */
void bips_render(uint32_t pos, int16_t *local, int16_t *remote, uint32_t n);

#endif
