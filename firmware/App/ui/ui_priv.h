/* Éléments partagés entre les écrans (usage interne à App/ui). */
#ifndef UI_PRIV_H
#define UI_PRIV_H

#include <stdint.h>

#include "btctl.h"
#include "lvgl.h"
#include "majauto.h"
#include "radio.h"
#include "replay.h"
#include "ui.h"
#include "ui_symbols.h"
#include "wifictl.h"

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
#define UI_JUMP_S 10        /* saut en arrière ou en avant, en direct comme en replay (touches, joystick) */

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
    UI_SCR_REPLAY_FIND,     /* émissions trouvées par une recherche */
    UI_SCR_REPLAY_FAVS,     /* émissions favorites */
    UI_SCR_WEB,             /* radios en ligne favorites */
    UI_SCR_WEB_FIND,        /* radios en ligne trouvées dans l'annuaire */
    UI_SCR_COUNT
} ui_scr_t;
#define UI_SCR_PREVIOUS UI_SCR_COUNT    /* cible de la croix : l'écran d'où l'on vient */

/* Objet simple (rangée de liste, carte) qui réagit au toucher : il fait le son de touche */
#define UI_FLAG_CLICK_ZONE LV_OBJ_FLAG_USER_1
/* Objet d'une liste qui réagit aussi à l'appui long : le son de touche vient alors à ce moment */
#define UI_FLAG_LONG_ACTION LV_OBJ_FLAG_USER_2
/* Objet qu'on fait tourner ou glisser : le doigt qui en sort ne le lâche pas (les boutons, si) */
#define UI_FLAG_DRAG LV_OBJ_FLAG_USER_3

/* État radio lu une fois par ui_tick() */
extern radio_status_t ui_rs;
/* État Bluetooth lu une fois par ui_tick() (ui_bt.c) */
extern btctl_status_t ui_bt;
/* État du replay lu une fois par ui_tick() (scr_replay.c) */
extern replay_status_t ui_rp;
/* État du Wi-Fi lu une fois par ui_tick() (ui_wifi.c) */
extern wifictl_status_t ui_wf;
/* Mises à jour publiées sur GitHub, lues une fois par ui_tick() (ui_github.c) */
extern majauto_info_t ui_gh;

/* Onglets des réglages, dans l'ordre de l'écran */
enum { UI_TAB_TIME, UI_TAB_DISPLAY, UI_TAB_SOUND, UI_TAB_STATIONS, UI_TAB_BT, UI_TAB_WIFI, UI_TAB_INFO };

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
/* Curseur fait pour le doigt (ui_slider.c) : poignée allongée de UI_SLIDER_KNOB_W points de large, qui
 * dépasse de moitié aux deux bouts de la piste. Laisser cette marge de chaque côté du curseur. */
#define UI_SLIDER_KNOB_W 56
#define UI_SLIDER_MARGIN (UI_SLIDER_KNOB_W / 2)
void ui_style_slider(lv_obj_t *slider);
void ui_style_switch(lv_obj_t *sw);
void ui_style_roller(lv_obj_t *roller, const lv_font_t *font);
void ui_style_dropdown(lv_obj_t *dd);
/* Lignes d'une liste déroulante de sonneries : celles du poste, puis les fichiers de l'utilisateur
 * (sons.h), une note devant leur nom, coupé s'il est long. La ligne n est la sonnerie ring_id_at(n). */
void ui_ring_options(char *buf, size_t size);
void ui_btn_set_checked_style(lv_obj_t *btn);
/* Texte d'un libellé, sans redessin s'il est inchangé, même coupé par « … » (ui_text.c) */
void ui_set_text(lv_obj_t *label, const char *text);
bool ui_label_text_is(lv_obj_t *label, const char *text);
/* Couleurs et bordure posées à chaque rafraîchissement d'un écran : sans redessin si elles n'ont pas
 * changé. Les fonctions de LVGL redessinent l'objet à chaque appel, même à valeur égale, et sur la
 * carte chaque redessin envoie une image entière à la dalle. */
void ui_set_text_color(lv_obj_t *obj, lv_color_t color);
void ui_set_bg_color(lv_obj_t *obj, lv_color_t color);
void ui_set_border_width(lv_obj_t *obj, int32_t width);
void ui_set_hidden(lv_obj_t *obj, bool hidden);

/* Fenêtre plein écran sur la couche supérieure (bandeau avec titre et croix) ; retourne la
 * zone de contenu, UI_CONTENT_W × UI_CONTENT_H. */
lv_obj_t *ui_modal_open(const char *title);
void ui_modal_close(void);
/* La dernière fenêtre ouverte a-t-elle été fermée par sa croix (et non par un réveil, le minuteur,
 * un changement de mode ou son délai) ? À lire dans le rappel de suppression de son contenu. */
