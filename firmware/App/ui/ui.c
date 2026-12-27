/* Navigation, styles communs, popups et textes partagés par les écrans. */
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "clock.h"
#include "platform.h"
#include "settings.h"
#include "sons.h"
#include "stations.h"
#include "telctl.h"
#include "ui_priv.h"

#define MENU_TIMEOUT_STANDBY_MS 30000   /* retour à l'horloge depuis un menu en veille */
#define MENU_TIMEOUT_RADIO_MS 90000
#define MODAL_TIMEOUT_SCAN_MS 120000    /* recherche d'enceintes Bluetooth laissée ouverte */

radio_status_t ui_rs;

static lv_obj_t *screens[UI_SCR_COUNT];
static ui_scr_t current = UI_SCR_STANDBY, previous = UI_SCR_STANDBY;
static app_mode_t last_mode;        /* la vue affichée (app_view_mode) */
static app_mode_t last_real;        /* le mode du poste, qui peut changer puis revenir sans que la vue bouge */
static bool home_due;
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
    case RADIO_ERROR: return "Récepteur absent : débranchez le poste 10 s";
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
    /* LVGL verrouille l'appui sur tous les objets sauf les écrans : sans cela, un doigt posé dans le
     * vide puis glissé sur un bouton le déclencherait */
    lv_obj_add_flag(scr, LV_OBJ_FLAG_PRESS_LOCK);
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

void ui_ring_options(char *buf, size_t size)
{
    enum { SHOWN = 18 };            /* caractères d'un nom de fichier laissés dans la liste */
    size_t len = 0;
    buf[0] = 0;
    for (int i = 0; i < ring_count() && len + 1 < size; i++) {
        uint8_t id = ring_id_at(i);
        const char *name = ring_name(id);
        if (i)
            buf[len++] = '\n';
        if (id < SON_TONE_BASE) {
            len += (size_t)snprintf(buf + len, size - len, "%s", name);
        } else {
            /* coupé entre deux caractères, jamais au milieu d'un caractère accentué */
            size_t cut = 0;
            int chars = 0;
            while (name[cut] && chars < SHOWN) {
                cut++;
                while (((unsigned char)name[cut] & 0xC0) == 0x80)
                    cut++;
                chars++;
            }
            len += (size_t)snprintf(buf + len, size - len, LV_SYMBOL_AUDIO " %.*s%s", (int)cut, name, name[cut] ? "…" : "");
        }
        if (len >= size)
            len = size - 1;
    }
    buf[len] = 0;
}

static bool local_color_is(lv_obj_t *obj, lv_style_prop_t prop, lv_color_t color)
{
    lv_style_value_t v;
    return lv_obj_get_local_style_prop(obj, prop, &v, 0) == LV_STYLE_RES_FOUND && lv_color_eq(v.color, color);
}

void ui_set_text_color(lv_obj_t *obj, lv_color_t color)
{
    if (!local_color_is(obj, LV_STYLE_TEXT_COLOR, color))
        lv_obj_set_style_text_color(obj, color, 0);
}

void ui_set_bg_color(lv_obj_t *obj, lv_color_t color)
{
    if (!local_color_is(obj, LV_STYLE_BG_COLOR, color))
        lv_obj_set_style_bg_color(obj, color, 0);
}

void ui_set_border_width(lv_obj_t *obj, int32_t width)
{
    lv_style_value_t v;
    if (lv_obj_get_local_style_prop(obj, LV_STYLE_BORDER_WIDTH, &v, 0) != LV_STYLE_RES_FOUND || v.num != width)
        lv_obj_set_style_border_width(obj, width, 0);
}

void ui_set_hidden(lv_obj_t *obj, bool hidden)
{
    if (hidden == lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN))
        return;
    if (hidden)
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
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
    if (current == UI_SCR_RADIO)
        ui_volume_refresh();    /* le niveau du volume, s'il est affiché, lui cède la place tout de suite */
}

bool ui_toast_active(void)
{
    return notif != NULL;
}

bool ui_toast_end(void)
{
    bool was = notif != NULL;
    notif_end();
    return was;
}

