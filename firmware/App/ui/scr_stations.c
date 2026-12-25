/* Liste des stations : appui = écouter, appui long = mémoriser sur une présélection.
 * Filtre par multiplex. */
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "settings.h"
#include "stations.h"
#include "ui_priv.h"

#define ROW_H 64
#define MAX_ENS 24

static lv_obj_t *title, *dd_filter, *list, *btn_web;
static uint16_t ens_eid[MAX_ENS];
static int ens_count;
static uint16_t filter_eid;     /* 0 = tous */
static uint16_t marked_sid;     /* station surlignée dans la liste */

static void row_click_cb(lv_event_t *e)
{
    uint16_t sid = (uint16_t)(uintptr_t)lv_event_get_user_data(e);
    app_play_station(sid);
    ui_show(UI_SCR_RADIO);
}

static void row_long_cb(lv_event_t *e)
{
    ui_preset_assign_popup((uint16_t)(uintptr_t)lv_event_get_user_data(e));
}

static int preset_of(uint16_t sid)
{
    settings_t *s = settings_get();
    for (int i = 0; i < PRESETS_MAX; i++)
        if (s->presets[i] == sid && app_preset_get(i, NULL, 0) == APP_PRESET_DAB)
            return i;
    return -1;
}

static void build_list(void)
{
    lv_obj_clean(list);
    int shown = 0;
    lv_obj_t *mark = NULL;
    for (int i = 0; i < stations_count(); i++) {
        const station_t *st = stations_get(i);
        if (filter_eid && st->eid != filter_eid)
            continue;
        shown++;
        lv_obj_t *row = lv_obj_create(list);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_PCT(100), ROW_H);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE | UI_FLAG_CLICK_ZONE | UI_FLAG_LONG_ACTION);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_color(row, UI_COL_BTN_PR, LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_set_style_border_side(row, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_color(row, UI_COL_LINE, 0);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_add_event_cb(row, row_click_cb, LV_EVENT_SHORT_CLICKED, (void *)(uintptr_t)st->sid);
        lv_obj_add_event_cb(row, row_long_cb, LV_EVENT_LONG_PRESSED, (void *)(uintptr_t)st->sid);

        bool cur = st->sid == marked_sid;
        lv_obj_t *name = ui_label(row, st->label, &ui_font_20, cur ? UI_COL_ACCENT : UI_COL_TEXT);
        lv_obj_set_pos(name, 16, 8);
        char sub[64];
        snprintf(sub, sizeof(sub), "%s  ·  %s  ·  %u kbit/s%s", st->ensemble, dab_channel_name(st->khz),
                 st->bitrate, st->ascty == 63 ? "" : "  ·  DAB (non pris en charge)");
        lv_obj_t *l = ui_label(row, sub, &ui_font_16, UI_COL_DIM);
        lv_obj_set_pos(l, 16, 36);

        int p = preset_of(st->sid);
        if (p >= 0) {
            char txt[16];
            snprintf(txt, sizeof(txt), UI_SYM_STAR " %d", p + 1);
            lv_obj_t *star = ui_label(row, txt, &ui_font_20, UI_COL_ACCENT);
            lv_obj_align(star, LV_ALIGN_RIGHT_MID, -16, 0);
        }
        if (cur)
            mark = row;
    }
    if (!shown) {
        lv_obj_t *l = ui_label(list, stations_count() ? "Aucune station sur ce multiplex"
                               : "Aucune station mémorisée.\nLancez une recherche depuis Réglages " LV_SYMBOL_RIGHT " Stations.",
                               &ui_font_20, UI_COL_DIM);
        lv_obj_set_style_pad_all(l, 24, 0);
    }
    char buf[48];
    snprintf(buf, sizeof(buf), "Stations (%d)", shown);
    lv_label_set_text(title, buf);
    if (mark) {
        lv_obj_update_layout(list);
        lv_obj_scroll_to_view(mark, LV_ANIM_OFF);
    }
}

static uint32_t presets_sum(void)
{
    /* une radio en ligne mémorisée sur une touche en chasse la station DAB+ : l'étoile s'en va */
    uint32_t sum = webradio_preset_seq();
    for (int i = 0; i < PRESETS_MAX; i++)
        sum = sum * 31 + settings_get()->presets[i];
    return sum;
}

static uint32_t shown_presets;

static void filter_cb(lv_event_t *e)
{
    uint32_t sel = lv_dropdown_get_selected(lv_event_get_target_obj(e));
    filter_eid = sel == 0 || (int)sel > ens_count ? 0 : ens_eid[sel - 1];
    build_list();
}

static void scan_cb(lv_event_t *e)
{
    (void)e;
    ui_show(UI_SCR_SCAN);
}

static void web_cb(lv_event_t *e)
{
    (void)e;
    ui_show(UI_SCR_WEB);
}

