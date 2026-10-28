/* Bus I2C4 partagé entre le tactile (tâche principale, toutes les 10 ms) et le codec WM8994
 * (tâche audio quand la fréquence d'échantillonnage change, tâche principale en veille).
 * La BSP ne protège pas le bus : on le verrouille autour de chaque usage.
 *
 * Panne observée une fois (radio allumée, puis en veille) : horloges I2C4 et APB du RTC coupées
 * dans RCC->APB4ENR (0x00000002 au lieu de 0x00010082), cause non identifiée. Chaque lecture du
 * tactile attendait alors son délai complet, la boucle principale ne voyait plus les appuis
 * courts du bouton. i2c_bus_check() détecte la panne, la note dans la console et relance les
 * horloges. */
#ifndef I2C_BUS_H
#define I2C_BUS_H

void i2c_bus_lock(void);
void i2c_bus_unlock(void);
/* Vérifie les horloges de l'I2C4 et du RTC, les relance si besoin ; sans verrou */
void i2c_bus_check(void);

#endif
