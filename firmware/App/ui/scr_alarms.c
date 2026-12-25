/* Réveils : vue d'ensemble des 4 réveils et écran de modification. */
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "settings.h"
#include "sons.h"
#include "stations.h"
#include "tones.h"
#include "ui_priv.h"

/* --- Vue d'ensemble ------------------------------------------------------ */

static struct {
    lv_obj_t *card, *time, *sw, *days[7], *src;
} cards[ALARMS_MAX];

static void card_cb(lv_event_t *e)
{
    scr_alarm_edit_open((int)(uintptr_t)lv_event_get_user_data(e));
}

static void switch_cb(lv_event_t *e)
{
    int i = (int)(uintptr_t)lv_event_get_user_data(e);
    settings_get()->alarms[i].on = lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED);
    settings_save();
    scr_alarms_enter();
}

static void source_text(const alarm_t *a, char *buf, size_t n)
{
    static webradio_t web;      /* hors de la pile */
    const station_t *st = a->sid && a->source == ALARM_SRC_STATION ? stations_find(a->sid) : NULL;
    const char *src = a->source == ALARM_SRC_TONE ? ring_name(a->tone) : st ? st->label : "Dernière station";
    /* sa radio en ligne ; retirée des favorites entre-temps, le réveil sonne */
    bool online = a->source == ALARM_SRC_WEB && webradio_fav_find(a->sid, &web);
    if (a->source == ALARM_SRC_WEB)
        src = online ? web.name : ring_name(a->tone);
    snprintf(buf, n, "%s%s  ·  vol. %d  ·  montée %d s", online ? LV_SYMBOL_WIFI " " : "", src, a->volume, a->fade_s);
}

lv_obj_t *scr_alarms_create(void)
{
    lv_obj_t *scr = ui_screen_create();
    ui_header(scr, "Réveils", UI_SCR_RADIO);
    const int w = (UI_W - 3 * UI_PAD) / 2, h = (UI_H - UI_HEADER_H - 3 * UI_PAD) / 2;
    for (int i = 0; i < ALARMS_MAX; i++) {
        lv_obj_t *c = ui_panel(scr);
        lv_obj_set_size(c, w, h);
        lv_obj_set_pos(c, UI_PAD + (i % 2) * (w + UI_PAD), UI_HEADER_H + UI_PAD + (i / 2) * (h + UI_PAD));
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE | UI_FLAG_CLICK_ZONE);
        lv_obj_set_style_bg_color(c, UI_COL_BTN_PR, LV_STATE_PRESSED);
        lv_obj_set_style_pad_all(c, 16, 0);
        lv_obj_add_event_cb(c, card_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)i);
        cards[i].card = c;

        char num[8];
        snprintf(num, sizeof(num), "%d", i + 1);
        lv_obj_t *n = ui_label(c, num, &ui_font_16, UI_COL_FAINT);
        lv_obj_align(n, LV_ALIGN_TOP_LEFT, 0, 0);
        cards[i].time = ui_label(c, "", &ui_font_clock56, UI_COL_TEXT);
        lv_obj_align(cards[i].time, LV_ALIGN_TOP_LEFT, 18, -6);

        cards[i].sw = lv_switch_create(c);
        ui_style_switch(cards[i].sw);
        lv_obj_align(cards[i].sw, LV_ALIGN_TOP_RIGHT, 0, 6);
        lv_obj_add_event_cb(cards[i].sw, switch_cb, LV_EVENT_VALUE_CHANGED, (void *)(uintptr_t)i);

        for (int d = 0; d < 7; d++) {
            cards[i].days[d] = ui_label(c, ui_day_letter[d], &ui_font_20, UI_COL_FAINT);
            lv_obj_set_pos(cards[i].days[d], d * 30, 74);
        }
        cards[i].src = ui_label(c, "", &ui_font_16, UI_COL_DIM);
        lv_obj_set_width(cards[i].src, w - 32);
        lv_label_set_long_mode(cards[i].src, LV_LABEL_LONG_DOT);
        lv_obj_align(cards[i].src, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    }
    return scr;
}

