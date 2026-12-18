/* Navigation, styles communs, popups et textes partagés par les écrans. */
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "clock.h"
#include "platform.h"
#include "src/themes/lv_theme_private.h"
#include "settings.h"
#include "stations.h"
#include "ui_priv.h"

#define MENU_TIMEOUT_STANDBY_MS 30000   /* retour à l'horloge depuis un menu en veille */
#define MENU_TIMEOUT_RADIO_MS 90000
#define MODAL_TIMEOUT_SCAN_MS 120000    /* recherche d'enceintes Bluetooth laissée ouverte */

radio_status_t ui_rs;

static lv_obj_t *screens[UI_SCR_COUNT];
static ui_scr_t current = UI_SCR_STANDBY, previous = UI_SCR_STANDBY;
static app_mode_t last_mode;
static uint32_t last_inactive;
static lv_obj_t *modal;

static lv_style_t st_btn, st_btn_pr, st_btn_chk, st_btn_dis;

const char *const ui_day_short[7] = { "dim.", "lun.", "mar.", "mer.", "jeu.", "ven.", "sam." };
const char *const ui_day_long[7] = {
    "dimanche", "lundi", "mardi", "mercredi", "jeudi", "vendredi", "samedi" };
const char *const ui_month_short[12] = {
    "janv.", "févr.", "mars", "avr.", "mai", "juin",
    "juil.", "août", "sept.", "oct.", "nov.", "déc." };
const char *const ui_month_long[12] = {
    "janvier", "février", "mars", "avril", "mai", "juin",
    "juillet", "août", "septembre", "octobre", "novembre", "décembre" };
const char *const ui_day_letter[7] = { "L", "M", "M", "J", "V", "S", "D" };

const char *ui_pty_name(uint8_t pty)
{
    static const char *const names[32] = {
        "", "Info", "Actualité", "Magazine", "Sport", "Éducation", "Fiction", "Culture",
        "Sciences", "Divers", "Pop", "Rock", "Variétés", "Classique léger", "Classique",
        "Autres musiques", "Météo", "Économie", "Jeunesse", "Société", "Religion",
        "Libre antenne", "Voyage", "Loisirs", "Jazz", "Country", "Musique nationale",
        "Rétro", "Folk", "Documentaire", "Test d'alarme", "Alarme",
    };
    return pty < 32 ? names[pty] : "";
}

const char *ui_state_text(radio_state_t st)
{
    switch (st) {
    case RADIO_OFF: return "Radio arrêtée";
    case RADIO_STARTING: return "Démarrage du récepteur…";
    case RADIO_TUNING: return "Recherche du multiplex…";
    case RADIO_PLAYING: return "En écoute";
    case RADIO_NO_SIGNAL: return "Pas de réception, nouvel essai…";
    case RADIO_SCANNING: return "Recherche des stations…";
    case RADIO_ERROR: return "Récepteur DAB absent";
    }
    return "";
}

void ui_next_alarm_text(char *buf, size_t n, bool with_icon)
{
    int64_t utc;
    int idx;
    buf[0] = 0;
    if (!app_next_alarm(&utc, &idx))
        return;
    struct tm t, now;
    clock_local(utc, &t);
    clock_now(&now);
    const char *icon = with_icon ? LV_SYMBOL_BELL "  " : "";
    if (utc - clock_utc() < 20 * 3600 || t.tm_yday == now.tm_yday)
        snprintf(buf, n, "%s%02d:%02d", icon, t.tm_hour, t.tm_min);
    else
        snprintf(buf, n, "%s%s %02d:%02d", icon, ui_day_short[t.tm_wday], t.tm_hour, t.tm_min);
}

/* --- Construction ------------------------------------------------------- */

