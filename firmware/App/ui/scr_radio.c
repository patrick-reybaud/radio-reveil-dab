/* Écran principal, radio allumée : heure, station, programme, diaporama, différé,
 * présélections et commandes. */
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "clock.h"
#include "settings.h"
#include "stations.h"
#include "ui_priv.h"

#define TOP_H 72
#define TOP_LEFT_W 484       /* jusqu'à l'indicateur de réception */
#define SLIDE_W 240
#define SLIDE_H 180
#define INFO_X (UI_PAD + SLIDE_W + 24 + 20)
#define INFO_W (UI_W - INFO_X - UI_PAD)
#define TS_Y 244             /* différé : dans la colonne d'infos, à droite de l'image */
#define PRESET_Y 300
#define PRESET_H 76
#define PRESET_HEAD_H 26     /* en-tête des touches de stations : numéro */
#define COL_PRESET          lv_color_hex(0x221C10)
#define COL_PRESET_HEAD     lv_color_hex(0x33290F)
#define COL_PRESET_PR       lv_color_hex(0x4A3C1C)
#define COL_PRESET_HEAD_PR  lv_color_hex(0x5C4A1E)
#define DOCK_Y 386           /* barre des commandes : bandeau plus clair jusqu'en bas */
#define CMD_Y (DOCK_Y + 8)
#define CMD_H 78

static lv_obj_t *top_left, *lbl_clock, *lbl_date, *lbl_alarm, *timer_w, *bars[4], *slider_vol, *lbl_vol_icon;
static lv_obj_t *img_slide, *lbl_slide_ph, *pause_veil;
static lv_obj_t *lbl_station, *lbl_sub, *lbl_artist, *lbl_title, *lbl_dls;
static lv_obj_t *lbl_ts, *bar_ts, *btn_live;
static lv_obj_t *btn_preset[UI_PRESETS], *lbl_preset[UI_PRESETS];
static lv_obj_t *btn_pause, *ico_pause, *lbl_pause, *btn_timer, *lbl_timer;

static lv_image_dsc_t slide_dsc;
static uint32_t shown_slide_seq = UINT32_MAX;
static uint16_t shown_sid = 0xFFFF;

static void vol_cb(lv_event_t *e)
{
    app_set_volume((uint8_t)lv_slider_get_value(lv_event_get_target_obj(e)));
}

static void preset_click_cb(lv_event_t *e)
{
    int n = (int)(uintptr_t)lv_event_get_user_data(e);
    if (settings_get()->presets[n])
        app_play_preset(n);
    else
        ui_toast("Appui long pour mémoriser la station en cours");
}

static void preset_long_cb(lv_event_t *e)
{
    int n = (int)(uintptr_t)lv_event_get_user_data(e);
    settings_t *s = settings_get();
    const station_t *st = stations_find(ui_rs.sid);
    if (!st) {
        ui_toast("Aucune station en écoute");
        return;
    }
    for (int i = 0; i < PRESETS_MAX; i++)
        if (s->presets[i] == st->sid)
            s->presets[i] = 0;
    s->presets[n] = st->sid;
    settings_save();
    char msg[64];
    snprintf(msg, sizeof(msg), "%s " LV_SYMBOL_RIGHT " présélection %d", st->label, n + 1);
    ui_toast(msg);
}

static void live_cb(lv_event_t *e)
{
    (void)e;
    radio_go_live();
}

static void refresh_timeshift(void);

/* Grande police si chaque mot tient sur la largeur du bouton, sinon petite (« PROVENCE ») */
static const lv_font_t *preset_font(const char *text, int32_t width)
{
    char word[64];
    const char *p = text;
    while (*p) {
        size_t n = strcspn(p, " ");
        if (n >= sizeof word)
            n = sizeof word - 1;
        memcpy(word, p, n);
        word[n] = 0;
        if (lv_text_get_width(word, (uint32_t)n, &ui_font_20, 0) > width)
            return &ui_font_16;
        p += n;
        while (*p == ' ')
            p++;
    }
    return &ui_font_20;
}

static void pause_cb(lv_event_t *e)
{
    (void)e;
    if (ui_rs.paused)
        radio_resume();
    else
        radio_pause();
    ui_rs.paused = !ui_rs.paused;   /* retour visuel immédiat, confirmé au prochain état */
    refresh_timeshift();
}

static void nav_cb(lv_event_t *e)
{
    ui_show((ui_scr_t)(uintptr_t)lv_event_get_user_data(e));
}