lv_obj_t *scr_stations_create(void)
{
    lv_obj_t *scr = ui_screen_create();
    title = ui_header(scr, "Stations", UI_SCR_RADIO);

    /* Titre, filtre et recherche groupés : une notification les remplace tous les trois */
    lv_obj_t *bar = lv_obj_get_parent(title);
    lv_obj_t *tools = lv_obj_create(bar);
    lv_obj_remove_style_all(tools);
    lv_obj_set_size(tools, UI_HEADER_RIGHT - UI_HEADER_TITLE_X, UI_HEADER_H);
    lv_obj_set_pos(tools, UI_HEADER_TITLE_X, 0);
    lv_obj_remove_flag(tools, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_parent(title, tools);
    lv_obj_align(title, LV_ALIGN_LEFT_MID, 0, 0);
    ui_notif_slot(scr, bar, tools, LV_ALIGN_LEFT_MID, UI_HEADER_TITLE_X, 0, UI_HEADER_RIGHT - UI_HEADER_TITLE_X);

    dd_filter = lv_dropdown_create(tools);
    ui_style_dropdown(dd_filter);
    lv_obj_set_size(dd_filter, 250, 48);
    lv_obj_align(dd_filter, LV_ALIGN_RIGHT_MID, -64 - 8, 0);
    lv_obj_add_event_cb(dd_filter, filter_cb, LV_EVENT_VALUE_CHANGED, NULL);

    /* Radios en ligne, par le Wi-Fi du module : une autre liste, à côté de celle du DAB+ */
    btn_web = ui_btn(tools, LV_SYMBOL_WIFI "  En ligne", &ui_font_20, web_cb, NULL);
    lv_obj_set_size(btn_web, 148, 48);
    lv_obj_align(btn_web, LV_ALIGN_RIGHT_MID, -64 - 8 - 250 - 8, 0);

    lv_obj_t *b = ui_btn(tools, UI_SYM_SEARCH, &ui_font_20, scan_cb, NULL);
    lv_obj_set_size(b, 64, 48);
    lv_obj_align(b, LV_ALIGN_RIGHT_MID, 0, 0);

    list = lv_obj_create(scr);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, UI_W - 2 * UI_PAD, UI_H - UI_HEADER_H - 8);
    lv_obj_set_pos(list, UI_PAD, UI_HEADER_H + 4);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_style_bg_color(list, UI_COL_ACCENT, LV_PART_SCROLLBAR);
    lv_obj_set_style_width(list, 6, LV_PART_SCROLLBAR);
    return scr;
}

void scr_stations_enter(void)
{
    /* Liste des multiplex pour le filtre */
    static char opts[MAX_ENS * 28 + 32];    /* hors de la pile de la tâche principale */
    strcpy(opts, "Tous les multiplex");
    ens_count = 0;
    for (int i = 0; i < stations_count(); i++) {
        const station_t *st = stations_get(i);
        bool known = false;
        for (int k = 0; k < ens_count && !known; k++)
            known = ens_eid[k] == st->eid;
        if (known || ens_count >= MAX_ENS)
            continue;
        ens_eid[ens_count++] = st->eid;
    }
    int sel = 0;
    for (int k = 0; k < ens_count; k++) {
        const station_t *st = NULL;
        for (int i = 0; i < stations_count() && !st; i++)
            if (stations_get(i)->eid == ens_eid[k])
                st = stations_get(i);
        size_t len = strlen(opts);
        snprintf(opts + len, sizeof(opts) - len, "\n%s %s", dab_channel_name(st->khz), st->ensemble);
        if (ens_eid[k] == filter_eid)
            sel = k + 1;
    }
    if (!sel)
        filter_eid = 0;
    lv_dropdown_set_options(dd_filter, opts);
    lv_dropdown_set_selected(dd_filter, (uint32_t)sel);
    /* pendant l'écoute d'une radio en ligne, aucune station de cette liste n'est celle qu'on entend :
     * le DAB+ resté accordé dessous n'est pas surligné */
    marked_sid = ui_rp.state != REPLAY_OFF && ui_rp.live ? 0 : ui_rs.sid ? ui_rs.sid : settings_get()->last_sid;
    shown_presets = presets_sum();
    /* sans module, pas de Wi-Fi : la touche n'aurait rien à montrer que les favorites, muettes */
    ui_set_hidden(btn_web, !ui_bt.modem && !webradio_fav_count());
    build_list();
}

void scr_stations_refresh(void)
{
    if (presets_sum() == shown_presets)
        return;
    shown_presets = presets_sum();      /* présélection assignée depuis la liste */
    int32_t y = lv_obj_get_scroll_y(list);
    build_list();
    lv_obj_update_layout(list);
    lv_obj_scroll_to_y(list, y, LV_ANIM_OFF);
}
