/* Éléments partagés entre les écrans (usage interne à App/ui). */
#ifndef UI_PRIV_H
#define UI_PRIV_H

#include <stdint.h>

#include "btctl.h"
#include "lvgl.h"
#include "radio.h"
#include "replay.h"
#include "ui.h"
#include "ui_symbols.h"

LV_FONT_DECLARE(ui_font_16)
LV_FONT_DECLARE(ui_font_20)
LV_FONT_DECLARE(ui_font_28)
LV_FONT_DECLARE(ui_font_36)
LV_FONT_DECLARE(ui_font_clock56)
LV_FONT_DECLARE(ui_font_clock170)

#define UI_W 800
#define UI_H 480
#define UI_PAD 16
#define UI_HEADER_H 64
#define UI_CLOSE_W 56       /* croix rouge de sortie des menus et des fenêtres */
/* Bord droit libre du bandeau, à gauche de la croix de sortie */
#define UI_HEADER_RIGHT (UI_W - 8 - UI_CLOSE_W - 8)
#define UI_HEADER_TITLE_X 24
/* Zone de contenu d'un menu ou d'une fenêtre, sous le bandeau */
#define UI_CONTENT_W (UI_W - 2 * UI_PAD)
#define UI_CONTENT_H (UI_H - UI_HEADER_H - 2 * UI_PAD)
#define UI_PRESETS 6        /* présélections affichées (PRESETS_MAX en mémoire) */

#define UI_COL_BG       lv_color_hex(0x0A0D12)
#define UI_COL_PANEL    lv_color_hex(0x151B23)
#define UI_COL_BTN      lv_color_hex(0x1E2631)
#define UI_COL_BTN_PR   lv_color_hex(0x415471)  /* appuyé : nettement plus clair */
#define UI_COL_LINE     lv_color_hex(0x2A3442)
#define UI_COL_TEXT     lv_color_hex(0xE8EAED)
#define UI_COL_DIM      lv_color_hex(0x8B95A5)
#define UI_COL_FAINT    lv_color_hex(0x4A5566)
#define UI_COL_ACCENT   lv_color_hex(0xFFB020)  /* ambre : lisible la nuit sans éblouir */
#define UI_COL_ON_ACC   lv_color_hex(0x1A1200)
#define UI_COL_GREEN    lv_color_hex(0x4CC38A)
#define UI_COL_RED      lv_color_hex(0xE5534B)

typedef enum {
    UI_SCR_RADIO,
    UI_SCR_STANDBY,
    UI_SCR_RINGING,
    UI_SCR_STATIONS,
    UI_SCR_ALARMS,
    UI_SCR_ALARM_EDIT,
    UI_SCR_SETTINGS,
    UI_SCR_SCAN,
    UI_SCR_REPLAY,          /* émissions d'une journée */
    UI_SCR_REPLAY_SHOW,     /* épisodes d'une émission */
    UI_SCR_COUNT
} ui_scr_t;
#define UI_SCR_PREVIOUS UI_SCR_COUNT    /* cible de la croix : l'écran d'où l'on vient */

/* Objet simple (rangée de liste, carte) qui réagit au toucher : il fait le son de touche */
#define UI_FLAG_CLICK_ZONE LV_OBJ_FLAG_USER_1

/* État radio lu une fois par ui_tick() */
extern radio_status_t ui_rs;
/* État Bluetooth lu une fois par ui_tick() (ui_bt.c) */
extern btctl_status_t ui_bt;
/* État du replay lu une fois par ui_tick() (scr_replay.c) */
extern replay_status_t ui_rp;

void ui_show(ui_scr_t scr);
void ui_home(void);
ui_scr_t ui_current(void);

/* Construction */
lv_obj_t *ui_screen_create(void);
/* Bandeau avec titre et croix rouge qui ferme le menu vers back (UI_SCR_PREVIOUS : l'écran
 * d'où l'on vient ; UI_SCR_RADIO : l'écran principal) ; retourne le libellé du titre. Les
 * boutons ajoutés au bandeau s'alignent sur UI_HEADER_RIGHT. Les notifications y prennent la
 * place du titre. */
lv_obj_t *ui_header(lv_obj_t *scr, const char *title, ui_scr_t back);
/* Largeur laissée aux notifications à la place du titre, si des boutons occupent le bandeau */
void ui_header_notif_width(lv_obj_t *title, int32_t max_w);
lv_obj_t *ui_btn(lv_obj_t *parent, const char *text, const lv_font_t *font,
                 lv_event_cb_t cb, void *user_data);
lv_obj_t *ui_label(lv_obj_t *parent, const char *text, const lv_font_t *font, lv_color_t color);
lv_obj_t *ui_panel(lv_obj_t *parent);
void ui_style_slider(lv_obj_t *slider);
void ui_style_switch(lv_obj_t *sw);
void ui_style_roller(lv_obj_t *roller, const lv_font_t *font);
void ui_style_dropdown(lv_obj_t *dd);
void ui_btn_set_checked_style(lv_obj_t *btn);
void ui_set_text(lv_obj_t *label, const char *text);    /* sans redessin si inchangé */

