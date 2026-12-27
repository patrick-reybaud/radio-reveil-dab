/* Lecture du tactile (FT6x06, bus I2C4 partagé avec le codec : i2c_bus.h).
 *
 * Le pilote de ST ne suffit pas : quand un échange est interrompu au-delà de son délai de 20 ms, il laisse le
 * bus bloqué, ou un octet non lu qui décale toutes les lectures suivantes sans qu'aucune n'échoue. Les deux
 * font le même effet, un tactile mort jusqu'à la coupure du courant (poste du 27/12/2026). Chaque lecture
 * vérifie donc que le bus est resté propre, le remet en marche sinon, et recommence.
 * Essai sur Mac : make -C tests/i2c. */
#ifndef TOUCH_H
#define TOUCH_H

#include <stdbool.h>
#include <stdint.h>

/* À appeler toutes les 10 ms environ. false : le tactile n'a pas répondu. Sinon `down` dit si un doigt est
 * posé, et `x`, `y` où il l'est (inchangés s'il ne l'est pas). Un tactile qui ne répond plus, ou qui voit un
 * doigt immobile pendant une minute, est dit au journal, une fois. */
bool touch_get(bool *down, int32_t *x, int32_t *y);

#endif
