/* Gestion de l'énergie (phase 9) : veille et arrêt complet en mode Stop, chien de garde.
 *
 *  - Veille (radio éteinte, heure affichée) : l'écran garde son image (mode commande DSI), la SDRAM
 *    passe en auto-rafraîchissement et le M7 en Stop. Le RTC le réveille toutes les 15 s (chien de garde, heure à redessiner au changement de minute) ; le bouton Wakeup,
 *    le tactile et le joystick le réveillent aussitôt.
 *  - Arrêt complet (appui long sur Wakeup) : écran, radio et codec coupés, processeur en Stop ;
 *    seuls le bouton Wakeup et l'alarme RTC (90 s avant un réveil) le relancent.
 *  - Dans les deux cas le modem Bluetooth (ESP32) est éteint avant d'entrer en Stop (RST à la masse,
 *    btlink_suspend) et rallumé au réveil par l'utilisateur ou par l'alarme, pas aux réveils brefs
 *    du RTC.
 *  - Ni veille ni arrêt pendant qu'une mise à jour arrive ou qu'une nouvelle version est à l'essai
 *    (fwupdate_busy) ; pas de veille tant que le mode mise à jour est lancé.
 */
#ifndef POWER_H
#define POWER_H

#include <stdbool.h>
#include <stdint.h>

void power_init(void);
/* À appeler par la boucle de l'interface après le rendu : endort la carte si demandé. */
void power_poll(void);
/* Temps passé en Stop depuis le démarrage, en ms. Le tick de FreeRTOS s'y fige ; l'interface
 * l'ajoute au sien pour que ses délais (retour à l'horloge, notifications) continuent de courir. */
uint32_t power_slept_ms(void);
/* Ampli du haut-parleur (platform_board.c) : à appeler toutes les 50 ms par la boucle principale.
 * platform_amp_force : essais à la console, -1 automatique, 0 éteint, 1 allumé. */
void platform_amp_poll(void);
void platform_amp_force(int mode);
int platform_amp_forced(void);
/* Recherche du bruit de fond (platform_noise_modem_off) : tient le modem éteint, poste éveillé */
void power_modem_test(bool off);
/* Recharge le chien de garde (boucle principale) */
void power_kick(void);
/* Vrai si la carte vient de sortir d'un arrêt profond (Standby) */
bool power_woke_from_standby(void);

/* Essais : désactiver la mise en veille automatique, faire un cycle de Stop (cause du réveil :
 * 1 = RTC, 2 = alarme, 4 = utilisateur) */
void power_enable(bool on);
uint32_t power_sleep_once(void);
uint32_t power_test_wut(void);

/* Implémentation de platform.h */
void power_request(bool deep);
void power_set_alarm(int64_t utc);

#endif
