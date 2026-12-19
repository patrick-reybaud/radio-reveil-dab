/* Symboles FontAwesome présents dans les polices ui_font_* en plus de ceux de LVGL
 * (liste complète dans sim/fonts_src/gen_fonts.sh). */
#ifndef UI_SYMBOLS_H
#define UI_SYMBOLS_H

#define UI_SYM_SIGNAL   "\xEF\x80\x92"  /* 0xF012 */
#define UI_SYM_CLOCK    "\xEF\x80\x97"  /* 0xF017 */
#define UI_SYM_STAR     "\xEF\x80\x85"  /* 0xF005 */
#define UI_SYM_MOON     "\xEF\x86\x86"  /* 0xF186 */
#define UI_SYM_SUN      "\xEF\x86\x85"  /* 0xF185 */
#define UI_SYM_MUSIC    "\xEF\x80\x81"  /* 0xF001 */
#define UI_SYM_TOWER    "\xEF\x94\x99"  /* 0xF519 */
#define UI_SYM_BELL_OFF "\xEF\x87\xB6"  /* 0xF1F6 */
#define UI_SYM_INFO     "\xEF\x81\xAA"  /* 0xF06A */
#define UI_SYM_SEARCH   "\xEF\x80\x82"  /* 0xF002 */
#define UI_SYM_SYNC     "\xEF\x8B\xB1"  /* 0xF2F1 */
#define UI_SYM_TIMER    "\xEF\x8B\xB2"  /* 0xF2F2 chronomètre */
#define UI_SYM_REWIND   "\xEF\x81\x8A"  /* 0xF04A */
#define UI_SYM_FORWARD  "\xEF\x81\x8E"  /* 0xF04E */
#define UI_SYM_FX       "\xEF\x83\x90"  /* 0xF0D0 baguette : effets */
#define UI_SYM_BACK10   "\xEF\x8B\xAA"  /* 0xF2EA flèche tournant à gauche : quelques secondes en arrière */
#define UI_SYM_FWD10    "\xEF\x8B\xB9"  /* 0xF2F9 flèche tournant à droite : en avant */
#define UI_SYM_AMBIENT  "\xEF\x9C\xAE"  /* 0xF72E vent : mode Ambient */
#define UI_SYM_LOCK     "\xEF\x80\xA3"  /* 0xF023 cadenas */
#define UI_SYM_SHIFT    "\xEF\x81\xA2"  /* 0xF062 flèche vers le haut : majuscules */
#define UI_SYM_KEY      "\xEF\x82\x84"  /* 0xF084 clé */
/* Bluetooth : LV_SYMBOL_BLUETOOTH (0xF293), ajouté aux polices le 07/12/2026.
 * Ajoutés le 19/12/2026, sous leur nom LVGL : LV_SYMBOL_LOOP (0xF079), LV_SYMBOL_BACKSPACE (0xF55A),
 * LV_SYMBOL_WIFI (0xF1EB), LV_SYMBOL_EYE_OPEN (0xF06E), LV_SYMBOL_EYE_CLOSE (0xF070). */

#endif