static void init_styles(void)
{
    lv_style_init(&st_btn);
    lv_style_set_bg_color(&st_btn, UI_COL_BTN);
    lv_style_set_bg_opa(&st_btn, LV_OPA_COVER);
    lv_style_set_radius(&st_btn, 12);
    lv_style_set_text_color(&st_btn, UI_COL_TEXT);
    lv_style_set_shadow_width(&st_btn, 0);
    lv_style_set_border_width(&st_btn, 0);
    lv_style_set_pad_hor(&st_btn, 12);
    lv_style_set_pad_ver(&st_btn, 8);

    /* Appuyé : plus clair, liseré ambre et léger enfoncement, visible même d'un coup d'œil */
    lv_style_init(&st_btn_pr);
    lv_style_set_bg_color(&st_btn_pr, UI_COL_BTN_PR);
    lv_style_set_outline_color(&st_btn_pr, UI_COL_ACCENT);
    lv_style_set_outline_width(&st_btn_pr, 2);
    lv_style_set_outline_pad(&st_btn_pr, 0);
    lv_style_set_transform_width(&st_btn_pr, -3);
    lv_style_set_transform_height(&st_btn_pr, -3);

    lv_style_init(&st_btn_chk);
    lv_style_set_bg_color(&st_btn_chk, UI_COL_ACCENT);
    lv_style_set_text_color(&st_btn_chk, UI_COL_ON_ACC);

    lv_style_init(&st_btn_dis);
    lv_style_set_text_color(&st_btn_dis, UI_COL_FAINT);
    lv_style_set_bg_color(&st_btn_dis, UI_COL_PANEL);
}

lv_obj_t *ui_screen_create(void)
{
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, UI_COL_BG, 0);
    lv_obj_set_style_text_color(scr, UI_COL_TEXT, 0);
    lv_obj_set_style_text_font(scr, &ui_font_20, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    return scr;
}

lv_obj_t *ui_label(lv_obj_t *parent, const char *text, const lv_font_t *font, lv_color_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    if (font)
        lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    return l;
}

lv_obj_t *ui_panel(lv_obj_t *parent)
{
    lv_obj_t *p = lv_obj_create(parent);
    lv_obj_set_style_bg_color(p, UI_COL_PANEL, 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(p, 0, 0);
    lv_obj_set_style_radius(p, 14, 0);
    lv_obj_set_style_pad_all(p, 12, 0);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    return p;
}

lv_obj_t *ui_btn(lv_obj_t *parent, const char *text, const lv_font_t *font,
                 lv_event_cb_t cb, void *user_data)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_add_style(b, &st_btn, 0);
    lv_obj_add_style(b, &st_btn_pr, LV_STATE_PRESSED);
    lv_obj_add_style(b, &st_btn_dis, LV_STATE_DISABLED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    if (text) {
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, text);
        lv_obj_set_style_text_font(l, font ? font : &ui_font_20, 0);
        lv_obj_center(l);
    }
    if (cb)
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user_data);
    return b;
}

void ui_btn_set_checked_style(lv_obj_t *btn)
{
    lv_obj_add_style(btn, &st_btn_chk, LV_STATE_CHECKED);
}

void ui_style_slider(lv_obj_t *s)
{
    lv_obj_set_style_bg_color(s, UI_COL_LINE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s, UI_COL_ACCENT, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s, UI_COL_TEXT, LV_PART_KNOB);
    lv_obj_set_style_pad_all(s, 6, LV_PART_KNOB);
    lv_obj_set_style_shadow_width(s, 0, LV_PART_KNOB);
    lv_obj_set_ext_click_area(s, 16);
}

