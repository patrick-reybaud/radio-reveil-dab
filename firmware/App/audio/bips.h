/* Bips pour régler le poste et l'enceinte ensemble (duo.h), au micro d'un téléphone ou à l'oreille.
 *
 * Cycle de mesure, 4 s à 48 kHz, une voie pour le haut-parleur du poste, une pour l'enceinte :
 *
 *      0 ms      balayage de 80 ms, fenêtre de Hann, en même temps dans les deux voies : montant de 1000 à
 *                5000 Hz dans le poste, descendant dans l'enceinte
 *   1200 ms      bruit de 500 ms, bande 500–4000 Hz, dans le poste seul
 *   2200 ms      le même bruit, joué à l'envers, dans l'enceinte seule
 *
 * Le téléphone mesure tout sur les deux bruits : l'écart entre leurs arrivées, moins une seconde, est le
 * retard à donner au poste ; l'écart entre leurs forces, le volume à retirer d'un côté. Joués l'un après
 * l'autre, le plus fort ne couvre jamais l'autre (jusqu'à la radio 0.18.1 le retard se mesurait sur les deux
 * balayages, joués ensemble : 18 dB d'écart suffisaient à perdre l'enceinte). À l'envers, l'un ne peut pas
 * être pris pour l'autre.
 *
 * Cycle d'essai à l'oreille, 4 s aussi : le même balayage montant des deux côtés à 0, 500, 1000 et 1500 ms
 * (bien réglés, ils n'en font qu'un), puis le bruit du poste à 2200 ms et celui de l'enceinte à 3000 ms (ils
 * doivent paraître aussi forts).
 *
 * Tout est déterminé par la position dans le cycle : la même suite d'échantillons à chaque cycle et sur
 * chaque poste. Crête à -1 dBFS : à l'appelant de baisser. Sans matériel : essayé sur Mac, qui écrit aussi
 * les deux voies dans des fichiers pour la page de mesure (make -C tests/duo). */
#ifndef BIPS_H
#define BIPS_H

#include <stdbool.h>
#include <stdint.h>

#define BIPS_RATE 48000u
#define BIPS_CYCLE (4u * BIPS_RATE)             /* trames d'un cycle */
#define BIPS_SWEEP (BIPS_RATE * 80u / 1000u)    /* durée d'un balayage */
#define BIPS_SWEEP_LOW 1000u
#define BIPS_SWEEP_HIGH 5000u
/* Bip éclair (mesure par les micros du module) : le même balayage en 20 ms. Court, parce qu'il part dans
 * l'enceinte à son plein niveau, au milieu d'un silence ; la bande est la même, et c'est elle qui fixe la
 * précision de la mesure (un quart de milliseconde). 80 ms jusqu'à la radio 0.19. */
#define BIPS_FLASH_MS 20u
#define BIPS_FLASH (BIPS_RATE * BIPS_FLASH_MS / 1000u)
#define BIPS_NOISE_LOCAL (BIPS_RATE * 1200u / 1000u)    /* début du bruit du poste */
#define BIPS_NOISE_REMOTE (BIPS_RATE * 2200u / 1000u)   /* début du bruit de l'enceinte */
#define BIPS_NOISE (BIPS_RATE / 2u)             /* durée d'un bruit */
#define BIPS_EAR_STEP (BIPS_RATE / 2u)          /* essai à l'oreille : un balayage toutes les 500 ms, */
#define BIPS_EAR_SWEEPS 4u                      /* quatre fois */
#define BIPS_EAR_LOCAL (BIPS_RATE * 2200u / 1000u)
#define BIPS_EAR_REMOTE (BIPS_RATE * 3000u / 1000u)
#define BIPS_NOISE_LOW 500u
#define BIPS_NOISE_HIGH 4000u
#define BIPS_FADE (BIPS_RATE / 100u)            /* fondu de 10 ms à chaque bout du bruit */
#define BIPS_PEAK 29204                         /* -1 dBFS */
/* Son très grave et très faible, dans l'enceinte seulement, tant qu'elle ne reçoit rien d'autre que des bips :
 * beaucoup d'enceintes coupent leur ampli dès qu'elles ne reçoivent plus rien, et avalent alors le début du son
 * suivant. 30 Hz à -40 dBFS : une petite enceinte ne le rend pas, et l'oreille ne l'entend qu'au-dessus de
 * 60 dB SPL, bien plus qu'une enceinte n'en donne à ce niveau. Jusqu'à la radio 0.20.0 c'était 120 Hz, qui
 * s'entendait dans une enceinte réglée à fond (poste du 28/12/2026) : il ne sert plus qu'en recours, quand
 * le bip de l'enceinte n'a pas été entendu (`loud`, quatre périodes pour une). */
#define BIPS_HOLD_PERIOD (BIPS_RATE / 30u)
#define BIPS_HOLD_PEAK 328                      /* -40 dBFS */
#define BIPS_HOLD_LOUD 4u                       /* le son de recours : 120 Hz */

/* Calcule les tables (67 Ko) ; à appeler une fois, au démarrage, avant bips_render(). 41 ms de calcul sans
 * rendre la main : dans une tâche en marche, il retenait l'interface, et le tactile n'en revenait pas
 * (poste du 27/12/2026, i2c_bus.h). */
void bips_init(void);
/* `n` échantillons de chaque voie à partir de la position `pos` (comptée depuis le début des bips :
 * le cycle recommence tous les BIPS_CYCLE). `ear` : cycle d'essai à l'oreille, sinon cycle de mesure. */
void bips_render(uint32_t pos, int16_t *local, int16_t *remote, uint32_t n, bool ear);
/* Bip éclair, pour la mesure par les micros du module (bt/duoctl.h) : un seul balayage de BIPS_FLASH trames,
 * au même échantillon dans les deux voies, montant dans le poste et descendant dans l'enceinte, puis rien.
 * `pos` est compté depuis son début. */
void bips_flash(uint32_t pos, int16_t *local, int16_t *remote, uint32_t n);
/* Son qui tient l'enceinte éveillée, à l'instant `pos` (zéro à l'instant zéro) ; `loud` : celui de recours */
int16_t bips_hold(uint32_t pos, bool loud);

#endif
