/* Écran DSI 800×480 en mode commande (le contrôleur garde l'image) + LVGL + tactile. */
#ifndef DISPLAY_DRV_H
#define DISPLAY_DRV_H

#include <stdbool.h>
#include <stdint.h>

#define DISPLAY_W 800
#define DISPLAY_H 480

/* Initialise LTDC, DSI et la dalle (OTM8009A ou NT35510 détectée). La SDRAM doit être prête. */
bool display_init(void);
/* Crée l'affichage et l'entrée tactile LVGL (après lv_init). */
void display_lvgl_init(void);
/* Rétroéclairage 0..100 (0 = dalle éteinte). Une valeur non nulle est portée à au moins
 * DISPLAY_BRIGHTNESS_MIN : en dessous, la dalle s'éteint. */
#define DISPLAY_BRIGHTNESS_MIN 5
void display_brightness(uint8_t percent);
/* Veille : lien DSI en ULPM (la dalle garde son image) ; reprise après un mode Stop
 * (horloge LTDC à relancer). */
void display_suspend(void);
void display_resume(void);
/* Dalle éteinte et en sommeil (arrêt complet), puis réveillée */
void display_off(void);
void display_on(void);
/* Nom du contrôleur détecté. */
const char *display_panel_name(void);
/* Nombre de rafraîchissements DSI effectués (diagnostic). */
uint32_t display_refresh_count(void);

/* Le toucher en cours n'est pas transmis à l'interface (il vient de réveiller le poste) */
void display_touch_swallow(void);
/* Un toucher a-t-il été vu pendant que la dalle dormait ? (lu une fois : la réponse s'efface) */
bool display_touch_asleep(void);

#endif