void ui_style_switch(lv_obj_t *sw)
{
    lv_obj_set_size(sw, 72, 40);
    lv_obj_set_style_bg_color(sw, UI_COL_LINE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(sw, UI_COL_ACCENT, LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(sw, UI_COL_TEXT, LV_PART_KNOB);
    lv_obj_set_ext_click_area(sw, 12);
}

void ui_style_roller(lv_obj_t *r, const lv_font_t *font)
{
    lv_obj_set_style_bg_color(r, UI_COL_PANEL, 0);
    lv_obj_set_style_border_width(r, 0, 0);
    lv_obj_set_style_text_color(r, UI_COL_DIM, 0);
    lv_obj_set_style_text_font(r, font, 0);
    lv_obj_set_style_bg_color(r, UI_COL_BTN_PR, LV_PART_SELECTED);
    lv_obj_set_style_text_color(r, UI_COL_ACCENT, LV_PART_SELECTED);
    lv_obj_set_style_text_font(r, font, LV_PART_SELECTED);
    lv_obj_set_style_radius(r, 12, 0);
}

void ui_style_dropdown(lv_obj_t *dd)
{
    lv_obj_set_style_bg_color(dd, UI_COL_BTN, 0);
    lv_obj_set_style_border_width(dd, 0, 0);
    lv_obj_set_style_radius(dd, 12, 0);
    lv_obj_set_style_text_color(dd, UI_COL_TEXT, 0);
    lv_obj_set_style_text_font(dd, &ui_font_20, 0);
    lv_obj_set_style_pad_ver(dd, 12, 0);
    lv_obj_t *list = lv_dropdown_get_list(dd);
    lv_obj_set_style_bg_color(list, UI_COL_BTN, 0);
    lv_obj_set_style_border_color(list, UI_COL_LINE, 0);
    lv_obj_set_style_text_color(list, UI_COL_TEXT, 0);
    lv_obj_set_style_text_font(list, &ui_font_20, 0);
    lv_obj_set_style_text_line_space(list, 18, 0);
    lv_obj_set_style_max_height(list, 330, 0);
    lv_obj_set_style_bg_color(list, UI_COL_ACCENT, LV_PART_SELECTED | LV_STATE_CHECKED);
    lv_obj_set_style_text_color(list, UI_COL_ON_ACC, LV_PART_SELECTED | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(list, UI_COL_BTN_PR, LV_PART_SELECTED | LV_STATE_PRESSED);
}

void ui_set_text(lv_obj_t *label, const char *text)
{
    if (strcmp(lv_label_get_text(label), text) != 0)
        lv_label_set_text(label, text);
}

/* Croix d'un menu : retour à l'écran parent (accueil pour un menu principal) */
static void close_menu_cb(lv_event_t *e)
{
    ui_scr_t to = (ui_scr_t)(uintptr_t)lv_event_get_user_data(e);
    if (to == UI_SCR_PREVIOUS)
        to = previous;
    if (to == UI_SCR_RADIO || to == UI_SCR_STANDBY || to == UI_SCR_RINGING)
        ui_home();
    else
        ui_show(to);
}

/* Croix rouge carrée, en haut à droite de parent */
static lv_obj_t *close_btn(lv_obj_t *parent, lv_event_cb_t cb, void *user_data)
{
    lv_obj_t *b = ui_btn(parent, LV_SYMBOL_CLOSE, &ui_font_28, cb, user_data);
    lv_obj_set_size(b, UI_CLOSE_W, 48);
    lv_obj_set_style_bg_color(b, UI_COL_RED, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0xA8322C), LV_STATE_PRESSED);
    lv_obj_set_style_text_color(b, lv_color_white(), 0);
    lv_obj_set_ext_click_area(b, 8);
    return b;
}

/* Bandeau commun aux menus et aux fenêtres : titre à gauche, croix rouge à droite */
static lv_obj_t *header_bar(lv_obj_t *parent, const char *title, lv_event_cb_t close_cb, void *ud)
{
    lv_obj_t *bar = lv_obj_create(parent);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, UI_W, UI_HEADER_H);
    lv_obj_set_style_bg_color(bar, UI_COL_PANEL, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *t = ui_label(bar, title, &ui_font_28, UI_COL_TEXT);
    lv_obj_set_width(t, UI_HEADER_RIGHT - UI_HEADER_TITLE_X);
    lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
    lv_obj_align(t, LV_ALIGN_LEFT_MID, UI_HEADER_TITLE_X, 0);

    lv_obj_t *b = close_btn(bar, close_cb, ud);
    lv_obj_align(b, LV_ALIGN_RIGHT_MID, -8, 0);
    return t;
}

lv_obj_t *ui_header(lv_obj_t *scr, const char *title, ui_scr_t back)
{
    lv_obj_t *t = header_bar(scr, title, close_menu_cb, (void *)(uintptr_t)back);
    ui_header_notif_width(t, UI_HEADER_RIGHT - UI_HEADER_TITLE_X);
    return t;
}

void ui_header_notif_width(lv_obj_t *title, int32_t max_w)
{
    ui_notif_slot(lv_obj_get_screen(title), lv_obj_get_parent(title), title,
                  LV_ALIGN_LEFT_MID, UI_HEADER_TITLE_X, 0, max_w);
}

static bool modal_user_close;

static void close_modal_cb(lv_event_t *e)
{
    (void)e;
    modal_user_close = true;
    ui_modal_close();
}

bool ui_modal_closed_by_user(void)
{
    return modal_user_close;
}

/* --- Fenêtre plein écran -------------------------------------------------- */

lv_obj_t *ui_modal_open(const char *title)
{
    ui_modal_close();
    modal_user_close = false;
    /* Couche supérieure : couvre l'écran en cours, quel qu'il soit, et absorbe ses touchers */
    modal = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(modal);
    lv_obj_set_size(modal, UI_W, UI_H);
    lv_obj_set_style_bg_color(modal, UI_COL_BG, 0);
    lv_obj_set_style_bg_opa(modal, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(modal, UI_COL_TEXT, 0);
    lv_obj_remove_flag(modal, LV_OBJ_FLAG_SCROLLABLE);
    header_bar(modal, title, close_modal_cb, NULL);

    lv_obj_t *content = lv_obj_create(modal);
    lv_obj_remove_style_all(content);
    lv_obj_set_size(content, UI_CONTENT_W, UI_CONTENT_H);
    lv_obj_set_pos(content, UI_PAD, UI_HEADER_H + UI_PAD);
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return content;
}

void ui_modal_close(void)
{
    if (modal) {
        lv_obj_delete_async(modal);
        modal = NULL;
    }
}

/* --- Notifications ------------------------------------------------------ */

/* Chaque écran réserve une place à ses notifications : elles remplacent l'heure (radio), le
 * titre (menus) ou s'insèrent entre l'heure et la date (veille), sans recouvrir l'écran. */
#define NOTIF_SHOW_MS 2800
#define NOTIF_FADE_MS 220
#define NOTIF_SLOTS 14

typedef struct {
    lv_obj_t *scr, *parent, *hide;
    lv_align_t align;
    int32_t x, y, max_w;
} notif_slot_t;

static notif_slot_t slots[NOTIF_SLOTS];
static lv_obj_t *notif, *notif_hidden;
static char notif_text[96];

void ui_notif_slot(lv_obj_t *scr, lv_obj_t *parent, lv_obj_t *hide, lv_align_t align,
                   int32_t x, int32_t y, int32_t max_w)
{
    for (int i = 0; i < NOTIF_SLOTS; i++) {
        if (slots[i].scr == scr || !slots[i].scr) {
            slots[i] = (notif_slot_t){ scr, parent, hide, align, x, y, max_w };
            return;
        }
    }
}

static void opa_anim_cb(void *obj, int32_t v)
{
    lv_obj_set_style_opa(obj, (lv_opa_t)v, 0);
}

static void fade_in(lv_obj_t *obj)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, obj);
    lv_anim_set_values(&a, LV_OPA_TRANSP, LV_OPA_COVER);
    lv_anim_set_exec_cb(&a, opa_anim_cb);
    lv_anim_set_duration(&a, NOTIF_FADE_MS);
    lv_anim_start(&a);
}

/* Retire la notification et rend sa place à ce qu'elle cachait */
static void notif_end(void)
{
    if (!notif)
        return;
    lv_obj_delete(notif);       /* supprime aussi son animation */
    notif = NULL;
    if (notif_hidden) {
        lv_obj_remove_flag(notif_hidden, LV_OBJ_FLAG_HIDDEN);
        fade_in(notif_hidden);
        notif_hidden = NULL;
    }
}

static void notif_done(lv_anim_t *a)
{
    (void)a;
    notif_end();
}

/* Apparition, affichage, disparition : une seule animation sur toute la durée */
static void notif_anim_cb(void *obj, int32_t t)
{
    int32_t opa = 255;
    if (t < NOTIF_FADE_MS)
        opa = t * 255 / NOTIF_FADE_MS;
    else if (t > NOTIF_SHOW_MS - NOTIF_FADE_MS)
        opa = (NOTIF_SHOW_MS - t) * 255 / NOTIF_FADE_MS;
    lv_obj_set_style_opa(obj, (lv_opa_t)LV_CLAMP(0, opa, 255), 0);
}

static void notif_show(void)
{
    const notif_slot_t *slot = NULL;
    for (int i = 0; i < NOTIF_SLOTS && slots[i].scr; i++)
        if (slots[i].scr == screens[current])
            slot = &slots[i];

    notif = lv_label_create(slot ? slot->parent : lv_layer_top());
    lv_label_set_text(notif, notif_text);
    lv_obj_set_style_text_color(notif, UI_COL_ON_ACC, 0);
    lv_obj_set_style_bg_color(notif, UI_COL_ACCENT, 0);
    lv_obj_set_style_bg_opa(notif, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(notif, 20, 0);
    lv_obj_set_style_pad_hor(notif, 18, 0);
    lv_obj_set_style_pad_ver(notif, 8, 0);
    const lv_font_t *font = &ui_font_20;
    if (slot) {
        /* Place étroite : police plus petite, puis texte tronqué */
        int32_t room = slot->max_w - 36;
        if (lv_text_get_width(notif_text, (uint32_t)strlen(notif_text), font, 0) > room)
            font = &ui_font_16;
        if (lv_text_get_width(notif_text, (uint32_t)strlen(notif_text), font, 0) > room) {
            lv_label_set_long_mode(notif, LV_LABEL_LONG_DOT);
            lv_obj_set_size(notif, slot->max_w, lv_font_get_line_height(font) + 16);
        }
        lv_obj_align(notif, slot->align, slot->x, slot->y);
        if (slot->hide) {
            lv_anim_delete(slot->hide, opa_anim_cb);
            lv_obj_set_style_opa(slot->hide, LV_OPA_COVER, 0);
            lv_obj_add_flag(slot->hide, LV_OBJ_FLAG_HIDDEN);
            notif_hidden = slot->hide;
        }
    } else {
        lv_obj_align(notif, LV_ALIGN_TOP_MID, 0, UI_PAD);
    }
    lv_obj_set_style_text_font(notif, font, 0);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, notif);
    lv_anim_set_values(&a, 0, NOTIF_SHOW_MS);
    lv_anim_set_exec_cb(&a, notif_anim_cb);
    lv_anim_set_duration(&a, NOTIF_SHOW_MS);
    lv_anim_set_completed_cb(&a, notif_done);
    lv_anim_start(&a);
    notif_anim_cb(notif, 0);
}

void ui_toast(const char *text)
{
    notif_end();
    snprintf(notif_text, sizeof notif_text, "%s", text);
    notif_show();
}

/* --- Popups communs ------------------------------------------------------ */

static uint16_t assign_sid;

static void assign_cb(lv_event_t *e)
{
    int n = (int)(uintptr_t)lv_event_get_user_data(e);
    settings_t *s = settings_get();
    for (int i = 0; i < PRESETS_MAX; i++)       /* une station n'occupe qu'une touche */
        if (s->presets[i] == assign_sid)
            s->presets[i] = 0;
    s->presets[n] = assign_sid;
    settings_save();
    ui_modal_close();
    const station_t *st = stations_find(assign_sid);
    char msg[64];
    snprintf(msg, sizeof(msg), "%s " LV_SYMBOL_RIGHT " présélection %d", st ? st->label : "?", n + 1);
    ui_toast(msg);
}

void ui_preset_assign_popup(uint16_t sid)
{
    const station_t *st = stations_find(sid);
    if (!st) {
        ui_toast("Aucune station en écoute");
        return;
    }
    assign_sid = sid;
    char title[64];
    snprintf(title, sizeof(title), "Mémoriser « %s »", st->label);
    lv_obj_t *c = ui_modal_open(title);
    settings_t *s = settings_get();
    /* 3 × 2 grandes touches : numéro, puis station actuelle */
    const int gap = 16, w = (UI_CONTENT_W - 2 * gap) / 3, h = (UI_CONTENT_H - gap) / 2;
    for (int i = 0; i < UI_PRESETS; i++) {
        const station_t *p = stations_find(s->presets[i]);
        lv_obj_t *b = ui_btn(c, NULL, NULL, assign_cb, (void *)(uintptr_t)i);
        lv_obj_set_size(b, w, h);
        lv_obj_set_pos(b, (i % 3) * (w + gap), (i / 3) * (h + gap));
        char num[4];
        snprintf(num, sizeof(num), "%d", i + 1);
        lv_obj_t *l = ui_label(b, num, &ui_font_36, UI_COL_ACCENT);
        lv_obj_align(l, LV_ALIGN_CENTER, 0, -30);
        l = ui_label(b, p ? p->label : "libre", &ui_font_20, p ? UI_COL_TEXT : UI_COL_FAINT);
        lv_obj_set_width(l, w - 24);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        lv_obj_align(l, LV_ALIGN_CENTER, 0, 30);
        if (p && p->sid == sid)
            lv_obj_set_style_border_width(b, 2, 0), lv_obj_set_style_border_color(b, UI_COL_ACCENT, 0);
    }
}

/* --- Navigation ---------------------------------------------------------- */

ui_scr_t ui_current(void)
{
    return current;
}

void ui_show(ui_scr_t scr)
{
    ui_modal_close();
    /* Le délai de retour des menus repart. Ce n'est pas pour autant une activité de l'utilisateur :
     * un toucher ou le joystick l'ont déjà signalée, et un changement d'écran automatique (retour à
     * l'horloge, réveil qui se prépare) ne doit ni relever l'éclairage ni annuler la veille. */
    lv_display_trigger_activity(NULL);
    last_inactive = 0;
    /* Une notification en cours suit l'écran affiché (« Réveil enregistré » après Enregistrer) */
    bool moved = notif && scr != current;
    if (moved)
        notif_end();
    if (scr != current)
        previous = current;
    current = scr;
    switch (scr) {
    case UI_SCR_STANDBY: scr_standby_enter(); break;
    case UI_SCR_STATIONS: scr_stations_enter(); break;
    case UI_SCR_ALARMS: scr_alarms_enter(); break;
    case UI_SCR_SETTINGS: scr_settings_enter(); break;
    case UI_SCR_SCAN: scr_scan_enter(); break;
    case UI_SCR_REPLAY: scr_replay_enter(); break;
    case UI_SCR_REPLAY_SHOW: scr_replay_show_enter(); break;
    default: break;
    }
    lv_screen_load(screens[scr]);
    if (moved)
        notif_show();
    ui_tick();
}

void ui_home(void)
{
    switch (app_mode()) {
    case APP_RADIO: ui_show(UI_SCR_RADIO); break;
    case APP_RINGING: ui_show(UI_SCR_RINGING); break;
    default: ui_show(UI_SCR_STANDBY); break;
    }
}

/* --- Comportement du toucher ---------------------------------------------- */

/* Thème appliqué à chaque objet créé, après le thème par défaut. LVGL donne à tous les objets
 * le drapeau PRESS_LOCK : un bouton reste « appuyé » même si le doigt glisse dehors, et le clic
 * part au relâchement. On le retire, sauf aux curseurs et rouleaux qu'on fait glisser : un
 * doigt qui quitte le bouton annule alors le clic. */
static lv_theme_t touch_theme;

static void touch_theme_apply(lv_theme_t *th, lv_obj_t *obj)
{
    (void)th;
    if (lv_obj_check_type(obj, &lv_slider_class) || lv_obj_check_type(obj, &lv_roller_class))
        return;
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_PRESS_LOCK);
}