void ui_toast_again(void)
{
    if (!notif && notif_text[0])
        notif_show();
}

/* --- Popups communs ------------------------------------------------------ */

/* Ce qu'on mémorise : une station DAB+ (assign_sid), ou une radio en ligne (assign_sid nul) */
static uint16_t assign_sid;
static webradio_t assign_web;

static void assign_cb(lv_event_t *e)
{
    int n = (int)(uintptr_t)lv_event_get_user_data(e);
    char msg[96];
    if (assign_sid) {
        app_preset_store_station(n, assign_sid);
        const station_t *st = stations_find(assign_sid);
        snprintf(msg, sizeof(msg), "%s " LV_SYMBOL_RIGHT " présélection %d", st ? st->label : "?", n + 1);
    } else {
        app_preset_store_web(n, &assign_web);
        snprintf(msg, sizeof(msg), "%s " LV_SYMBOL_RIGHT " présélection %d", assign_web.name, n + 1);
    }
    ui_modal_close();
    ui_toast(msg);
}

/* `held_by` : la touche qui garde déjà cette station, -1 si aucune */
static void assign_open(const char *name, int held_by)
{
    char title[96];
    snprintf(title, sizeof(title), "Mémoriser « %s »", name);
    lv_obj_t *c = ui_modal_open(title);
    /* 3 × 2 grandes touches : numéro, puis station actuelle, DAB+ ou en ligne */
    const int gap = 16, w = (UI_CONTENT_W - 2 * gap) / 3, h = (UI_CONTENT_H - gap) / 2;
    for (int i = 0; i < UI_PRESETS; i++) {
        char held[WEBRADIO_NAME_MAX];
        bool used = app_preset_get(i, held, sizeof held) != APP_PRESET_EMPTY;
        lv_obj_t *b = ui_btn(c, NULL, NULL, assign_cb, (void *)(uintptr_t)i);
        lv_obj_set_size(b, w, h);
        lv_obj_set_pos(b, (i % 3) * (w + gap), (i / 3) * (h + gap));
        char num[4];
        snprintf(num, sizeof(num), "%d", i + 1);
        lv_obj_t *l = ui_label(b, num, &ui_font_36, UI_COL_ACCENT);
        lv_obj_align(l, LV_ALIGN_CENTER, 0, -30);
        l = ui_label(b, used ? held : "libre", &ui_font_20, used ? UI_COL_TEXT : UI_COL_FAINT);
        lv_obj_set_width(l, w - 24);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        lv_obj_align(l, LV_ALIGN_CENTER, 0, 30);
        if (i == held_by)
            lv_obj_set_style_border_width(b, 2, 0), lv_obj_set_style_border_color(b, UI_COL_ACCENT, 0);
    }
}

void ui_preset_assign_popup(uint16_t sid)
{
    const station_t *st = stations_find(sid);
    if (!st) {
        ui_toast("Aucune station en écoute");
        return;
    }
    assign_sid = sid;
    int held_by = -1;
    for (int i = 0; i < UI_PRESETS; i++)
        if (settings_get()->presets[i] == sid && app_preset_get(i, NULL, 0) == APP_PRESET_DAB)
            held_by = i;
    assign_open(st->label, held_by);
}

void ui_preset_assign_web_popup(const webradio_t *st)
{
    if (!st->url[0] || !st->name[0])
        return;
    assign_sid = 0;
    assign_web = *st;
    assign_open(st->name, webradio_preset_find(st->url));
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
    case UI_SCR_REPLAY_FIND: scr_replay_find_enter(); break;
    case UI_SCR_REPLAY_FAVS: scr_replay_favs_enter(); break;
    case UI_SCR_WEB: scr_web_enter(); break;
    case UI_SCR_WEB_FIND: scr_web_find_enter(); break;
    default: break;
    }
    lv_screen_load(screens[scr]);
    if (moved)
        notif_show();
    ui_tick();
}