static void timer_cb(lv_event_t *e)
{
    (void)e;
    ui_timer_popup();
}

/* Commande de la barre du bas : icône au-dessus du libellé, comme une barre d'outils, pour
 * ne pas ressembler aux touches des stations. Les deux libellés prennent la couleur du texte
 * du bouton (grisée quand il est désactivé). */
static lv_obj_t *cmd_button(lv_obj_t *scr, int i, const char *icon, const char *text,
                            lv_event_cb_t cb, void *ud)
{
    const int w = (UI_W - 2 * UI_PAD - 4 * 8) / 5;
    lv_obj_t *b = ui_btn(scr, NULL, NULL, cb, ud);
    lv_obj_set_size(b, w, CMD_H);
    lv_obj_set_pos(b, UI_PAD + i * (w + 8), CMD_Y);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(b, 6, 0);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, icon);
    lv_obj_set_style_text_font(l, &ui_font_20, 0);
    l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, &ui_font_16, 0);
    return b;
}

lv_obj_t *scr_radio_create(void)
{
    lv_obj_t *scr = ui_screen_create();

    /* Bandeau supérieur. À gauche, heure, date, réveil et minuteur : les notifications
     * prennent leur place le temps de s'afficher. */
    top_left = lv_obj_create(scr);
    lv_obj_remove_style_all(top_left);
    lv_obj_set_size(top_left, TOP_LEFT_W, TOP_H);
    lv_obj_remove_flag(top_left, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    ui_notif_slot(scr, scr, top_left, LV_ALIGN_TOP_LEFT, UI_PAD, (TOP_H - 40) / 2, TOP_LEFT_W - UI_PAD);
    lbl_clock = ui_label(top_left, "--:--", &ui_font_clock56, UI_COL_TEXT);
    lv_obj_set_pos(lbl_clock, UI_PAD, (TOP_H - 39) / 2);    /* 39 : hauteur de ui_font_clock56 */
    lbl_date = ui_label(top_left, "", &ui_font_20, UI_COL_DIM);
    lv_obj_set_pos(lbl_date, 188, 26);
    lbl_alarm = ui_label(top_left, "", &ui_font_20, UI_COL_ACCENT);
    lv_obj_set_pos(lbl_alarm, 360, 26);
    /* Minuteur en marche : « − ⏱ 4:32 + » à la place de la date et du prochain réveil */
    timer_w = ui_timer_widget(top_left, &ui_font_20, 48);
    lv_obj_set_pos(timer_w, 184, 10);

    for (int i = 0; i < 4; i++) {
        bars[i] = lv_obj_create(scr);
        lv_obj_remove_style_all(bars[i]);
        lv_obj_set_style_bg_opa(bars[i], LV_OPA_COVER, 0);
        lv_obj_set_style_radius(bars[i], 2, 0);
        lv_obj_set_size(bars[i], 7, 7 + i * 6);
        lv_obj_set_pos(bars[i], 500 + i * 11, 48 - 7 - i * 6);
    }
    lbl_vol_icon = ui_label(scr, LV_SYMBOL_VOLUME_MAX, &ui_font_20, UI_COL_DIM);
    lv_obj_set_pos(lbl_vol_icon, 572, 26);
    slider_vol = lv_slider_create(scr);
    ui_style_slider(slider_vol);
    lv_obj_set_size(slider_vol, 180, 10);
    lv_obj_set_pos(slider_vol, 604, 32);
    lv_slider_set_range(slider_vol, 0, 100);
    lv_obj_add_event_cb(slider_vol, vol_cb, LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t *line = lv_obj_create(scr);
    lv_obj_remove_style_all(line);
    lv_obj_set_style_bg_color(line, UI_COL_LINE, 0);
    lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
    lv_obj_set_size(line, UI_W - 2 * UI_PAD, 1);
    lv_obj_set_pos(line, UI_PAD, TOP_H);

    /* Diaporama */
    lv_obj_t *frame = ui_panel(scr);
    lv_obj_set_style_pad_all(frame, 0, 0);
    lv_obj_set_style_clip_corner(frame, true, 0);
    lv_obj_set_size(frame, SLIDE_W + 24, SLIDE_H + 18);
    lv_obj_set_pos(frame, UI_PAD, TOP_H + 14);
    lbl_slide_ph = ui_label(frame, UI_SYM_MUSIC, &ui_font_36, UI_COL_FAINT);
    lv_obj_center(lbl_slide_ph);
    img_slide = lv_image_create(frame);
    lv_obj_set_size(img_slide, SLIDE_W + 24, SLIDE_H + 18);
    lv_image_set_inner_align(img_slide, LV_IMAGE_ALIGN_CENTER);
    lv_obj_center(img_slide);
    lv_obj_add_flag(img_slide, LV_OBJ_FLAG_HIDDEN);
    /* En pause : l'image se voile et affiche clairement l'état */
    pause_veil = lv_obj_create(frame);
    lv_obj_remove_style_all(pause_veil);
    lv_obj_set_size(pause_veil, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(pause_veil, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(pause_veil, LV_OPA_70, 0);
    lv_obj_remove_flag(pause_veil, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *pl = ui_label(pause_veil, LV_SYMBOL_PAUSE, &ui_font_36, UI_COL_ACCENT);
    lv_obj_align(pl, LV_ALIGN_CENTER, 0, -18);
    pl = ui_label(pause_veil, "EN PAUSE", &ui_font_28, UI_COL_ACCENT);
    lv_obj_align(pl, LV_ALIGN_CENTER, 0, 26);
    lv_obj_add_flag(pause_veil, LV_OBJ_FLAG_HIDDEN);

    /* Station et programme */
    lbl_station = ui_label(scr, "", &ui_font_36, UI_COL_TEXT);
    lv_obj_set_width(lbl_station, INFO_W);
    lv_label_set_long_mode(lbl_station, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(lbl_station, INFO_X, TOP_H + 10);
    lbl_sub = ui_label(scr, "", &ui_font_16, UI_COL_DIM);
    lv_obj_set_width(lbl_sub, INFO_W);
    lv_label_set_long_mode(lbl_sub, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(lbl_sub, INFO_X, TOP_H + 56);
    lbl_artist = ui_label(scr, "", &ui_font_28, UI_COL_ACCENT);
    lv_obj_set_width(lbl_artist, INFO_W);
    lv_label_set_long_mode(lbl_artist, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(lbl_artist, INFO_X, TOP_H + 80);
    lbl_title = ui_label(scr, "", &ui_font_20, UI_COL_TEXT);
    lv_obj_set_width(lbl_title, INFO_W);
    lv_label_set_long_mode(lbl_title, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(lbl_title, INFO_X, TOP_H + 114);
    lbl_dls = ui_label(scr, "", &ui_font_20, UI_COL_DIM);
    lv_obj_set_width(lbl_dls, INFO_W);
    lv_label_set_long_mode(lbl_dls, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_anim_duration(lbl_dls, 0, 0);
    lv_obj_set_pos(lbl_dls, INFO_X, TOP_H + 140);

    /* Différé */
    lbl_ts = ui_label(scr, "", &ui_font_20, UI_COL_GREEN);
    lv_obj_set_pos(lbl_ts, INFO_X, TS_Y + 10);
    bar_ts = lv_bar_create(scr);
    lv_obj_set_size(bar_ts, INFO_W - 196 - 136 - 16, 8);
    lv_obj_set_pos(bar_ts, INFO_X + 196, TS_Y + 18);
    lv_obj_set_style_bg_color(bar_ts, UI_COL_LINE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar_ts, UI_COL_ACCENT, LV_PART_INDICATOR);
    btn_live = ui_btn(scr, "DIRECT " LV_SYMBOL_NEXT, &ui_font_20, live_cb, NULL);
    lv_obj_set_size(btn_live, 136, 44);
    lv_obj_set_pos(btn_live, UI_W - UI_PAD - 136, TS_Y);

    /* Présélections */
    const int pw = (UI_W - 2 * UI_PAD - (UI_PRESETS - 1) * 8) / UI_PRESETS;
    for (int i = 0; i < UI_PRESETS; i++) {
        lv_obj_t *b = ui_btn(scr, NULL, NULL, NULL, NULL);
        lv_obj_set_size(b, pw, PRESET_H);
        lv_obj_set_pos(b, UI_PAD + i * (pw + 8), PRESET_Y);
        lv_obj_add_event_cb(b, preset_click_cb, LV_EVENT_SHORT_CLICKED, (void *)(uintptr_t)i);
        lv_obj_add_event_cb(b, preset_long_cb, LV_EVENT_LONG_PRESSED, (void *)(uintptr_t)i);
        lv_obj_set_style_border_color(b, UI_COL_ACCENT, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        /* Teinte chaude, propre aux stations, et en-tête plus foncé portant le numéro : fond en
         * deux tons (dégradé à arrêt franc), qui suit les coins arrondis */
        lv_obj_set_style_bg_color(b, COL_PRESET_HEAD, 0);
        lv_obj_set_style_bg_grad_color(b, COL_PRESET, 0);
        lv_obj_set_style_bg_color(b, COL_PRESET_HEAD_PR, LV_STATE_PRESSED);
        lv_obj_set_style_bg_grad_color(b, COL_PRESET_PR, LV_STATE_PRESSED);
        lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_main_stop(b, PRESET_HEAD_H * 255 / PRESET_H, 0);
        lv_obj_set_style_bg_grad_stop(b, PRESET_HEAD_H * 255 / PRESET_H + 1, 0);
        char num[4];
        snprintf(num, sizeof(num), "%d", i + 1);
        lv_obj_t *n = ui_label(b, num, &ui_font_20, UI_COL_ACCENT);
        lv_obj_align(n, LV_ALIGN_TOP_MID, 0, (PRESET_HEAD_H - lv_font_get_line_height(&ui_font_20)) / 2);
        /* Nom sur deux lignes si besoin : « FRANCE / CULTURE », centré sous l'en-tête */
        lbl_preset[i] = ui_label(b, "", &ui_font_20, UI_COL_TEXT);
        lv_obj_set_width(lbl_preset[i], pw - 8);
        lv_label_set_long_mode(lbl_preset[i], LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(lbl_preset[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_line_space(lbl_preset[i], -2, 0);
        lv_obj_align(lbl_preset[i], LV_ALIGN_CENTER, 0, PRESET_HEAD_H / 2);
        btn_preset[i] = b;
    }

    /* Commandes, sur leur propre bandeau séparé des présélections par un filet */
    lv_obj_t *dock = lv_obj_create(scr);
    lv_obj_remove_style_all(dock);
    lv_obj_set_size(dock, UI_W, UI_H - DOCK_Y);
    lv_obj_set_pos(dock, 0, DOCK_Y);
    lv_obj_set_style_bg_color(dock, UI_COL_PANEL, 0);
    lv_obj_set_style_bg_opa(dock, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(dock, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_color(dock, UI_COL_LINE, 0);
    lv_obj_set_style_border_width(dock, 1, 0);
    lv_obj_remove_flag(dock, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    btn_pause = cmd_button(scr, 0, LV_SYMBOL_PAUSE, "Pause", pause_cb, NULL);
    ico_pause = lv_obj_get_child(btn_pause, 0);
    lbl_pause = lv_obj_get_child(btn_pause, 1);
    cmd_button(scr, 1, LV_SYMBOL_LIST, "Stations", nav_cb, (void *)UI_SCR_STATIONS);
    cmd_button(scr, 2, LV_SYMBOL_BELL, "Réveils", nav_cb, (void *)UI_SCR_ALARMS);
    cmd_button(scr, 3, LV_SYMBOL_SETTINGS, "Réglages", nav_cb, (void *)UI_SCR_SETTINGS);
    btn_timer = cmd_button(scr, 4, UI_SYM_TIMER, "Minuteur", timer_cb, NULL);
    lbl_timer = lv_obj_get_child(btn_timer, 1);
    return scr;
}

static void refresh_slide(void)
{
    const uint16_t *px;
    uint16_t w, h;
    if (ui_rs.slide_seq == shown_slide_seq && ui_rs.sid == shown_sid)
        return;
    shown_slide_seq = ui_rs.slide_seq;
    shown_sid = ui_rs.sid;
    if (ui_rs.state == RADIO_PLAYING && radio_get_slide(&px, &w, &h)) {
        lv_image_cache_drop(&slide_dsc);
        memset(&slide_dsc, 0, sizeof(slide_dsc));
        slide_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        slide_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
        slide_dsc.header.w = w;
        slide_dsc.header.h = h;
        slide_dsc.header.stride = w * 2;
        slide_dsc.data = (const uint8_t *)px;
        slide_dsc.data_size = (uint32_t)w * h * 2;
        lv_image_set_src(img_slide, &slide_dsc);
        /* Mise à l'échelle pour tenir dans le cadre en gardant les proportions */
        uint32_t sx = (SLIDE_W + 24) * 256u / w, sy = (SLIDE_H + 18) * 256u / h;
        lv_image_set_pivot(img_slide, w / 2, h / 2);
        lv_image_set_scale(img_slide, sx < sy ? sx : sy);
        lv_obj_remove_flag(img_slide, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(lbl_slide_ph, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(img_slide, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(lbl_slide_ph, LV_OBJ_FLAG_HIDDEN);
    }
}

static void refresh_signal(void)
{
    bool ok = ui_rs.state == RADIO_PLAYING;
    int level = !ok ? 0 : ui_rs.signal >= 85 ? 4 : ui_rs.signal >= 65 ? 3 : ui_rs.signal >= 40 ? 2 : 1;
    for (int i = 0; i < 4; i++) {
        lv_color_t c = i < level ? (level <= 1 ? UI_COL_RED : UI_COL_TEXT) : UI_COL_FAINT;
        lv_obj_set_style_bg_color(bars[i], c, 0);
    }
}

static void refresh_programme(void)
{
    const radio_status_t *r = &ui_rs;
    char buf[160];
    if (r->sid) {
        ui_set_text(lbl_station, r->label[0] ? r->label : "…");
        const char *pty = ui_pty_name(r->pty);
        snprintf(buf, sizeof(buf), "%s  ·  %s%s%s%s%s", r->ensemble[0] ? r->ensemble : "—",
                 r->channel, pty[0] ? "  ·  " : "", pty,
                 r->format[0] ? "  ·  " : "", r->format);
        ui_set_text(lbl_sub, buf);
    } else {
        ui_set_text(lbl_station, stations_count() ? "Aucune station" : "Aucune station mémorisée");
        ui_set_text(lbl_sub, stations_count() ? "Choisissez une station ou une présélection"
                                              : "Lancez une recherche : Réglages " LV_SYMBOL_RIGHT " Stations");
    }

    if (r->state != RADIO_PLAYING) {
        ui_set_text(lbl_artist, r->sid || r->state == RADIO_ERROR ? ui_state_text(r->state) : "");
        lv_obj_set_style_text_color(lbl_artist, r->state == RADIO_ERROR || r->state == RADIO_NO_SIGNAL
                                    ? UI_COL_RED : UI_COL_DIM, 0);
        ui_set_text(lbl_title, "");
        ui_set_text(lbl_dls, "");
        return;
    }
    lv_obj_set_style_text_color(lbl_artist, UI_COL_ACCENT, 0);
    if (r->artist[0] || r->title[0]) {
        ui_set_text(lbl_artist, r->artist);
        ui_set_text(lbl_title, r->title);
        /* Le DLS ne fait souvent que répéter « artiste - titre » */
        bool same = strstr(r->dls, r->artist) && strstr(r->dls, r->title);
        ui_set_text(lbl_dls, same ? "" : r->dls);
    } else {
        /* Pas de DL Plus : le DLS prend la place principale */
        ui_set_text(lbl_artist, "");
        ui_set_text(lbl_title, "");
        ui_set_text(lbl_dls, r->dls);
    }
    lv_obj_set_y(lbl_dls, r->artist[0] || r->title[0] ? TOP_H + 176 : TOP_H + 100);
    lv_obj_set_style_text_color(lbl_dls, r->artist[0] || r->title[0] ? UI_COL_DIM : UI_COL_TEXT, 0);
}

static void refresh_timeshift(void)
{
    const radio_status_t *r = &ui_rs;
    char buf[48];
    bool playing = r->state == RADIO_PLAYING;
    if (!playing) {
        ui_set_text(lbl_ts, "");
        lv_obj_add_flag(bar_ts, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(btn_live, LV_OBJ_FLAG_HIDDEN);
    } else if (r->paused || r->delay_s) {
        snprintf(buf, sizeof(buf), "%s  −%02u:%02u", r->paused ? LV_SYMBOL_PAUSE : "DIFFÉRÉ",
                 (unsigned)(r->delay_s / 60), (unsigned)(r->delay_s % 60));
        ui_set_text(lbl_ts, buf);
        lv_obj_set_style_text_color(lbl_ts, UI_COL_ACCENT, 0);
        uint32_t span = r->buffer_s ? r->buffer_s : 1;
        lv_bar_set_range(bar_ts, 0, (int32_t)span);
        lv_bar_set_value(bar_ts, (int32_t)(span - (r->delay_s < span ? r->delay_s : span)), LV_ANIM_OFF);
        lv_obj_remove_flag(bar_ts, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(btn_live, LV_OBJ_FLAG_HIDDEN);
    } else {
        ui_set_text(lbl_ts, "• EN DIRECT");
        lv_obj_set_style_text_color(lbl_ts, UI_COL_GREEN, 0);
        lv_obj_add_flag(bar_ts, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(btn_live, LV_OBJ_FLAG_HIDDEN);
    }
    ui_set_text(ico_pause, r->paused ? LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE);
    ui_set_text(lbl_pause, r->paused ? "Reprendre" : "Pause");
    if (r->paused != !lv_obj_has_flag(pause_veil, LV_OBJ_FLAG_HIDDEN)) {
        if (r->paused) {
            lv_obj_remove_flag(pause_veil, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_bg_color(btn_pause, UI_COL_ACCENT, 0);
            lv_obj_set_style_text_color(btn_pause, UI_COL_ON_ACC, 0);
        } else {
            lv_obj_add_flag(pause_veil, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_local_style_prop(btn_pause, LV_STYLE_BG_COLOR, 0);
            lv_obj_remove_local_style_prop(btn_pause, LV_STYLE_TEXT_COLOR, 0);
        }
    }
    if (playing)
        lv_obj_remove_state(btn_pause, LV_STATE_DISABLED);
    else
        lv_obj_add_state(btn_pause, LV_STATE_DISABLED);
}

void scr_radio_refresh(void)
{
    char buf[48];
    struct tm t;
    clock_now(&t);
    if (clock_is_set()) {
        snprintf(buf, sizeof(buf), "%02d:%02d", t.tm_hour, t.tm_min);
        ui_set_text(lbl_clock, buf);
        snprintf(buf, sizeof(buf), "%s %d %s", ui_day_short[t.tm_wday], t.tm_mday, ui_month_short[t.tm_mon]);
        ui_set_text(lbl_date, buf);
    } else {
        ui_set_text(lbl_clock, "--:--");
        ui_set_text(lbl_date, "heure inconnue");
    }
    ui_next_alarm_text(buf, sizeof(buf), true);
    ui_set_text(lbl_alarm, buf);
    bool timer = ui_timer_widget_refresh(timer_w);
    if (timer != lv_obj_has_flag(lbl_date, LV_OBJ_FLAG_HIDDEN)) {
        if (timer) {
            lv_obj_add_flag(lbl_date, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(lbl_alarm, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(lbl_date, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(lbl_alarm, LV_OBJ_FLAG_HIDDEN);
        }
    }

    refresh_signal();
    settings_t *s = settings_get();
    if (!lv_obj_has_state(slider_vol, LV_STATE_PRESSED)) {
        lv_slider_set_range(slider_vol, 0, s->volume_max);
        lv_slider_set_value(slider_vol, s->volume, LV_ANIM_OFF);
    }
    ui_set_text(lbl_vol_icon, s->volume == 0 ? LV_SYMBOL_MUTE
                : s->volume < 50 ? LV_SYMBOL_VOLUME_MID : LV_SYMBOL_VOLUME_MAX);

    refresh_slide();
    refresh_programme();
    refresh_timeshift();

    for (int i = 0; i < UI_PRESETS; i++) {
        const station_t *st = stations_find(s->presets[i]);
        const char *name = st ? st->label : "—";
        if (strcmp(lv_label_get_text(lbl_preset[i]), name) != 0) {
            lv_obj_set_style_text_font(lbl_preset[i], preset_font(name, (UI_W - 2 * UI_PAD - (UI_PRESETS - 1) * 8) / UI_PRESETS - 12), 0);
            lv_label_set_text(lbl_preset[i], name);
        }
        lv_obj_set_style_text_color(lbl_preset[i], st ? UI_COL_TEXT : UI_COL_FAINT, 0);
        bool cur = st && st->sid == ui_rs.sid;
        lv_obj_set_style_border_width(btn_preset[i], cur ? 2 : 0, 0);
    }

    uint32_t left = app_timer_remaining_s();
    if (left)
        snprintf(buf, sizeof(buf), "%lu:%02lu", (unsigned long)(left / 60), (unsigned long)(left % 60));
    else
        snprintf(buf, sizeof(buf), "Minuteur");
    ui_set_text(lbl_timer, buf);
    lv_obj_set_style_text_color(btn_timer, left ? UI_COL_ACCENT : UI_COL_TEXT, 0);
}
