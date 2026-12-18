/* Services matériels appelés par la logique portable (App/app, App/ui).
 * Carte : App/power/platform_board.c ; simulateur : sim/platform_sim.c.
 */
#ifndef PLATFORM_H
#define PLATFORM_H

#include <stdbool.h>
#include <stdint.h>

uint32_t platform_millis(void);
void platform_backlight(uint8_t percent);       /* 0 = écran éteint */
/* Demande d'entrée en basse consommation après le prochain rafraîchissement.
 * deep = false : Stop avec réveil RTC chaque minute ; true : Standby. */
void platform_low_power(bool deep);
/* Programme le réveil matériel (RTC) à l'instant UTC donné, 0 = aucun. */
void platform_set_wakeup(int64_t utc);
/* Heure UTC du dernier réveil déclenché, gardée d'un redémarrage à l'autre tant que la carte reste
 * alimentée (0 si aucune) : elle évite de faire sonner deux fois le même réveil après un
 * redémarrage. */
int64_t platform_alarm_mark(void);
void platform_set_alarm_mark(int64_t utc);
const char *platform_version(void);
/* Son de touche bref (retour d'un appui à l'écran) */
void platform_click(void);
/* Processeur : vitesse du cœur (MHz) et charge de la dernière mesure (%) */
void platform_cpu_info(uint16_t *mhz, uint8_t *load);
/* true : le cœur reste à pleine vitesse ; false : il ralentit tant que la charge le permet */
void platform_cpu_fast(bool fast);
/* Recherche du bruit de fond (ui_bruit.c). Tant que `on` : l'ampli du haut-parleur reste allumé et
 * ne reçoit que du silence, pour écouter ce qui reste. Elle s'arrête d'elle-même si un réveil ou le
 * minuteur sonne. */
void platform_noise_test(bool on);
/* Pendant cette recherche : tient éteint le module Bluetooth et Wi-Fi */
void platform_noise_modem_off(bool off);

#endif