void ui_home(void)
{
    /* (la vue : en retard sur le mode quand on allume ou qu'on éteint, le temps du passage par le noir) */
    switch (app_view_mode()) {
    case APP_RADIO: ui_show(UI_SCR_RADIO); break;
    case APP_RINGING: ui_show(UI_SCR_RINGING); break;
    default: ui_show(UI_SCR_STANDBY); break;
    }
}

/* --- Comportement du toucher ---------------------------------------------- */

/* Un doigt qui quitte le bouton annule l'appui, même s'il y revient.
 *
 * LVGL donne à chaque objet le drapeau PRESS_LOCK : le bouton garde l'appui où que le doigt glisse,
 * et le clic part au relâchement. Retirer ce drapeau ne convient pas : LVGL donnerait alors l'appui
 * au bouton voisin sur lequel le doigt arrive, et le déclencherait. On garde donc le verrou, et c'est
 * ici que l'appui est annulé : l'objet reçoit PRESS_LOST (il s'éteint), puis plus rien de cet appui,
 * ni appui long ni clic. Un défilement peut toujours commencer.
 *
 * La marge laisse au doigt de quoi trembler au bord d'une petite touche (2,5 mm sur cette dalle).
 * Un interrupteur se fait aussi glisser du doigt : il en a davantage en largeur. Les curseurs, les
 * molettes et le disque des effets (UI_FLAG_DRAG) suivent le doigt où qu'il aille. */
#define LEAVE_MARGIN 24
#define LEAVE_MARGIN_SWITCH 90

static lv_obj_t *pressed;       /* objet de l'appui en cours (comparé, jamais suivi) */
static bool press_left;         /* le doigt l'a quitté : l'appui est annulé */

static bool finger_outside(const lv_obj_t *obj, const lv_indev_t *indev)
{
    if (lv_obj_check_type(obj, &lv_slider_class) || lv_obj_check_type(obj, &lv_roller_class) ||
        lv_obj_has_flag(obj, UI_FLAG_DRAG))
        return false;
    lv_area_t a;
    lv_point_t p;
    lv_obj_get_click_area(obj, &a);
    lv_area_increase(&a, lv_obj_check_type(obj, &lv_switch_class) ? LEAVE_MARGIN_SWITCH : LEAVE_MARGIN, LEAVE_MARGIN);
    lv_indev_get_point(indev, &p);
    return p.x < a.x1 || p.x > a.x2 || p.y < a.y1 || p.y > a.y2;
}

/* Le doigt a-t-il quitté l'objet appuyé ? Si oui pour la première fois, l'appui est annulé */
static bool press_check(lv_obj_t *obj, lv_indev_t *indev)
{
    if (!obj || !indev || obj != pressed)
        return false;
    if (press_left || lv_indev_get_scroll_obj(indev) || !finger_outside(obj, indev))
        return press_left;
    press_left = true;
    /* la liste d'un menu déroulant n'oublie l'option appuyée que si un défilement commence */
    if (lv_obj_check_type(obj, &lv_dropdownlist_class)) {
        lv_obj_send_event(obj, LV_EVENT_SCROLL_BEGIN, NULL);
        lv_obj_send_event(obj, LV_EVENT_SCROLL_END, NULL);
    }
    lv_obj_send_event(obj, LV_EVENT_PRESS_LOST, indev);
    return true;
}

static void pressing_cb(lv_event_t *e)
{
    press_check(lv_event_get_current_target(e), lv_event_get_indev(e));
}

/* LVGL n'annonce PRESSING qu'à l'objet appuyé, pas au toucher : on s'y abonne au premier appui */
static void press_watch(lv_obj_t *obj)
{
    pressed = obj;
    press_left = false;
    for (uint32_t i = 0; i < lv_obj_get_event_count(obj); i++)
        if (lv_event_dsc_get_cb(lv_obj_get_event_dsc(obj, i)) == pressing_cb)
            return;
    lv_obj_add_event_cb(obj, pressing_cb, LV_EVENT_PRESSING, NULL);
}

