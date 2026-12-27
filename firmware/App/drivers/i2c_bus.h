/* Bus I2C4 partagé entre le tactile (tâche principale, toutes les 10 ms) et le codec WM8994
 * (tâche audio quand la fréquence d'échantillonnage change, tâche principale en veille).
 * La BSP ne protège pas le bus : on le verrouille autour de chaque usage.
 *
 * Panne observée une fois (radio allumée, puis en veille) : horloges I2C4 et APB du RTC coupées
 * dans RCC->APB4ENR (0x00000002 au lieu de 0x00010082), cause non identifiée. Chaque lecture du
 * tactile attendait alors son délai complet, la boucle principale ne voyait plus les appuis
 * courts du bouton. i2c_bus_check() détecte la panne, la note dans la console et relance les
 * horloges.
 *
 * Panne du 27/12/2026 (poste fermé, radio 0.18.0) : plus de tactile après avoir lancé une mesure de
 * l'enceinte. Cause la plus probable : les bips étaient calculés à ce moment-là, 41 ms sans rendre la main à
 * l'interface ; tombées au milieu d'une lecture du tactile, elles dépassent le délai du pilote (20 ms), qui
 * abandonne l'échange et laisse le bus dans cet état pour toujours. Le calcul est désormais fait au
 * démarrage (audio/bips.h), et i2c_bus_repair() remet le bus en ordre quelle qu'en soit la cause (une
 * impulsion électrique sur ses fils ferait le même effet) ; prendre le verrou suffit à le vérifier.
 * Essai sur Mac, avec le vrai pilote de ST : make -C tests/i2c. */
#ifndef I2C_BUS_H
#define I2C_BUS_H

#include <stdbool.h>

/* Prend le bus, et le remet en ordre si l'échange d'avant n'a pas été mené au bout */
void i2c_bus_lock(void);
void i2c_bus_unlock(void);
/* Vérifie les horloges de l'I2C4 et du RTC, les relance si besoin ; sans verrou */
void i2c_bus_check(void);
/* Après un échange, verrou pris : relance les horloges s'il le faut, et remet le bus en ordre si l'échange n'a
 * pas été mené au bout. true : c'était le cas, il est à refaire. */
bool i2c_bus_repair(void);

#endif