bool ui_modal_closed_by_user(void);
/* Notification brève, à la place réservée par l'écran affiché (en haut de l'écran sinon) */
void ui_toast(const char *text);
bool ui_toast_active(void);
bool ui_toast_end(void);        /* la retire tout de suite ; false s'il n'y en avait pas */
void ui_toast_again(void);      /* remontre la dernière, retirée avant d'avoir été lue */
/* Réserve la place des notifications de l'écran scr : alignées dans parent, elles cachent
 * hide (s'il y en a un) pendant qu'elles sont affichées. */
void ui_notif_slot(lv_obj_t *scr, lv_obj_t *parent, lv_obj_t *hide, lv_align_t align,
                   int32_t x, int32_t y, int32_t max_w);

/* Popups communs : choix de la touche de présélection qui gardera cette station DAB+, ou cette radio
 * en ligne */
void ui_preset_assign_popup(uint16_t sid);
void ui_preset_assign_web_popup(const webradio_t *st);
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
/* Volume de l'écran principal (ui_volume.c) : molette en haut à droite ; pendant qu'on la tourne, le
 * niveau s'affiche à la place de `clock_zone`. ui_volume_notify : le volume vient d'être changé de
 * `delta` autrement (joystick), `moved` faux s'il était en butée. */
void ui_volume_create(lv_obj_t *scr, lv_obj_t *clock_zone);
void ui_volume_refresh(void);
void ui_volume_notify(int delta, bool moved);
/* Égaliseur du haut-parleur (ui_eq.c) : fenêtre ouverte depuis Réglages › Son */
void ui_eq_open(void);
bool ui_eq_shown(void);
void ui_eq_tick(void);

/* Poste et enceinte ensemble (ui_duo.c) : ce que fait le haut-parleur du poste quand une enceinte
 * joue, et son retard */
void ui_duo_open(void);
bool ui_duo_shown(void);
void ui_duo_tick(void);             /* à chaque tour, fenêtre ouverte ou non : écrit aussi les profils modifiés */
const char *ui_duo_label(void);     /* le choix en cours, en deux mots, pour la touche qui ouvre la fenêtre */
/* Recherche du bruit de fond du haut-parleur (ui_bruit.c) : fenêtre ouverte depuis Réglages › Infos */
void ui_bruit_open(void);
bool ui_bruit_shown(void);
void ui_bruit_tick(void);
/* Effets sur la radio (ui_fx.c) : fenêtre ouverte depuis l'écran principal ; libellé de l'effet en
 * cours pour le bouton qui l'ouvre (chaîne vide si aucun) */
void ui_fx_open(void);
bool ui_fx_shown(void);
void ui_fx_tick(void);
void ui_fx_label(char *buf, size_t n);
/* Mise à jour sans fil (ui_maj.c) : fenêtre, suivi, annonce de la version adoptée ou refusée */
void ui_maj_open(void);
bool ui_maj_shown(void);
void ui_maj_tick(void);
void ui_maj_left(void);     /* fenêtre du Wi-Fi fermée par le poste : le mode reste lancé, à dire */
/* Mises à jour par GitHub (ui_github.c) : fenêtre ouverte depuis Réglages › Infos, annonce */
void ui_github_open(void);
bool ui_github_busy(void);      /* fenêtre ouverte sur une recherche ou une installation en cours */
void ui_github_tick(void);
/* « Version 0.9.1 disponible » ; false s'il n'y a rien de nouveau */
bool ui_github_offer(char *buf, size_t n);
/* Déclarer un bug (ui_bug.c) : bouton de Réglages › Infos. Ouvre une fenêtre avec le QR code de la page
 * du poste, où le journal se copie d'un bouton ; de là, l'envoi d'un ticket sur GitHub (clavier du titre,
 * puis fenêtre de suivi). La fenêtre de suivi s'ouvre tout de suite si un envoi est en cours ou n'a pas
 * abouti. */
void ui_bug_start(void);
bool ui_bug_busy(void);         /* fenêtre ouverte sur une déclaration en cours */
void ui_bug_tick(void);
/* Clavier tactile (ui_kbd.c) : fenêtre de saisie d'une ligne. Le rappel reçoit le texte validé, ou
 * NULL si la fenêtre a été fermée par sa croix ; il n'est pas appelé si c'est le poste qui l'a
 * fermée (réveil, délai). Le texte n'est valable que pendant le rappel. */
typedef void (*ui_kbd_cb_t)(const char *text, void *user);
typedef struct {
    const char *title;      /* bandeau de la fenêtre */
    const char *hint;       /* ligne d'aide sous la saisie, ou NULL */
    const char *initial;    /* texte de départ, ou NULL */
    int min_len, max_len;   /* en octets ; max_len 0 = pas de limite propre */
    bool password;          /* touche « œil » pour masquer ce qu'on tape */
    bool upper;             /* commence par une majuscule */
} ui_kbd_cfg_t;
void ui_kbd_open(const ui_kbd_cfg_t *cfg, ui_kbd_cb_t cb, void *user);
bool ui_kbd_shown(void);
/* Wi-Fi (ui_wifi.c) : onglet des réglages, fenêtre du choix du réseau. `back_to_update` : la
 * fenêtre a été ouverte depuis celle de la mise à jour, et y revient en se fermant. */