/* Seuls les vrais boutons et commandes font un son : pas le fond d'un écran ou d'une fenêtre
 * (qui ferme la fenêtre ou fait apparaître les menus), ni un bouton grisé. */
static bool interactive(lv_obj_t *obj)
{
    if (!obj || lv_obj_has_state(obj, LV_STATE_DISABLED))
        return false;
    return lv_obj_check_type(obj, &lv_button_class) || lv_obj_check_type(obj, &lv_switch_class) ||
           lv_obj_check_type(obj, &lv_slider_class) || lv_obj_check_type(obj, &lv_dropdown_class) ||
           lv_obj_check_type(obj, &lv_dropdownlist_class) || lv_obj_check_type(obj, &lv_roller_class) ||
           lv_obj_has_flag(obj, UI_FLAG_CLICK_ZONE);
}

/* Son de touche dès l'appui (avant le relâchement) : retour immédiat */
static void indev_pressed_cb(lv_event_t *e)
{
    app_user_activity();    /* sans attendre ui_tick : l'appui peut suivre de peu une sonnerie */
    if (!settings_get()->key_click_off && interactive(lv_event_get_param(e)))
        platform_click();
}

void ui_init(void)
{
    lv_display_t *disp = lv_display_get_default();
    lv_theme_t *base = lv_theme_default_init(disp, UI_COL_ACCENT, UI_COL_GREEN, true, &ui_font_20);
    touch_theme = *base;
    lv_theme_set_parent(&touch_theme, base);
    lv_theme_set_apply_cb(&touch_theme, touch_theme_apply);
    lv_display_set_theme(disp, &touch_theme);
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i))
        if (lv_indev_get_type(i) == LV_INDEV_TYPE_POINTER)
            lv_indev_add_event_cb(i, indev_pressed_cb, LV_EVENT_PRESSED, NULL);
    init_styles();
    lv_obj_set_style_text_font(lv_layer_top(), &ui_font_20, 0);
    screens[UI_SCR_RADIO] = scr_radio_create();
    screens[UI_SCR_STANDBY] = scr_standby_create();
    screens[UI_SCR_RINGING] = scr_ringing_create();
    screens[UI_SCR_STATIONS] = scr_stations_create();
    screens[UI_SCR_ALARMS] = scr_alarms_create();
    screens[UI_SCR_ALARM_EDIT] = scr_alarm_edit_create();
    screens[UI_SCR_SETTINGS] = scr_settings_create();
    screens[UI_SCR_SCAN] = scr_scan_create();
    screens[UI_SCR_REPLAY] = scr_replay_create();
    screens[UI_SCR_REPLAY_SHOW] = scr_replay_show_create();
    radio_get_status(&ui_rs);
    last_mode = app_mode();
    ui_home();
}