void scr_alarms_enter(void)
{
    for (int i = 0; i < ALARMS_MAX; i++) {
        const alarm_t *a = &settings_get()->alarms[i];
        char buf[WEBRADIO_NAME_MAX + 64];
        snprintf(buf, sizeof(buf), "%02d:%02d", a->hh, a->mm);
        lv_label_set_text(cards[i].time, buf);
        lv_obj_set_style_text_color(cards[i].time, a->on ? UI_COL_ACCENT : UI_COL_DIM, 0);
        if (a->on)
            lv_obj_add_state(cards[i].sw, LV_STATE_CHECKED);
        else
            lv_obj_remove_state(cards[i].sw, LV_STATE_CHECKED);
        for (int d = 0; d < 7; d++) {
            bool day = a->days >> d & 1;
            lv_obj_set_style_text_color(cards[i].days[d], day ? (a->on ? UI_COL_TEXT : UI_COL_DIM)
                                        : UI_COL_FAINT, 0);
        }
        if (!a->days) {
            lv_label_set_text(cards[i].days[0], "Une seule fois");
            lv_obj_set_style_text_color(cards[i].days[0], a->on ? UI_COL_TEXT : UI_COL_DIM, 0);
            for (int d = 1; d < 7; d++)
                lv_obj_add_flag(cards[i].days[d], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_label_set_text(cards[i].days[0], ui_day_letter[0]);
            for (int d = 1; d < 7; d++)
                lv_obj_remove_flag(cards[i].days[d], LV_OBJ_FLAG_HIDDEN);
        }
        source_text(a, buf, sizeof(buf));
        lv_label_set_text(cards[i].src, buf);
    }
}

/* --- Modification -------------------------------------------------------- */

static int edit_idx;
static alarm_t edit;
static lv_obj_t *ed_title, *roll_h, *roll_m, *sw_on, *btn_day[7], *dd_src, *btn_radio, *btn_tone, *btn_listen;
static lv_obj_t *sl_vol, *sl_fade, *sl_snooze, *lbl_vol, *lbl_fade, *lbl_snooze;
static char src_opts[STATIONS_MAX * 26 + WEBRADIO_FAVS_MAX * (WEBRADIO_NAME_MAX + 8) + 64];
/* « Radio » couvre deux sources : une station DAB+, ou une radio en ligne favorite. Celle des deux
 * qui était choisie est gardée quand on passe par « Sonnerie ». */
static uint8_t radio_source = ALARM_SRC_STATION;

static void update_values(void)
{
    char buf[48];
    snprintf(buf, sizeof(buf), "Volume  %d", edit.volume);
    lv_label_set_text(lbl_vol, buf);
    snprintf(buf, sizeof(buf), "Montée progressive  %d s", edit.fade_s);
    lv_label_set_text(lbl_fade, buf);
    snprintf(buf, sizeof(buf), "Snooze  %d min", edit.snooze_min);
    lv_label_set_text(lbl_snooze, buf);
}

static void slider_cb(lv_event_t *e)
{
    lv_obj_t *s = lv_event_get_target_obj(e);
    int v = lv_slider_get_value(s);
    if (s == sl_vol)
        edit.volume = (uint8_t)v;
    else if (s == sl_fade)
        edit.fade_s = (uint8_t)(v * 5);
    else
        edit.snooze_min = (uint8_t)v;
    update_values();
}

static void day_cb(lv_event_t *e)
{
    int d = (int)(uintptr_t)lv_event_get_user_data(e);
    edit.days ^= (uint8_t)(1 << d);
}

static void read_form(void)
{
    edit.hh = (uint8_t)lv_roller_get_selected(roll_h);
    edit.mm = (uint8_t)lv_roller_get_selected(roll_m);
    edit.on = lv_obj_has_state(sw_on, LV_STATE_CHECKED);
    uint32_t sel = lv_dropdown_get_selected(dd_src);
    if (edit.source == ALARM_SRC_TONE) {
        edit.tone = ring_id_at((int)sel);
    } else {
        /* la liste : « Dernière station », les radios en ligne favorites, puis les stations DAB+ */
        static webradio_t web;      /* hors de la pile */
        uint16_t uid = 0;
        int favs = webradio_fav_count();
        if (sel >= 1 && (int)sel <= favs && webradio_fav_get((int)sel - 1, &web, &uid)) {
            edit.source = ALARM_SRC_WEB;
            edit.sid = uid;
        } else {
            const station_t *st = (int)sel > favs ? stations_get((int)sel - 1 - favs) : NULL;
            edit.source = ALARM_SRC_STATION;
            edit.sid = st ? st->sid : 0;
        }
        radio_source = edit.source;
    }
}

/* Liste selon la source : stations (radio) ou sonneries */
static void fill_source(void)
{
    bool tone = edit.source == ALARM_SRC_TONE;
    if (tone) {
        lv_obj_add_state(btn_tone, LV_STATE_CHECKED);
        lv_obj_remove_state(btn_radio, LV_STATE_CHECKED);
        lv_obj_remove_flag(btn_listen, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_width(dd_src, 196);
        /* les sonneries du poste, puis les fichiers déposés dans la page de configuration */
        ui_ring_options(src_opts, sizeof src_opts);
        lv_dropdown_set_options(dd_src, src_opts);
        lv_dropdown_set_selected(dd_src, (uint32_t)ring_index_of(edit.tone));
        return;
    }
    lv_obj_add_state(btn_radio, LV_STATE_CHECKED);
    lv_obj_remove_state(btn_tone, LV_STATE_CHECKED);
    lv_obj_add_flag(btn_listen, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_width(dd_src, UI_W - UI_PAD - 524);
    strcpy(src_opts, "Dernière station");
    uint32_t sel = 0;
    /* les radios en ligne favorites d'abord, il y en a peu : le réveil les joue par le Wi-Fi, et
     * sonne si elles ne viennent pas */
    static webradio_t web;          /* hors de la pile */
    uint16_t uid;
    int favs = 0;
    for (; webradio_fav_get(favs, &web, &uid); favs++) {
        size_t len = strlen(src_opts);
        snprintf(src_opts + len, sizeof(src_opts) - len, "\n" LV_SYMBOL_WIFI " %s", web.name);
        if (edit.source == ALARM_SRC_WEB && edit.sid == uid)
            sel = (uint32_t)favs + 1;
    }
    for (int i = 0; i < stations_count(); i++) {
        const station_t *st = stations_get(i);
        size_t len = strlen(src_opts);
        snprintf(src_opts + len, sizeof(src_opts) - len, "\n%s", st->label);
        if (edit.source == ALARM_SRC_STATION && edit.sid == st->sid)
            sel = (uint32_t)(favs + i) + 1;
    }
    lv_dropdown_set_options(dd_src, src_opts);
    lv_dropdown_set_selected(dd_src, sel);
}

static void source_cb(lv_event_t *e)
{
    uint8_t src = (uint8_t)(uintptr_t)lv_event_get_user_data(e);
    radio_overlay(0, 0, 0);
    if ((src == ALARM_SRC_TONE) != (edit.source == ALARM_SRC_TONE)) {
        read_form();          /* garde la station ou la sonnerie déjà choisie */
        edit.source = src == ALARM_SRC_TONE ? ALARM_SRC_TONE : radio_source;
    }
    fill_source();
}

/* Écouter la sonnerie choisie 8 s, au volume du réveil (second appui : arrêt) */
static uint32_t listen_until;
static void listen_cb(lv_event_t *e)
{
    (void)e;
    if ((int32_t)(lv_tick_get() - listen_until) < 0) {
        radio_overlay(0, 0, 0);
        listen_until = lv_tick_get();
        return;
    }
    radio_overlay(ring_id_at((int)lv_dropdown_get_selected(dd_src)), 8000, edit.volume);
    listen_until = lv_tick_get() + 8000;
}

static void save_cb(lv_event_t *e)
{
    (void)e;
    radio_overlay(0, 0, 0);
    read_form();
    settings_get()->alarms[edit_idx] = edit;
    settings_save();
    ui_show(UI_SCR_ALARMS);
    ui_toast(edit.on ? "Réveil enregistré" : "Réveil enregistré (désactivé)");
}

static void test_cb(lv_event_t *e)
{
    (void)e;
    radio_overlay(0, 0, 0);
    read_form();
    settings_get()->alarms[edit_idx] = edit;
    settings_save();
    app_ring_now(edit_idx);
}

static lv_obj_t *roller(lv_obj_t *parent, const char *opts)
{
    lv_obj_t *r = lv_roller_create(parent);
    lv_roller_set_options(r, opts, LV_ROLLER_MODE_INFINITE);
    ui_style_roller(r, &ui_font_36);
    lv_roller_set_visible_row_count(r, 5);
    lv_obj_set_width(r, 104);
    return r;
}

static lv_obj_t *value_slider(lv_obj_t *scr, int y, lv_obj_t **label, int min, int max)
{
    *label = ui_label(scr, "", &ui_font_16, UI_COL_DIM);
    lv_obj_set_pos(*label, 300, y);
    lv_obj_t *s = lv_slider_create(scr);
    ui_style_slider(s);
    lv_slider_set_range(s, min, max);
    /* la poignée dépasse de UI_SLIDER_MARGIN à chaque bout de la piste */
    lv_obj_set_size(s, UI_W - 300 - UI_PAD - 2 * UI_SLIDER_MARGIN, 12);
    lv_obj_set_pos(s, 300 + UI_SLIDER_MARGIN, y + 34);
    lv_obj_add_event_cb(s, slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
    return s;
}

lv_obj_t *scr_alarm_edit_create(void)
{
    lv_obj_t *scr = ui_screen_create();
    ed_title = ui_header(scr, "Réveil", UI_SCR_ALARMS);

    lv_obj_t *b = ui_btn(scr, LV_SYMBOL_OK "  Enregistrer", &ui_font_20, save_cb, NULL);
    lv_obj_set_size(b, 190, 48);
    lv_obj_set_pos(b, UI_HEADER_RIGHT - 190, 8);
    lv_obj_set_style_bg_color(b, UI_COL_ACCENT, 0);
    lv_obj_set_style_text_color(b, UI_COL_ON_ACC, 0);
    b = ui_btn(scr, LV_SYMBOL_BELL "  Essayer", &ui_font_20, test_cb, NULL);
    lv_obj_set_size(b, 150, 48);
    lv_obj_set_pos(b, UI_HEADER_RIGHT - 190 - 10 - 150, 8);
    ui_header_notif_width(ed_title, UI_HEADER_RIGHT - 190 - 10 - 150 - 12 - UI_HEADER_TITLE_X);

    /* Heure */
    lv_obj_t *p = ui_panel(scr);
    lv_obj_set_size(p, 264, 300);
    lv_obj_set_pos(p, UI_PAD, UI_HEADER_H + UI_PAD);
    static char hours[24 * 3], mins[60 * 3];
    hours[0] = mins[0] = 0;
    for (int i = 0; i < 60; i++) {
        char t[4];
        snprintf(t, sizeof(t), i ? "\n%02d" : "%02d", i);
        if (i < 24)
            strcat(hours, t);
        strcat(mins, t);
    }
    roll_h = roller(p, hours);
    lv_obj_align(roll_h, LV_ALIGN_LEFT_MID, 0, 0);
    roll_m = roller(p, mins);
    lv_obj_align(roll_m, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_t *colon = ui_label(p, ":", &ui_font_36, UI_COL_ACCENT);
    lv_obj_align(colon, LV_ALIGN_CENTER, 0, -3);

    lv_obj_t *l = ui_label(scr, "Activé", &ui_font_20, UI_COL_TEXT);
    lv_obj_set_pos(l, UI_PAD + 8, UI_HEADER_H + UI_PAD + 300 + 34);
    sw_on = lv_switch_create(scr);
    ui_style_switch(sw_on);
    lv_obj_set_pos(sw_on, UI_PAD + 264 - 72, UI_HEADER_H + UI_PAD + 300 + 26);

    /* Jours */
    l = ui_label(scr, "Jours  (aucun : une seule fois)", &ui_font_16, UI_COL_DIM);
    lv_obj_set_pos(l, 300, UI_HEADER_H + 12);
    for (int d = 0; d < 7; d++) {
        btn_day[d] = ui_btn(scr, ui_day_letter[d], &ui_font_20, day_cb, (void *)(uintptr_t)d);
        lv_obj_add_flag(btn_day[d], LV_OBJ_FLAG_CHECKABLE);
        ui_btn_set_checked_style(btn_day[d]);
        lv_obj_set_size(btn_day[d], 60, 52);
        lv_obj_set_pos(btn_day[d], 300 + d * 69, UI_HEADER_H + 38);
    }

    /* Source */
    l = ui_label(scr, "Réveil avec", &ui_font_16, UI_COL_DIM);
    lv_obj_set_pos(l, 300, UI_HEADER_H + 104);
    btn_radio = ui_btn(scr, "Radio", &ui_font_20, source_cb, (void *)(uintptr_t)ALARM_SRC_STATION);
    btn_tone = ui_btn(scr, "Sonnerie", &ui_font_20, source_cb, (void *)(uintptr_t)ALARM_SRC_TONE);
    lv_obj_t *seg[2] = {btn_radio, btn_tone};
    for (int i = 0; i < 2; i++) {
        lv_obj_add_flag(seg[i], LV_OBJ_FLAG_CHECKABLE);
        ui_btn_set_checked_style(seg[i]);
        lv_obj_set_size(seg[i], 104, 52);
        lv_obj_set_pos(seg[i], 300 + i * 112, UI_HEADER_H + 130);
    }
    dd_src = lv_dropdown_create(scr);
    ui_style_dropdown(dd_src);
    lv_obj_set_size(dd_src, 196, 52);
    lv_obj_set_pos(dd_src, 524, UI_HEADER_H + 130);
    btn_listen = ui_btn(scr, LV_SYMBOL_PLAY, &ui_font_20, listen_cb, NULL);
    lv_obj_set_size(btn_listen, 56, 52);
    lv_obj_set_pos(btn_listen, UI_W - UI_PAD - 56, UI_HEADER_H + 130);

    sl_vol = value_slider(scr, UI_HEADER_H + 196, &lbl_vol, 5, 100);
    sl_fade = value_slider(scr, UI_HEADER_H + 266, &lbl_fade, 0, 24);
    sl_snooze = value_slider(scr, UI_HEADER_H + 336, &lbl_snooze, 1, 30);
    return scr;
}

void scr_alarm_edit_open(int index)
{
    edit_idx = index;
    edit = settings_get()->alarms[index];
    radio_source = edit.source == ALARM_SRC_WEB ? ALARM_SRC_WEB : ALARM_SRC_STATION;
    char buf[24];
    snprintf(buf, sizeof(buf), "Réveil %d", index + 1);
    lv_label_set_text(ed_title, buf);
    lv_roller_set_selected(roll_h, edit.hh, LV_ANIM_OFF);
    lv_roller_set_selected(roll_m, edit.mm, LV_ANIM_OFF);
    if (edit.on)
        lv_obj_add_state(sw_on, LV_STATE_CHECKED);
    else
        lv_obj_remove_state(sw_on, LV_STATE_CHECKED);
    for (int d = 0; d < 7; d++) {
        if (edit.days >> d & 1)
            lv_obj_add_state(btn_day[d], LV_STATE_CHECKED);
        else
            lv_obj_remove_state(btn_day[d], LV_STATE_CHECKED);
    }

    fill_source();
    lv_slider_set_value(sl_vol, edit.volume, LV_ANIM_OFF);
    lv_slider_set_value(sl_fade, edit.fade_s / 5, LV_ANIM_OFF);
    lv_slider_set_value(sl_snooze, edit.snooze_min, LV_ANIM_OFF);
    update_values();
    ui_show(UI_SCR_ALARM_EDIT);
}