/* Relâchement et clic : arrêtés ici si l'appui est annulé, l'objet n'en saura rien */
static void indev_end_cb(lv_event_t *e)
{
    lv_indev_t *indev = lv_event_get_target(e);
    if (press_check(lv_event_get_param(e), indev))
        lv_indev_stop_processing(indev);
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

/* L'appui sur cet objet peut-il n'être que le début d'un défilement ? Oui dans une liste qui
 * déborde (rangée, ou la liste même d'un menu déroulant) : la même recherche que LVGL
 * (lv_indev_find_scroll_obj), qui remonte les parents tant que le défilement leur est transmis.
 * Oui aussi sur une molette, qu'on fait tourner du doigt. */
static bool may_scroll(lv_obj_t *obj)
{
    if (lv_obj_check_type(obj, &lv_roller_class))
        return true;
    for (; obj; obj = lv_obj_get_parent(obj)) {
        if (lv_obj_has_flag(obj, LV_OBJ_FLAG_SCROLLABLE)) {
            lv_dir_t dir = lv_obj_get_scroll_dir(obj);
            if ((dir & LV_DIR_VER) && (lv_obj_get_scroll_top(obj) > 0 || lv_obj_get_scroll_bottom(obj) > 0))
                return true;
            if ((dir & LV_DIR_HOR) && (lv_obj_get_scroll_left(obj) > 0 || lv_obj_get_scroll_right(obj) > 0))
                return true;
        }
        if (!lv_obj_has_flag(obj, LV_OBJ_FLAG_SCROLL_CHAIN_HOR) && !lv_obj_has_flag(obj, LV_OBJ_FLAG_SCROLL_CHAIN_VER))
            break;
    }
    return false;
}

/* Son de touche. Sur un bouton, dès l'appui (avant le relâchement) : retour immédiat. Dans une
 * liste qui défile ou sur une molette, l'appui ne dit pas encore si l'on choisit ou si l'on fait
 * défiler : le son attend le relâchement, et ne vient que si l'on n'a pas fait défiler. */
#define CLICK_MOVE_MAX 10       /* pixels : au-delà, le doigt a fait tourner la molette */
static lv_obj_t *click_wait;    /* objet appuyé dont le son attend, sinon NULL */
static lv_point_t click_at;

static void indev_pressed_cb(lv_event_t *e)
{
    app_user_activity();    /* sans attendre ui_tick : l'appui peut suivre de peu une sonnerie */
    lv_obj_t *obj = lv_event_get_param(e);
    press_watch(obj);
    click_wait = NULL;
    if (settings_get()->key_click_off || !interactive(obj))
        return;
    if (!may_scroll(obj)) {
        platform_click();
        return;
    }
    click_wait = obj;
    lv_indev_get_point(lv_event_get_target(e), &click_at);
}

/* Appui long sur un objet qui y réagit (UI_FLAG_LONG_ACTION) : c'est son action, le son vient là */
static void indev_long_pressed_cb(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_param(e);
    if (press_check(obj, lv_event_get_target(e))) {
        lv_indev_stop_processing(lv_event_get_target(e));
        return;
    }
    if (obj && obj == click_wait && lv_obj_has_flag(obj, UI_FLAG_LONG_ACTION)) {
        click_wait = NULL;
        platform_click();
    }
}

/* LVGL n'annonce un clic que si l'appui n'a pas fait défiler de liste : dans une liste, ce clic est
 * donc un choix, même si le doigt a un peu dérivé de côté. Une molette, elle, suit le doigt sans
 * passer par ce défilement : pour elle seule, on mesure le chemin parcouru. */
static void indev_clicked_cb(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_param(e);
    if (press_check(obj, lv_event_get_target(e))) {
        lv_indev_stop_processing(lv_event_get_target(e));
        click_wait = NULL;
        return;
    }
    if (obj && obj == click_wait) {
        bool still = true;
        if (lv_obj_check_type(obj, &lv_roller_class)) {
            lv_point_t p;
            lv_indev_get_point(lv_event_get_target(e), &p);
            still = LV_ABS(p.x - click_at.x) < CLICK_MOVE_MAX && LV_ABS(p.y - click_at.y) < CLICK_MOVE_MAX;
        }
        if (still)
            platform_click();
    }
    click_wait = NULL;
}

void ui_init(void)
{
    lv_display_t *disp = lv_display_get_default();
    lv_display_set_theme(disp, lv_theme_default_init(disp, UI_COL_ACCENT, UI_COL_GREEN, true, &ui_font_20));
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i))
        if (lv_indev_get_type(i) == LV_INDEV_TYPE_POINTER) {
            lv_indev_add_event_cb(i, indev_pressed_cb, LV_EVENT_PRESSED, NULL);
            lv_indev_add_event_cb(i, indev_long_pressed_cb, LV_EVENT_LONG_PRESSED, NULL);
            lv_indev_add_event_cb(i, indev_end_cb, LV_EVENT_RELEASED, NULL);
            lv_indev_add_event_cb(i, indev_end_cb, LV_EVENT_SHORT_CLICKED, NULL);
            lv_indev_add_event_cb(i, indev_clicked_cb, LV_EVENT_CLICKED, NULL);
        }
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
    screens[UI_SCR_REPLAY_FIND] = scr_replay_find_create();
    screens[UI_SCR_REPLAY_FAVS] = scr_replay_favs_create();
    screens[UI_SCR_WEB] = scr_web_create();
    screens[UI_SCR_WEB_FIND] = scr_web_find_create();
    radio_get_status(&ui_rs);
    last_mode = app_view_mode();
    last_real = app_mode();
    ui_home();
}