void ui_wifi_build_tab(lv_obj_t *tab, int32_t row_w);
void ui_wifi_refresh_tab(void);
void ui_wifi_open(bool back_to_update);
bool ui_wifi_shown(void);
void ui_wifi_tick(void);
/* Page de configuration du poste, à l'adresse http://<ui_wf.ip>. À appeler à chaque rafraîchissement par ce
 * qui donne son adresse à l'écran : c'est ce qui la fait ouvrir par le modem, puis la garde ouverte. */
typedef enum {
    UI_PAGE_READY,          /* ouverte */
    UI_PAGE_COMING,         /* le Wi-Fi s'allume */
    UI_PAGE_UNREACHABLE,    /* le réseau ne répond pas */
    UI_PAGE_NO_WIFI,        /* aucun réseau réglé */
    UI_PAGE_OLD_MODULE, UI_PAGE_NO_MODULE,
} ui_page_t;
ui_page_t ui_wifi_page(void);

/* Adresse en QR code (ui_qr.c), sur un carré clair, caché tant qu'il n'y a pas d'adresse. `modules` : côté du
 * code, bord non compris ; 25 pour 26 caractères au plus, 29 pour 42. `px` : pixels par module. */
#define UI_QR_MODULES 25
#define UI_QR_MODULES_LONG 29
#define UI_QR_SIZE(modules, px) (((modules) + 4) * (px))
#define UI_QR_URL_MAX 48
lv_obj_t *ui_qr_create(lv_obj_t *parent, int32_t modules, int32_t px);
void ui_qr_set(lv_obj_t *qr, const char *url);     /* NULL : le cache */
/* Ce qui mène à une section de la page du poste, en haut d'une fenêtre (268 points) : deux étapes toujours les mêmes, la
 * troisième donnée, l'adresse et son QR code ; ou ce qui empêche la page de s'ouvrir. ui_visit_refresh() à chaque tour.
 * module_min : première version du module dont la page a cette section (NULL : toutes). */
typedef struct {
    lv_obj_t *steps, *url, *qr, *wifi;
    const char *section, *step3, *module_min;
} ui_visit_t;
void ui_visit_create(ui_visit_t *v, lv_obj_t *win, const char *section, const char *step3, const char *module_min);
void ui_visit_refresh(ui_visit_t *v);
/* Replay (scr_replay.c) : les listes, la recherche, les favoris, et les notifications de fin ou d'échec */
lv_obj_t *scr_replay_create(void);
lv_obj_t *scr_replay_show_create(void);
lv_obj_t *scr_replay_find_create(void);
lv_obj_t *scr_replay_favs_create(void);
void scr_replay_enter(void);
void scr_replay_show_enter(void);
void scr_replay_find_enter(void);
void scr_replay_favs_enter(void);
/* Recherche d'émissions par mots, sur la station du catalogue : ouvre le clavier, ou affiche
 * directement les émissions trouvées pour ces mots */
void ui_replay_search(void);
void ui_replay_find_show(const char *query);
void scr_replay_refresh(void);
void ui_replay_tick(void);
/* La station en cours a-t-elle un catalogue, et le modem est-il là pour l'interroger ? */
bool ui_replay_offered(void);
/* « aujourd'hui », « hier », « mardi 15 déc. » */
void ui_replay_day_text(char *buf, size_t n, uint32_t utc, bool with_time);
/* Radios en ligne (scr_web.c) : les favorites, et les stations de l'annuaire (recherche par nom, ou
 * les plus écoutées) */
lv_obj_t *scr_web_create(void);
lv_obj_t *scr_web_find_create(void);
void scr_web_enter(void);
void scr_web_find_enter(void);
void scr_web_refresh(void);
/* Affiche directement les stations trouvées pour ce nom, ou les plus écoutées */
void ui_web_find_show(const char *query);
void ui_web_top_show(void);
/* Range la station dans les favorites, ou l'en retire (un réveil qui la jouait passe à sa sonnerie) ;
 * dit ce qui a été fait, et retourne true si elle y est maintenant */
bool ui_web_fav_toggle(const webradio_t *st);
/* « FR · MP3 · 128 kbit/s » */
void ui_web_station_text(char *buf, size_t n, const webradio_t *st);
/* Le module est-il là, et sait-il écouter une radio en ligne ? Sinon, le dit par une notification */
bool ui_web_usable(void);
lv_obj_t *scr_scan_create(void);
void scr_scan_enter(void);
void scr_scan_refresh(void);

#endif