void ui_tick(void)
{
    radio_get_status(&ui_rs);
    ui_bt_tick();
    ui_replay_tick();
    ui_maj_tick();
    ui_eq_tick();
    ui_bruit_tick();

    uint32_t inactive = lv_display_get_inactive_time(NULL);
    if (inactive < last_inactive)
        app_user_activity();
    last_inactive = inactive;

    app_mode_t mode = app_mode();
    if (mode != last_mode) {
        last_mode = mode;
        ui_home();
        return;
    }
    /* Fin d'une recherche de stations, que son écran soit encore affiché ou non : l'écoute reprend,
     * ou le récepteur est éteint si le poste est en veille */
    static radio_state_t prev_state;
    if (prev_state == RADIO_SCANNING && ui_rs.state != RADIO_SCANNING) {
        if (mode == APP_RADIO)
            app_radio_on();
        else if (mode == APP_STANDBY)
            radio_stop();
    }
    prev_state = ui_rs.state;

    uint32_t limit = mode == APP_STANDBY ? MENU_TIMEOUT_STANDBY_MS : MENU_TIMEOUT_RADIO_MS;
    /* Une fenêtre laissée ouverte se referme comme un menu. Sauf la mise à jour, qui a son propre
     * délai ; la recherche d'enceintes attend plus longtemps, l'appareil met du temps à paraître, et
     * la recherche du bruit de fond aussi, on y écoute sans toucher. Tant qu'une de ces deux-là est
     * ouverte, le menu qui est dessous ne revient pas à l'accueil : il la refermerait avant l'heure. */
    bool slow_modal = modal && (ui_bt_scan_shown() || ui_bruit_shown());
    if (modal && !ui_maj_shown() && inactive > (slow_modal ? MODAL_TIMEOUT_SCAN_MS : limit))
        ui_modal_close();
    bool menu = current != UI_SCR_RADIO && current != UI_SCR_STANDBY && current != UI_SCR_RINGING;
    bool scanning = current == UI_SCR_SCAN && (ui_rs.state == RADIO_SCANNING || ui_rs.state == RADIO_STARTING);
    if (menu && !scanning && !ui_maj_shown() && !slow_modal && inactive > limit) {
        ui_home();
        return;
    }
    /* En veille, la carte ne s'endort que sur l'horloge nue : un menu, une fenêtre ou une
     * notification restent à l'écran et vivants (recherche Bluetooth, par exemple) jusqu'à leur
     * retour à l'horloge. */
    if (mode == APP_STANDBY && (current != UI_SCR_STANDBY || modal || notif))
        app_hold_low_power();

    ui_timer_tick();

    switch (current) {
    case UI_SCR_RADIO: scr_radio_refresh(); break;
    case UI_SCR_STANDBY: scr_standby_refresh(); break;
    case UI_SCR_RINGING: scr_ringing_refresh(); break;
    case UI_SCR_STATIONS: scr_stations_refresh(); break;
    case UI_SCR_SETTINGS: scr_settings_refresh(); break;
    case UI_SCR_SCAN: scr_scan_refresh(); break;
    case UI_SCR_REPLAY:
    case UI_SCR_REPLAY_SHOW: scr_replay_refresh(); break;
    default: break;
    }
}