void ui_tick(void)
{
    radio_get_status(&ui_rs);
    ui_bt_tick();
    ui_replay_tick();
    ui_wifi_tick();
    ui_maj_tick();
    ui_github_tick();
    ui_bug_tick();
    ui_eq_tick();
    ui_duo_tick();
    ui_bruit_tick();
    ui_fx_tick();
    telctl_poll();              /* la télécommande de la page : ses ordres valent un geste, ils se font d'ici */

    uint32_t inactive = lv_display_get_inactive_time(NULL);
    if (inactive < last_inactive)
        app_user_activity();
    last_inactive = inactive;

    /* L'écran suit la vue, en retard sur le mode le temps du passage par le noir. Si le mode a changé puis
     * est revenu pendant ce temps (allumé puis éteint aussitôt), la vue n'a pas bougé, mais on revient quand
     * même à l'accueil : un menu resté ouvert agirait sur un écran qui s'éteint. */
    app_mode_t mode = app_mode(), view = app_view_mode();
    if (mode != last_real) {
        last_real = mode;
        home_due = true;
    }
    if (view != last_mode || (home_due && view == mode)) {
        last_mode = view;
        home_due = false;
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
     * la recherche du bruit de fond aussi, on y écoute sans toucher ; de même le choix du réseau
     * Wi-Fi et le clavier, où l'on va chercher un mot de passe avant de le taper. Tant qu'une de ces deux-là est
     * ouverte, le menu qui est dessous ne revient pas à l'accueil : il la refermerait avant l'heure. */
    bool slow_modal = modal && (ui_bt_scan_shown() || ui_bruit_shown() || ui_wifi_shown() || ui_kbd_shown());
    bool updating = ui_maj_shown() || ui_github_busy() || ui_bug_busy();
    if (modal && !updating && inactive > (slow_modal ? MODAL_TIMEOUT_SCAN_MS : limit))
        ui_modal_close();
    bool menu = current != UI_SCR_RADIO && current != UI_SCR_STANDBY && current != UI_SCR_RINGING;
    bool scanning = current == UI_SCR_SCAN && (ui_rs.state == RADIO_SCANNING || ui_rs.state == RADIO_STARTING);
    if (menu && !scanning && !updating && !slow_modal && inactive > limit) {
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
    case UI_SCR_REPLAY_SHOW:
    case UI_SCR_REPLAY_FIND: scr_replay_refresh(); break;
    case UI_SCR_WEB:
    case UI_SCR_WEB_FIND: scr_web_refresh(); break;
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
    case UI_KEY_UP:
    case UI_KEY_DOWN: {
        int delta = key == UI_KEY_UP ? 5 : -5;
        bool moved = app_volume_step(delta);
        if (current == UI_SCR_RADIO && !modal)
            ui_volume_notify(delta, moved);     /* le niveau s'affiche, comme sous la molette */
        break;
    }
    case UI_KEY_LEFT:
    case UI_KEY_RIGHT: {
        /* pendant un replay, le joystick recule ou avance du même pas que les touches ; une radio en
         * ligne, elle, se commande comme le DAB+ : il passe d'une présélection à l'autre */
        bool fwd = key == UI_KEY_RIGHT;
        if (replay_active() && !ui_rp.live)
            replay_seek(fwd ? ui_rp.pos_s + UI_JUMP_S : ui_rp.pos_s > UI_JUMP_S ? ui_rp.pos_s - UI_JUMP_S : 0);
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
        { "settings_bt", UI_SCR_SETTINGS, UI_TAB_BT }, { "settings_info", UI_SCR_SETTINGS, UI_TAB_INFO },
        { "settings_wifi", UI_SCR_SETTINGS, UI_TAB_WIFI },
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
        scr_settings_tab(UI_TAB_INFO);
        ui_bruit_open();
        return true;
    }
    if (!strcmp(name, "eq")) {             /* égaliseur */
        ui_show(UI_SCR_SETTINGS);
        scr_settings_tab(2);
        ui_eq_open();
        return true;
    }
    if (!strcmp(name, "duo")) {            /* poste et enceinte ensemble */
        ui_show(UI_SCR_SETTINGS);
        scr_settings_tab(UI_TAB_BT);
        ui_duo_open();
        return true;
    }
    if (!strcmp(name, "fx")) {             /* effets sur la radio */
        ui_show(UI_SCR_RADIO);
        ui_fx_open();
        return true;
    }
    if (!strcmp(name, "github")) {         /* mises à jour par GitHub */
        ui_show(UI_SCR_SETTINGS);
        scr_settings_tab(UI_TAB_INFO);
        ui_github_open();
        return true;
    }
    if (!strcmp(name, "bug")) {            /* déclarer un bug : le clavier, ou la fenêtre de suivi */
        ui_show(UI_SCR_SETTINGS);
        scr_settings_tab(UI_TAB_INFO);
        ui_bug_start();
        return true;
    }
    if (!strcmp(name, "maj")) {            /* mise à jour sans fil */
        ui_show(UI_SCR_SETTINGS);
        scr_settings_tab(UI_TAB_INFO);
        ui_maj_open();
        return true;
    }
    if (!strcmp(name, "wifi")) {           /* choix du réseau Wi-Fi */
        ui_show(UI_SCR_SETTINGS);
        scr_settings_tab(UI_TAB_WIFI);
        ui_wifi_open(false);
        return true;
    }
    if (!strcmp(name, "clavier")) {        /* clavier tactile : mot de passe du Wi-Fi */
        ui_show(UI_SCR_SETTINGS);
        scr_settings_tab(UI_TAB_WIFI);
        ui_kbd_open(&(ui_kbd_cfg_t){.title = "Mot de passe de « Livebox-7A3C »", .password = true, .min_len = 8,
                                    .max_len = 64, .initial = "Tuner-1975",
                                    .hint = "Majuscules, minuscules et signes comptent. 8 caractères au moins."},
                    NULL, NULL);
        return true;
    }
    if (!strcmp(name, "replay_find")) {    /* recherche d'émissions par mots */
        ui_show(UI_SCR_REPLAY);
        ui_replay_find_show("histoire");
        return true;
    }
    if (!strcmp(name, "web")) {            /* radios en ligne favorites */
        ui_show(UI_SCR_STATIONS);
        ui_show(UI_SCR_WEB);
        return true;
    }
    if (!strcmp(name, "web_find") || !strcmp(name, "web_top")) {   /* stations de l'annuaire */
        ui_show(UI_SCR_STATIONS);
        ui_show(UI_SCR_WEB);
        if (name[4] == 't')
            ui_web_top_show();
        else
            ui_web_find_show("fip");
        return true;
    }
    if (!strcmp(name, "replay_favs")) {    /* émissions favorites */
        ui_show(UI_SCR_REPLAY);
        ui_show(UI_SCR_REPLAY_FAVS);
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