/* Fenêtre plein écran sur la couche supérieure (bandeau avec titre et croix) ; retourne la
 * zone de contenu, UI_CONTENT_W × UI_CONTENT_H. */
lv_obj_t *ui_modal_open(const char *title);
void ui_modal_close(void);
/* La dernière fenêtre ouverte a-t-elle été fermée par sa croix (et non par un réveil, le minuteur,
 * un changement de mode ou son délai) ? À lire dans le rappel de suppression de son contenu. */
bool ui_modal_closed_by_user(void);
/* Notification brève, à la place réservée par l'écran affiché (en haut de l'écran sinon) */
void ui_toast(const char *text);
/* Réserve la place des notifications de l'écran scr : alignées dans parent, elles cachent
 * hide (s'il y en a un) pendant qu'elles sont affichées. */
void ui_notif_slot(lv_obj_t *scr, lv_obj_t *parent, lv_obj_t *hide, lv_align_t align,
                   int32_t x, int32_t y, int32_t max_w);

/* Popups communs */
void ui_preset_assign_popup(uint16_t sid);
/* Minuteur de cuisine (ui_timer.c) : fenêtre de réglage (molettes) ou, s'il tourne, temps
 * restant avec − et + ; widget « − ⏱ 04:32 + » pour les écrans ; alerte plein écran. */
void ui_timer_popup(void);
lv_obj_t *ui_timer_widget(lv_obj_t *parent, const lv_font_t *font, int32_t h);
/* Met à jour le widget ; retourne true s'il est visible (minuteur en marche) */
bool ui_timer_widget_refresh(lv_obj_t *widget);
void ui_timer_tick(void);

/* Textes */
const char *ui_pty_name(uint8_t pty);
extern const char *const ui_day_short[7];       /* lun. … dim. (index tm_wday) */
extern const char *const ui_day_long[7];
extern const char *const ui_month_short[12];
extern const char *const ui_month_long[12];
extern const char *const ui_day_letter[7];       /* L M M J V S D (index lundi = 0) */
/* "🔔 06:45", "🔔 lun. 06:45", "Snooze 06:54" ; chaîne vide si aucun réveil */
void ui_next_alarm_text(char *buf, size_t n, bool with_icon);
const char *ui_state_text(radio_state_t st);

/* Écrans : création une fois au démarrage, rafraîchissement à chaque ui_tick() quand visible,
 * entrée à chaque affichage. */
lv_obj_t *scr_radio_create(void);
void scr_radio_refresh(void);
lv_obj_t *scr_standby_create(void);
void scr_standby_refresh(void);
void scr_standby_enter(void);
lv_obj_t *scr_ringing_create(void);
void scr_ringing_refresh(void);
lv_obj_t *scr_stations_create(void);
void scr_stations_enter(void);
void scr_stations_refresh(void);
lv_obj_t *scr_alarms_create(void);
void scr_alarms_enter(void);
lv_obj_t *scr_alarm_edit_create(void);
void scr_alarm_edit_open(int index);
lv_obj_t *scr_settings_create(void);
void scr_settings_enter(void);
void scr_settings_refresh(void);
void scr_settings_tab(int tab);
/* Bluetooth (ui_bt.c) : onglet des réglages, fenêtre de recherche d'enceintes, notifications */
void ui_bt_build_tab(lv_obj_t *tab, int32_t row_w);
void ui_bt_refresh_tab(void);
void ui_bt_scan_open(void);
bool ui_bt_scan_shown(void);
void ui_bt_tick(void);
/* Égaliseur du haut-parleur (ui_eq.c) : fenêtre ouverte depuis Réglages › Son */
void ui_eq_open(void);
bool ui_eq_shown(void);
void ui_eq_tick(void);
/* Recherche du bruit de fond du haut-parleur (ui_bruit.c) : fenêtre ouverte depuis Réglages › Infos */
void ui_bruit_open(void);
bool ui_bruit_shown(void);
void ui_bruit_tick(void);
/* Mise à jour sans fil (ui_maj.c) : fenêtre, suivi, annonce de la version adoptée ou refusée */
void ui_maj_open(void);
bool ui_maj_shown(void);
void ui_maj_tick(void);
/* Replay (scr_replay.c) : les deux listes, et les notifications de fin ou d'échec */
lv_obj_t *scr_replay_create(void);
lv_obj_t *scr_replay_show_create(void);
void scr_replay_enter(void);
void scr_replay_show_enter(void);
void scr_replay_refresh(void);
void ui_replay_tick(void);
/* La station en cours a-t-elle un catalogue, et le modem est-il là pour l'interroger ? */
bool ui_replay_offered(void);
/* « aujourd'hui », « hier », « mardi 15 déc. » */
void ui_replay_day_text(char *buf, size_t n, uint32_t utc, bool with_time);
lv_obj_t *scr_scan_create(void);
void scr_scan_enter(void);
void scr_scan_refresh(void);

#endif
