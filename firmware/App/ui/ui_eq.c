/* Égaliseur du haut-parleur : fenêtre ouverte depuis Réglages › Son. Six préréglages, « Graves » et
 * « Aigus », le renfort à bas volume, et la courbe de la correction appliquée (eq.h). Chaque geste
 * s'entend aussitôt et s'enregistre. */
#include <math.h>
#include <stdio.h>

#include "eq.h"
#include "settings.h"
#include "ui_priv.h"

#define COLS 3
#define BTN_GAP 12
#define BTN_W ((UI_CONTENT_W - (COLS - 1) * BTN_GAP) / COLS)
#define BTN_H 46
#define GRAPH_Y 138
#define GRAPH_H 104
#define GRAPH_PTS 64
#define GRAPH_DB 12             /* la courbe couvre de -12 à +12 dB */
#define GRAPH_F0 40.0f
#define GRAPH_F1 16000.0f
#define TONE_Y 256
#define TONE_W ((UI_CONTENT_W - 32) / 2)
#define MAX_PRESETS 8

static lv_obj_t *win;           /* contenu de la fenêtre, NULL si fermée */
static lv_obj_t *btn_preset[MAX_PRESETS], *lbl_hint, *curve;
static lv_obj_t *sl_bass, *sl_treble, *lbl_bass, *lbl_treble, *sw_loud;
static lv_point_precise_t pts[GRAPH_PTS];
static uint8_t shown_volume;

static eq_user_t user(void)
{
    const settings_t *s = settings_get();
    return (eq_user_t){s->eq_preset, s->eq_bass, s->eq_treble, s->eq_loudness != 0};
}

static int32_t graph_x(float f)
{
    return (int32_t)lroundf((float)(UI_CONTENT_W - 1) * logf(f / GRAPH_F0) / logf(GRAPH_F1 / GRAPH_F0));
}

static void redraw(void)
{
    const settings_t *s = settings_get();
    char buf[48];
    for (uint8_t i = 0; i < eq_preset_count() && i < MAX_PRESETS; i++) {
        if (i == s->eq_preset)
            lv_obj_add_state(btn_preset[i], LV_STATE_CHECKED);
        else
            lv_obj_remove_state(btn_preset[i], LV_STATE_CHECKED);
    }
    ui_set_text(lbl_hint, eq_preset_hint(s->eq_preset));
    snprintf(buf, sizeof buf, "Graves  %+d dB", s->eq_bass);
    ui_set_text(lbl_bass, s->eq_bass ? buf : "Graves  0 dB");
    snprintf(buf, sizeof buf, "Aigus  %+d dB", s->eq_treble);
    ui_set_text(lbl_treble, s->eq_treble ? buf : "Aigus  0 dB");

    eq_user_t u = user();
    shown_volume = ui_rs.volume;
    for (int i = 0; i < GRAPH_PTS; i++) {
        float f = GRAPH_F0 * powf(GRAPH_F1 / GRAPH_F0, (float)i / (GRAPH_PTS - 1));
        float db = eq_response_db(&u, shown_volume, f);
        if (db > GRAPH_DB) db = GRAPH_DB;
        if (db < -GRAPH_DB) db = -GRAPH_DB;
        pts[i].x = graph_x(f);
        pts[i].y = (int32_t)lroundf((float)(GRAPH_H - 1) * (0.5f - db / (2.0f * GRAPH_DB)));
    }
    lv_line_set_points(curve, pts, GRAPH_PTS);
}

static void changed(void)
{
    settings_save();
    radio_eq_update();
    redraw();
}

static void preset_cb(lv_event_t *e)
{
    settings_get()->eq_preset = (uint8_t)(uintptr_t)lv_event_get_user_data(e);
    changed();
}

static void tone_cb(lv_event_t *e)
{
    lv_obj_t *sl = lv_event_get_target_obj(e);
    int8_t v = (int8_t)lv_slider_get_value(sl);
    if (sl == sl_bass)
        settings_get()->eq_bass = v;
    else
        settings_get()->eq_treble = v;
    changed();
}

static void loud_cb(lv_event_t *e)
{
    settings_get()->eq_loudness = lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED);
    changed();
}

static void closed_cb(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) == win)
        win = NULL;
}