void ui_key(int key)
{
    app_user_activity();
    lv_display_trigger_activity(NULL);
    if (app_timer_ringing()) {
        app_timer_dismiss();
        return;
    }
    app_mode_t mode = app_mode();
    if (mode == APP_RINGING) {
        app_snooze();
        return;
    }
    if (mode != APP_RADIO)
        return;
    switch (key) {
    case UI_KEY_UP: app_volume_step(5); break;
    case UI_KEY_DOWN: app_volume_step(-5); break;
    case UI_KEY_LEFT:
    case UI_KEY_RIGHT: {
        /* pendant un replay, le joystick recule ou avance de 30 s */
        bool fwd = key == UI_KEY_RIGHT;
        if (replay_active())
            replay_seek(fwd ? ui_rp.pos_s + 30 : ui_rp.pos_s > 30 ? ui_rp.pos_s - 30 : 0);
        else
            app_preset_step(fwd ? 1 : -1);
        break;
    }
    case UI_KEY_ENTER:
        if (replay_active())
            replay_pause(ui_rp.state != REPLAY_PAUSED);
        else if (ui_rs.paused)
            radio_resume();
        else
            radio_pause();
        break;
    }
}

bool ui_show_by_name(const char *name)
{
    static const struct { const char *name; ui_scr_t scr; int tab; } map[] = {
        { "radio", UI_SCR_RADIO, -1 }, { "standby", UI_SCR_STANDBY, -1 },
        { "ringing", UI_SCR_RINGING, -1 }, { "stations", UI_SCR_STATIONS, -1 },
        { "alarms", UI_SCR_ALARMS, -1 }, { "alarm_edit", UI_SCR_ALARM_EDIT, -1 },
        { "settings", UI_SCR_SETTINGS, 0 }, { "settings_display", UI_SCR_SETTINGS, 1 },
        { "settings_sound", UI_SCR_SETTINGS, 2 }, { "settings_stations", UI_SCR_SETTINGS, 3 },
        { "settings_bt", UI_SCR_SETTINGS, 4 }, { "settings_info", UI_SCR_SETTINGS, 5 },
        { "scan", UI_SCR_SCAN, -1 }, { "replay", UI_SCR_REPLAY, -1 },
    };
    if (!strcmp(name, "presets")) {
        ui_show(UI_SCR_RADIO);
        ui_preset_assign_popup(ui_rs.sid);
        return true;
    }
    if (!strcmp(name, "timer")) {
        ui_show(UI_SCR_RADIO);
        ui_timer_popup();
        return true;
    }
    if (!strcmp(name, "bt_scan")) {        /* recherche d'enceintes Bluetooth */
        ui_show(UI_SCR_SETTINGS);
        scr_settings_tab(4);
        ui_bt_scan_open();
        return true;
    }
    if (!strcmp(name, "bruit")) {          /* recherche du bruit de fond */
        ui_show(UI_SCR_SETTINGS);
        scr_settings_tab(5);
        ui_bruit_open();
        return true;
    }
    if (!strcmp(name, "eq")) {             /* égaliseur */
        ui_show(UI_SCR_SETTINGS);
        scr_settings_tab(2);
        ui_eq_open();
        return true;
    }
    if (!strcmp(name, "maj")) {            /* mise à jour sans fil */
        ui_show(UI_SCR_SETTINGS);
        scr_settings_tab(5);
        ui_maj_open();
        return true;
    }
    if (!strcmp(name, "timer_done")) {     /* le minuteur sonne dans une seconde */
        ui_home();
        app_timer_start(1);
        return true;
    }
    for (unsigned i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
        if (strcmp(map[i].name, name))
            continue;
        if (map[i].scr == UI_SCR_ALARM_EDIT) {
            scr_alarm_edit_open(0);
            return true;
        }
        ui_show(map[i].scr);
        if (map[i].tab >= 0)
            scr_settings_tab(map[i].tab);
        return true;
    }
    return false;
}
