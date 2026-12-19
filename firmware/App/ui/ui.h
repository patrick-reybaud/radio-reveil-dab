/* Interface graphique LVGL du radio-réveil (800×480).
 *
 * Ordre d'initialisation : lv_init(), création de l'affichage et du tactile, app_init()
 * (charge réglages et stations), radio_init(), puis ui_init(). Ensuite, dans la tâche UI : lv_timer_handler() en continu,
 * app_tick() et ui_tick() toutes les 50 ms environ. Toutes ces fonctions s'appellent
 * depuis la même tâche (LVGL n'est pas réentrant).
 */
#ifndef UI_UI_H
#define UI_UI_H

#include <stdbool.h>

/* Joystick : haut/bas = volume, gauche/droite = présélection précédente/suivante,
 * centre = pause/direct (radio) ou snooze (sonnerie). En veille, toute touche rallume
 * seulement l'éclairage. */
enum { UI_KEY_UP, UI_KEY_DOWN, UI_KEY_LEFT, UI_KEY_RIGHT, UI_KEY_ENTER };

void ui_init(void);
void ui_tick(void);
void ui_key(int key);

/* Essais et captures : affiche un écran par son nom ("radio", "standby", "ringing",
 * "stations", "alarms", "alarm_edit", "settings", "settings_display", "settings_bt",
 * "settings_info", "bt_scan", "maj", "eq", "bruit", "replay", "replay_find", "replay_favs", "scan", "presets", "timer"). Retourne false si le nom est inconnu. */
bool ui_show_by_name(const char *name);

#endif
