/* Configuration LVGL du simulateur. Les valeurs non définies ici prennent les défauts de
 * lv_conf_internal.h. La carte a son propre lv_conf.h : garder les mêmes réglages
 * d'affichage (RGB565, polices) pour que le rendu soit identique. */
#ifndef LV_CONF_H
#define LV_CONF_H

#define LV_COLOR_DEPTH 16

#define LV_USE_STDLIB_MALLOC LV_STDLIB_BUILTIN
#define LV_MEM_SIZE (1024U * 1024U)

#define LV_DEF_REFR_PERIOD 33
#define LV_DPI_DEF 130
#define LV_USE_OS LV_OS_NONE

#define LV_USE_LOG 1
#define LV_LOG_LEVEL LV_LOG_LEVEL_WARN
#define LV_LOG_PRINTF 1

/* Polices de l'interface (App/ui/fonts), Montserrat intégrée inutile */
#define LV_FONT_MONTSERRAT_14 0
#define LV_FONT_CUSTOM_DECLARE LV_FONT_DECLARE(ui_font_16) LV_FONT_DECLARE(ui_font_20)
#define LV_FONT_DEFAULT &ui_font_20

#define LV_USE_QRCODE 1        /* adresse de la page de configuration (ui_wifi.c) */

#define LV_USE_THEME_DEFAULT 1
#define LV_THEME_DEFAULT_DARK 1

#define LV_USE_SDL 1
#define LV_SDL_INCLUDE_PATH <SDL.h>
#define LV_SDL_RENDER_MODE LV_DISPLAY_RENDER_MODE_DIRECT
#define LV_SDL_BUF_COUNT 1
#define LV_SDL_FULLSCREEN 0
#define LV_SDL_DIRECT_EXIT 1

#endif