static lv_obj_t *rule(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_style_bg_color(o, UI_COL_LINE, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *tone_slider(int32_t x, lv_obj_t **label)
{
    *label = ui_label(win, "", &ui_font_20, UI_COL_TEXT);
    lv_obj_set_pos(*label, x, TONE_Y);
    lv_obj_t *s = lv_slider_create(win);
    ui_style_slider(s);
    lv_slider_set_range(s, -EQ_TONE_MAX, EQ_TONE_MAX);
    lv_slider_set_mode(s, LV_SLIDER_MODE_SYMMETRICAL);      /* la barre part du milieu, 0 dB */
    lv_obj_set_size(s, TONE_W - 2 * UI_SLIDER_MARGIN, 12);
    lv_obj_set_pos(s, x + UI_SLIDER_MARGIN, TONE_Y + 40);
    lv_obj_add_event_cb(s, tone_cb, LV_EVENT_VALUE_CHANGED, NULL);
    return s;
}

void ui_eq_open(void)
{
    win = ui_modal_open("Égaliseur");
    lv_obj_add_event_cb(win, closed_cb, LV_EVENT_DELETE, NULL);

    for (uint8_t i = 0; i < eq_preset_count() && i < MAX_PRESETS; i++) {
        lv_obj_t *b = ui_btn(win, eq_preset_name(i), &ui_font_20, preset_cb, (void *)(uintptr_t)i);
        ui_btn_set_checked_style(b);
        lv_obj_set_size(b, BTN_W, BTN_H);
        lv_obj_set_pos(b, (i % COLS) * (BTN_W + BTN_GAP), (i / COLS) * (BTN_H + 8));
        btn_preset[i] = b;
    }
    lbl_hint = ui_label(win, "", &ui_font_16, UI_COL_DIM);
    lv_obj_set_pos(lbl_hint, 0, 2 * (BTN_H + 8) + 2);

    /* Courbe de la correction, de 40 Hz à 16 kHz : repères à 0 dB, 100 Hz, 1 kHz et 10 kHz */
    lv_obj_t *g = lv_obj_create(win);
    lv_obj_remove_style_all(g);
    lv_obj_set_size(g, UI_CONTENT_W, GRAPH_H);
    lv_obj_set_pos(g, 0, GRAPH_Y);
    lv_obj_set_style_bg_color(g, UI_COL_PANEL, 0);
    lv_obj_set_style_bg_opa(g, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g, 8, 0);
    lv_obj_set_style_clip_corner(g, true, 0);
    lv_obj_remove_flag(g, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    rule(g, 0, GRAPH_H / 2, UI_CONTENT_W, 1);
    static const struct { float f; const char *name; } marks[] = {{100, "100 Hz"}, {1000, "1 kHz"}, {10000, "10 kHz"}};
    for (unsigned i = 0; i < sizeof marks / sizeof marks[0]; i++) {
        int32_t x = graph_x(marks[i].f);
        rule(g, x, 0, 1, GRAPH_H);
        lv_obj_t *l = ui_label(g, marks[i].name, &ui_font_16, UI_COL_FAINT);
        lv_obj_set_pos(l, x + 6, GRAPH_H - 22);
    }
    lv_obj_t *l = ui_label(g, "0 dB", &ui_font_16, UI_COL_FAINT);
    lv_obj_set_pos(l, 8, GRAPH_H / 2 - 22);
    curve = lv_line_create(g);
    lv_obj_set_style_line_color(curve, UI_COL_ACCENT, 0);
    lv_obj_set_style_line_width(curve, 3, 0);
    lv_obj_set_style_line_rounded(curve, true, 0);

    sl_bass = tone_slider(0, &lbl_bass);
    sl_treble = tone_slider(TONE_W + 32, &lbl_treble);

    l = ui_label(win, "Renfort à bas volume", &ui_font_20, UI_COL_TEXT);
    lv_obj_set_pos(l, 0, 330);
    l = ui_label(win, "Relève graves et aigus quand le volume est faible.", &ui_font_16, UI_COL_FAINT);
    lv_obj_set_pos(l, 0, 360);
    sw_loud = lv_switch_create(win);
    ui_style_switch(sw_loud);
    lv_obj_align(sw_loud, LV_ALIGN_TOP_RIGHT, 0, 334);
    lv_obj_add_event_cb(sw_loud, loud_cb, LV_EVENT_VALUE_CHANGED, NULL);

    const settings_t *s = settings_get();
    lv_slider_set_value(sl_bass, s->eq_bass, LV_ANIM_OFF);
    lv_slider_set_value(sl_treble, s->eq_treble, LV_ANIM_OFF);
    if (s->eq_loudness)
        lv_obj_add_state(sw_loud, LV_STATE_CHECKED);
    redraw();
}

bool ui_eq_shown(void)
{
    return win != NULL;
}

/* Le renfort à bas volume suit le volume : la courbe aussi, si on le tourne fenêtre ouverte */
void ui_eq_tick(void)
{
    if (win && settings_get()->eq_loudness && ui_rs.volume != shown_volume)
        redraw();
}
