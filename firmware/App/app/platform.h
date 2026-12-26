/* Services matériels appelés par la logique portable (App/app, App/ui).
 * Carte : App/power/platform_board.c ; simulateur : sim/platform_sim.c.
 */
#ifndef PLATFORM_H
#define PLATFORM_H

#include <stdbool.h>
#include <stdint.h>

uint32_t platform_millis(void);
/* Le même, temps passé en mode Stop compris : platform_millis() s'y arrête. Pour mesurer des minutes
 * ou des heures de veille. */
uint32_t platform_uptime_ms(void);
void platform_backlight(uint8_t percent);       /* 0 = écran éteint */
/* Niveaux de basse consommation, du plus éveillé au plus éteint. Dans tous, le processeur est à
 * l'arrêt (mode Stop) et l'heure d'un réveil le relance. */
typedef enum {
    PLATFORM_LP_CLOCK,      /* l'heure reste affichée ; l'écran, le bouton et le joystick réveillent */
    PLATFORM_LP_DARK_TOUCH, /* écran éteint ; un toucher montre l'heure quelques secondes, le bouton rallume la radio */
    PLATFORM_LP_DARK,       /* écran éteint ; seul le bouton rallume la radio */
    PLATFORM_LP_OFF,        /* arrêt complet (appui long) : seul le bouton réveille, sans rallumer la radio */
} platform_lp_t;
/* Demande d'entrée en basse consommation après le prochain rafraîchissement */
void platform_low_power(platform_lp_t level);
/* Programme le réveil matériel (RTC) à l'instant UTC donné, 0 = aucun. */
void platform_set_wakeup(int64_t utc);
/* Heure UTC du dernier réveil déclenché, gardée d'un redémarrage à l'autre tant que la carte reste
 * alimentée (0 si aucune) : elle évite de faire sonner deux fois le même réveil après un
 * redémarrage. */
int64_t platform_alarm_mark(void);
void platform_set_alarm_mark(int64_t utc);
const char *platform_version(void);             /* à afficher : le numéro et la date */
const char *platform_version_number(void);      /* « 0.9.0 », à comparer */
/* Son de touche bref (retour d'un appui à l'écran) */
void platform_click(void);
/* Processeur : fréquence réelle du cœur (MHz : celle des bus, ou le double) et charge de la dernière
 * mesure (%) */
void platform_cpu_info(uint16_t *mhz, uint8_t *load);
/* true : le cœur reste à pleine vitesse ; false : il ralentit tant que la charge le permet */
void platform_cpu_fast(bool fast);
/* Fréquence des bus du processeur, en kHz : 200 000 d'origine, dans la bande de la radio numérique ;
 * les réglages d'essai l'en sortent (ui_horloge.c, CM7/Core/Src/main.c). */
uint32_t platform_bus_khz(void);
/* Réglage d'essai abandonné au dernier démarrage parce que le poste ne tenait pas, 0 sinon */
uint32_t platform_bus_abandoned_khz(void);
/* Prend ce réglage : sur la carte, le poste redémarre aussitôt et la fonction ne revient pas */
void platform_bus_set(uint32_t khz);
/* Circuit Ethernet de la carte, que le poste met en sommeil au démarrage : « éteint », ou « sans
 * réponse » s'il n'a pas pu être joint */
const char *platform_eth_state(void);
/* Recherche du bruit de fond (ui_bruit.c). Tant que `on` : l'ampli du haut-parleur reste allumé et
 * ne reçoit que du silence, pour écouter ce qui reste. Elle s'arrête d'elle-même si un réveil ou le
 * minuteur sonne. */
void platform_noise_test(bool on);
/* Pendant cette recherche : tient éteint le module Bluetooth et Wi-Fi */
void platform_noise_modem_off(bool off);

#endif
