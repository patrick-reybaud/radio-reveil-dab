/* Minuteur de cuisine : réglage par molettes, temps restant avec − et +, alerte de fin. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "settings.h"
#include "ui_priv.h"

#define STEP_S 60   /* pas des boutons − et + */

static void fmt_left(char *buf, size_t n, uint32_t s)
{
    snprintf(buf, n, "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
}

/* − retire une minute sans jamais arrêter le minuteur ; + en ajoute une */
static void adjust(int dir)
{
    uint32_t left = app_timer_remaining_s();
    if (dir < 0 && left <= STEP_S)
        return;
    app_timer_add(dir * STEP_S);
}

/* --- Fenêtre : minuteur en cours ---------------------------------------- */

static lv_obj_t *lbl_running;   /* NULL quand la fenêtre est fermée */

static void label_deleted_cb(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) == lbl_running)
        lbl_running = NULL;
}

static void minus_cb(lv_event_t *e)
{
    (void)e;
    adjust(-1);
    ui_timer_tick();
}

static void plus_cb(lv_event_t *e)
{
    (void)e;
    adjust(1);
    ui_timer_tick();
}

static void stop_cb(lv_event_t *e)
{
    (void)e;
    app_timer_start(0);
    ui_modal_close();
    ui_toast("Minuteur arrêté");
}

static void setup_popup(void);

static void change_cb(lv_event_t *e)
{
    (void)e;
    setup_popup();
}

#define BTN_ROW_H 96        /* rangée de boutons en bas des fenêtres du minuteur */

static void running_popup(void)
{
    lv_obj_t *c = ui_modal_open(UI_SYM_TIMER "  Minuteur");
    /* Temps restant en grand, encadré par − et + ; la rangée du bas pour arrêter ou changer */
    const int32_t mid = (UI_CONTENT_H - BTN_ROW_H - UI_PAD) / 2;
    lv_obj_t *b = ui_btn(c, LV_SYMBOL_MINUS, &ui_font_36, minus_cb, NULL);
    lv_obj_set_size(b, 120, 150);
    lv_obj_align(b, LV_ALIGN_LEFT_MID, 0, mid - UI_CONTENT_H / 2);
    b = ui_btn(c, LV_SYMBOL_PLUS, &ui_font_36, plus_cb, NULL);
    lv_obj_set_size(b, 120, 150);
    lv_obj_align(b, LV_ALIGN_RIGHT_MID, 0, mid - UI_CONTENT_H / 2);
    lbl_running = ui_label(c, "", &ui_font_clock170, UI_COL_ACCENT);
    lv_obj_align(lbl_running, LV_ALIGN_CENTER, 0, mid - UI_CONTENT_H / 2 - 14);
    lv_obj_add_event_cb(lbl_running, label_deleted_cb, LV_EVENT_DELETE, NULL);
    lv_obj_t *hint = ui_label(c, "− / +  1 minute", &ui_font_16, UI_COL_FAINT);
    lv_obj_align(hint, LV_ALIGN_TOP_MID, 0, mid + 84);

    const int32_t w = (UI_CONTENT_W - UI_PAD) / 2;
    b = ui_btn(c, LV_SYMBOL_STOP "  Arrêter", &ui_font_28, stop_cb, NULL);
    lv_obj_set_size(b, w, BTN_ROW_H);
    lv_obj_align(b, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_set_style_bg_color(b, UI_COL_RED, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0xA8322C), LV_STATE_PRESSED);
    lv_obj_set_style_text_color(b, lv_color_white(), 0);
    b = ui_btn(c, LV_SYMBOL_EDIT "  Autre durée", &ui_font_28, change_cb, NULL);
    lv_obj_set_size(b, w, BTN_ROW_H);
    lv_obj_align(b, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
    ui_timer_tick();
}

/* --- Fenêtre : réglage --------------------------------------------------- */

static lv_obj_t *roll_min, *roll_sec;

static void start(uint32_t seconds)
{
    if (!seconds)
        return;
    app_timer_start(seconds);
    ui_modal_close();
    char msg[48], t[16];
    fmt_left(t, sizeof t, seconds);
    snprintf(msg, sizeof msg, UI_SYM_TIMER "  Minuteur : %s", t);
    ui_toast(msg);
}

static void start_cb(lv_event_t *e)
{
    (void)e;
    start(lv_roller_get_selected(roll_min) * 60u + lv_roller_get_selected(roll_sec) * 5u);
}

static void preset_cb(lv_event_t *e)
{
    start((uint32_t)(uintptr_t)lv_event_get_user_data(e) * 60u);
}

#define ROLL_W 130
#define ROLL_GAP 40         /* place du « : » entre les deux molettes */
#define PRESET_GAP 16

static lv_obj_t *roller(lv_obj_t *parent, const char *opts, uint32_t sel, int32_t h)
{
    lv_obj_t *r = lv_roller_create(parent);
    lv_roller_set_options(r, opts, LV_ROLLER_MODE_INFINITE);
    ui_style_roller(r, &ui_font_36);
    lv_obj_set_size(r, ROLL_W, h);
    lv_roller_set_selected(r, sel, LV_ANIM_OFF);
    return r;
}

static void setup_popup(void)
{
    static char mins[100 * 3], secs[12 * 3];
    if (!mins[0]) {
        char *p = mins;
        for (int i = 0; i < 100; i++)
            p += sprintf(p, i ? "\n%02d" : "%02d", i);
        p = secs;
        for (int i = 0; i < 60; i += 5)
            p += sprintf(p, i ? "\n%02d" : "%02d", i);
    }
    lv_obj_t *c = ui_modal_open(UI_SYM_TIMER "  Minuteur");

    /* À droite, les durées courantes (un appui démarre) sur 2 colonnes × 3 rangées. À gauche,
     * les molettes min : s au-dessus de Démarrer, de la même largeur et à la même hauteur que
     * la dernière rangée. */
    const int32_t left_w = 2 * ROLL_W + ROLL_GAP;
    const int32_t grid_x = left_w + 2 * PRESET_GAP;
    const int32_t pw = (UI_CONTENT_W - grid_x - PRESET_GAP) / 2;
    const int32_t ph = (UI_CONTENT_H - 2 * PRESET_GAP) / 3;
    static const int presets[] = { 1, 3, 5, 10, 15, 30 };
    lv_obj_t *b;
    for (int i = 0; i < 6; i++) {
        char txt[12];
        snprintf(txt, sizeof txt, "%d min", presets[i]);
        b = ui_btn(c, txt, &ui_font_28, preset_cb, (void *)(uintptr_t)presets[i]);
        lv_obj_set_size(b, pw, ph);
        lv_obj_set_pos(b, grid_x + (i % 2) * (pw + PRESET_GAP), (i / 2) * (ph + PRESET_GAP));
    }

    b = ui_btn(c, LV_SYMBOL_PLAY "  Démarrer", &ui_font_28, start_cb, NULL);
    lv_obj_set_size(b, left_w, ph);
    lv_obj_align(b, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_set_style_bg_color(b, UI_COL_ACCENT, 0);
    lv_obj_set_style_text_color(b, UI_COL_ON_ACC, 0);

    const int32_t label_h = 24, roll_h = UI_CONTENT_H - ph - PRESET_GAP - label_h - 8;
    uint8_t last = settings_get()->timer_min;
    roll_min = roller(c, mins, last ? last : 5, roll_h);
    lv_obj_set_pos(roll_min, 0, label_h);
    roll_sec = roller(c, secs, 0, roll_h);
    lv_obj_set_pos(roll_sec, ROLL_W + ROLL_GAP, label_h);
    lv_obj_t *colon = ui_label(c, ":", &ui_font_36, UI_COL_ACCENT);
    lv_obj_align_to(colon, roll_min, LV_ALIGN_OUT_RIGHT_MID, (ROLL_GAP - lv_obj_get_width(colon)) / 2, 0);
    lv_obj_t *l = ui_label(c, "min", &ui_font_16, UI_COL_DIM);
    lv_obj_align_to(l, roll_min, LV_ALIGN_OUT_TOP_MID, 0, -4);
    l = ui_label(c, "s", &ui_font_16, UI_COL_DIM);
    lv_obj_align_to(l, roll_sec, LV_ALIGN_OUT_TOP_MID, 0, -4);
}

void ui_timer_popup(void)
{
    if (app_timer_remaining_s())
        running_popup();
    else
        setup_popup();
}

/* --- Widget « − ⏱ 04:32 + » ---------------------------------------------- */

static void widget_open_cb(lv_event_t *e)
{
    (void)e;
    ui_timer_popup();
}

lv_obj_t *ui_timer_widget(lv_obj_t *parent, const lv_font_t *font, int32_t h)
{
    lv_obj_t *w = lv_obj_create(parent);
    lv_obj_remove_style_all(w);
    lv_obj_set_size(w, LV_SIZE_CONTENT, h);
    lv_obj_remove_flag(w, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(w, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(w, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(w, 8, 0);

    lv_obj_t *b = ui_btn(w, LV_SYMBOL_MINUS, &ui_font_20, minus_cb, NULL);
    lv_obj_set_size(b, h + 8, h);
    b = ui_btn(w, NULL, NULL, widget_open_cb, NULL);
    lv_obj_set_size(b, LV_SIZE_CONTENT, h);
    lv_obj_set_style_pad_hor(b, 14, 0);
    lv_obj_t *l = ui_label(b, "", font, UI_COL_ACCENT);
    lv_obj_center(l);
    b = ui_btn(w, LV_SYMBOL_PLUS, &ui_font_20, plus_cb, NULL);
    lv_obj_set_size(b, h + 8, h);
    lv_obj_add_flag(w, LV_OBJ_FLAG_HIDDEN);
    return w;
}

bool ui_timer_widget_refresh(lv_obj_t *w)
{
    uint32_t left = app_timer_remaining_s();
    ui_set_hidden(w, !left);    /* appelée à chaque rafraîchissement : sans redessin si rien ne change */
    if (!left)
        return false;
    char t[16], buf[32];
    fmt_left(t, sizeof t, left);
    snprintf(buf, sizeof buf, UI_SYM_TIMER "  %s", t);
    ui_set_text(lv_obj_get_child(lv_obj_get_child(w, 1), 0), buf);
    return true;
}

/* --- Alerte de fin -------------------------------------------------------- */

/* Plein écran dans l'esprit de l'écran de sonnerie : un réveil dessiné dont le marteau frappe
 * les cloches, un cadre ambre qui bat, ARRÊTER en rouge. À l'arrêt, le marteau s'amortit,
 * puis l'alerte s'efface en fondu. */

#define ALERT_STOP_H 104
#define PANEL_H (UI_H - ALERT_STOP_H - 3 * UI_PAD)
#define FRAME_M 14              /* marge autour du cadre pour l'onde du battement */
#define FRAME_STRIP (FRAME_M + 20)
#define HAMMER_PERIOD_MS 170    /* aller-retour du marteau */
#define BEAT_PERIOD_MS 1100     /* battement du cadre (double, comme un cœur) */
#define DAMP_MS 450             /* constante de temps de l'amortissement */
#define DAMP_END_MS 1700        /* durée de l'amortissement avant le fondu */
#define FADE_MS 260

/* Dessin du réveil, coordonnées relatives au centre du cadran */
#define CLK_W 300
#define CLK_H 250
#define CLK_CX (CLK_W / 2)
#define CLK_CY 144
#define FACE_R 75
#define BELL_R 36
#define BELL_DEG 40.0f          /* position des cloches, de part et d'autre de la verticale */
#define HAMMER_PIVOT (FACE_R - 2)
#define HAMMER_L 42
#define HAMMER_BALL 10

#define DEG(x) ((x) * 0.017453293f)
#define COL_FACE lv_color_hex(0x262011)
#define COL_STOP_DONE lv_color_hex(0x6B2A26)

static struct {
    lv_obj_t *root, *frame, *clock, *btn;
    lv_timer_t *timer;
    uint32_t t0, stop_t;    /* stop_t : début de l'amortissement, 0 = sonne */
    float hit_deg;          /* angle où la boule touche une cloche */
    float amp;              /* enveloppe du mouvement, 1 = sonne */
    float hammer;           /* position du marteau, −1 (cloche gauche) … 1 (cloche droite) */
    float beat, ripple;     /* battement du cadre 0…1, onde 0…1 (0 = pas d'onde) */
    bool fading;
} al;

typedef struct { float x, y; } pt_t;

/* Point du dessin (repère du cadran) tourné de l'angle de secousse, en coordonnées écran */
static pt_t clk_pt(const lv_area_t *a, float x, float y, float s, float c)
{
    return (pt_t){ a->x1 + CLK_CX + x * c - y * s, a->y1 + CLK_CY + x * s + y * c };
}

static pt_t polar(float r, float deg)
{
    return (pt_t){ r * cosf(DEG(deg)), r * sinf(DEG(deg)) };
}

static void draw_line(lv_layer_t *layer, pt_t p1, pt_t p2, int32_t w, lv_color_t col, lv_opa_t opa)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.p1.x = (int32_t)lroundf(p1.x);
    d.p1.y = (int32_t)lroundf(p1.y);
    d.p2.x = (int32_t)lroundf(p2.x);
    d.p2.y = (int32_t)lroundf(p2.y);
    d.width = w;
    d.color = col;
    d.opa = opa;
    d.round_start = d.round_end = 1;
    lv_draw_line(layer, &d);
}

/* Arc (width < r) ou demi-disque plein (width = r), angles en degrés, 0 = droite, sens horaire */
static void draw_arc(lv_layer_t *layer, pt_t c, int32_t r, float from, float to, int32_t w,
                     lv_color_t col, lv_opa_t opa)
{
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center.x = (int32_t)lroundf(c.x);
    d.center.y = (int32_t)lroundf(c.y);
    d.radius = (uint16_t)r;
    d.start_angle = (int32_t)lroundf(from + 720.0f) % 360;
    d.end_angle = (int32_t)lroundf(to + 720.0f) % 360;
    d.width = w;
    d.color = col;
    d.opa = opa;
    d.rounded = w < r;
    lv_draw_arc(layer, &d);
}

static void draw_disc(lv_layer_t *layer, pt_t c, int32_t r, lv_color_t fill, int32_t border, lv_color_t bcol)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = LV_RADIUS_CIRCLE;
    d.bg_color = fill;
    d.border_width = border;
    d.border_color = bcol;
    lv_area_t a = { (int32_t)lroundf(c.x) - r, (int32_t)lroundf(c.y) - r,
                    (int32_t)lroundf(c.x) + r, (int32_t)lroundf(c.y) + r };
    lv_draw_rect(layer, &d, &a);
}

static pt_t hammer_ball(float deg)
{
    return (pt_t){ HAMMER_L * sinf(DEG(deg)), -HAMMER_PIVOT - HAMMER_L * cosf(DEG(deg)) };
}

/* Angle du marteau au contact d'une cloche (boule tangente au dôme) */
static float hammer_hit_deg(void)
{
    pt_t b = polar(FACE_R + 2, -90.0f + BELL_DEG);
    float deg = 0;
    while (deg < 80.0f) {
        pt_t h = hammer_ball(deg);
        if (hypotf(h.x - b.x, h.y - b.y) <= BELL_R + HAMMER_BALL)
            break;
        deg += 0.25f;
    }
    return deg;
}

static void clock_draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_current_target_obj(e), &a);
    float th = al.hammer * al.hit_deg;
    /* Secousse : le réveil recule à chaque coup */
    float sh = DEG(-0.12f * th), s = sinf(sh), c = cosf(sh);
    pt_t o = { 0, 0 };
#define P(p) clk_pt(&a, (p).x, (p).y, s, c)

    /* Pieds */
    for (int side = -1; side <= 1; side += 2) {
        float d = 90.0f - side * 42.0f;
        draw_line(layer, P(polar(FACE_R - 6, d)), P(polar(FACE_R + 22, d)), 11, UI_COL_ACCENT, LV_OPA_COVER);
    }
    /* Cloches, et ondes sonores autour de celle que le marteau vient de frapper */
    for (int side = -1; side <= 1; side += 2) {
        float d = -90.0f + side * BELL_DEG, rot = sh * 57.29578f;
        pt_t b = polar(FACE_R + 2, d);
        draw_arc(layer, P(b), BELL_R, d - 90 + rot, d + 90 + rot, BELL_R, UI_COL_ACCENT, LV_OPA_COVER);
        pt_t k = polar(FACE_R + 2 + BELL_R + 2, d);
        draw_disc(layer, P(k), 6, UI_COL_ACCENT, 0, UI_COL_ACCENT);
        float hit = al.hammer * side;
        if (hit > 0.55f) {
            lv_opa_t opa = (lv_opa_t)(255 * al.amp * (hit - 0.55f) / 0.45f);
            for (int i = 1; i <= 2; i++)
                draw_arc(layer, P(b), BELL_R + 6 + 11 * i, d - 32 + rot, d + 32 + rot, 4,
                         UI_COL_ACCENT, (lv_opa_t)(opa * (3 - i) / 2));
        }
    }
    /* Marteau (le pied de la tige passe sous le cadran) */
    pt_t ball = hammer_ball(th);
    draw_line(layer, P(((pt_t){ 0, -HAMMER_PIVOT + 14 })), P(ball), 6, UI_COL_TEXT, LV_OPA_COVER);
    draw_disc(layer, P(ball), HAMMER_BALL, UI_COL_TEXT, 0, UI_COL_TEXT);
    /* Cadran, repères et aiguilles à 10 h 10 */
    draw_disc(layer, P(o), FACE_R, COL_FACE, 9, UI_COL_ACCENT);
    for (int i = 0; i < 12; i++) {
        float d = i * 30.0f;
        bool q = i % 3 == 0;
        draw_line(layer, P(polar(FACE_R - 16, d)), P(polar(FACE_R - (q ? 26 : 20), d)), q ? 5 : 3,
                  q ? UI_COL_TEXT : UI_COL_DIM, LV_OPA_COVER);
    }
    draw_line(layer, P(o), P(polar(32, -150)), 7, UI_COL_TEXT, LV_OPA_COVER);
    draw_line(layer, P(o), P(polar(46, -30)), 5, UI_COL_TEXT, LV_OPA_COVER);
    draw_disc(layer, P(o), 7, UI_COL_ACCENT, 0, UI_COL_ACCENT);
#undef P
}

/* Cadre : bordure ambre qui s'épaissit à chaque battement et onde qui s'en éloigne */
static void frame_draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_current_target_obj(e), &a);
    lv_area_t in = { a.x1 + FRAME_M, a.y1 + FRAME_M, a.x2 - FRAME_M, a.y2 - FRAME_M };
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_opa = LV_OPA_TRANSP;
    d.border_color = UI_COL_ACCENT;
    if (al.ripple > 0) {
        int32_t grow = (int32_t)(2 + (FRAME_M - 4) * al.ripple);
        lv_area_t r = { in.x1 - grow, in.y1 - grow, in.x2 + grow, in.y2 + grow };
        d.radius = 24 + grow;
        d.border_width = 3;
        d.border_opa = (lv_opa_t)(170 * (1.0f - al.ripple) * al.amp);
        lv_draw_rect(layer, &d, &r);
    }
    d.radius = 24;
    d.border_width = 2 + (int32_t)lroundf(7 * al.beat * al.amp);
    d.border_opa = LV_OPA_COVER;
    lv_draw_rect(layer, &d, &in);
}

/* Seules les bandes du cadre changent : inutile de redessiner tout le panneau */
static void frame_invalidate(void)
{
    lv_area_t a, s;
    lv_obj_get_coords(al.frame, &a);
    s = (lv_area_t){ a.x1, a.y1, a.x2, a.y1 + FRAME_STRIP };
    lv_obj_invalidate_area(al.frame, &s);
    s = (lv_area_t){ a.x1, a.y2 - FRAME_STRIP, a.x2, a.y2 };
    lv_obj_invalidate_area(al.frame, &s);
    s = (lv_area_t){ a.x1, a.y1, a.x1 + FRAME_STRIP, a.y2 };
    lv_obj_invalidate_area(al.frame, &s);
    s = (lv_area_t){ a.x2 - FRAME_STRIP, a.y1, a.x2, a.y2 };
    lv_obj_invalidate_area(al.frame, &s);
}

/* Montée rapide puis décroissance : un « coup » du battement */
static float pulse(int32_t ms)
{
    if (ms < 0)
        return 0;
    if (ms < 50)
        return ms / 50.0f;
    return expf(-(ms - 50) / 120.0f);
}

static void alert_fade_cb(void *obj, int32_t v)
{
    lv_obj_set_style_opa(obj, (lv_opa_t)v, 0);
}

static void alert_deleted(lv_anim_t *a)
{
    (void)a;
    lv_timer_delete(al.timer);
    lv_obj_delete(al.root);
    al.root = NULL;
}

static void alert_anim_cb(lv_timer_t *t)
{
    (void)t;
    uint32_t now = lv_tick_get(), el = now - al.t0;
    if (al.stop_t) {
        uint32_t since = now - al.stop_t;
        al.amp = expf(-(float)since / DAMP_MS);
        if (since > DAMP_END_MS && !al.fading) {
            al.fading = true;
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, al.root);
            lv_anim_set_values(&a, LV_OPA_COVER, LV_OPA_TRANSP);
            lv_anim_set_exec_cb(&a, alert_fade_cb);
            lv_anim_set_duration(&a, FADE_MS);
            lv_anim_set_completed_cb(&a, alert_deleted);
            lv_anim_start(&a);
        }
    }
    /* Sinus écrêté : la boule marque un temps contre chaque cloche, comme si elle rebondissait */
    float v = 1.3f * sinf(6.2831853f * (float)el / HAMMER_PERIOD_MS);
    al.hammer = (v > 1 ? 1 : v < -1 ? -1 : v) * al.amp;
    int32_t b = (int32_t)(el % BEAT_PERIOD_MS);
    al.beat = pulse(b) + 0.6f * pulse(b - 230);
    al.ripple = b < 650 ? b / 650.0f : 0;
    lv_obj_invalidate(al.clock);
    frame_invalidate();
}

static void alert_stop(void)
{
    if (!al.root || al.stop_t)
        return;
    al.stop_t = lv_tick_get();
    lv_obj_add_state(al.btn, LV_STATE_DISABLED);
}

static void alert_stop_cb(lv_event_t *e)
{
    (void)e;
    app_timer_dismiss();
    alert_stop();
}

static void alert_open(void)
{
    ui_modal_close();
    memset(&al, 0, sizeof al);
    al.t0 = lv_tick_get();
    al.amp = 1;
    al.hit_deg = hammer_hit_deg();

    /* Fond plein écran : absorbe les touchers destinés à l'écran dessous */
    al.root = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(al.root);
    lv_obj_set_size(al.root, UI_W, UI_H);
    lv_obj_set_style_bg_color(al.root, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(al.root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(al.root, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *panel = lv_obj_create(al.root);
    lv_obj_remove_style_all(panel);
    lv_obj_set_size(panel, UI_W - 2 * UI_PAD, PANEL_H);
    lv_obj_set_pos(panel, UI_PAD, UI_PAD);
    lv_obj_set_style_radius(panel, 24, 0);
    lv_obj_set_style_bg_color(panel, lv_color_hex(0x1A1608), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_remove_flag(panel, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    al.clock = lv_obj_create(panel);
    lv_obj_remove_style_all(al.clock);
    lv_obj_set_size(al.clock, CLK_W, CLK_H);
    lv_obj_align(al.clock, LV_ALIGN_TOP_MID, 0, 6);
    lv_obj_remove_flag(al.clock, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(al.clock, clock_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_t *l = ui_label(panel, "Minuteur terminé", &ui_font_36, UI_COL_TEXT);
    lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, -18);

    al.frame = lv_obj_create(al.root);
    lv_obj_remove_style_all(al.frame);
    lv_obj_set_size(al.frame, UI_W - 2 * UI_PAD + 2 * FRAME_M, PANEL_H + 2 * FRAME_M);
    lv_obj_set_pos(al.frame, UI_PAD - FRAME_M, UI_PAD - FRAME_M);
    lv_obj_remove_flag(al.frame, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(al.frame, frame_draw_cb, LV_EVENT_DRAW_MAIN, NULL);

    al.btn = ui_btn(al.root, LV_SYMBOL_STOP "   ARRÊTER", &ui_font_36, alert_stop_cb, NULL);
    lv_obj_set_size(al.btn, UI_W - 2 * UI_PAD, ALERT_STOP_H);
    lv_obj_align(al.btn, LV_ALIGN_BOTTOM_MID, 0, -UI_PAD);
    lv_obj_set_style_radius(al.btn, 24, 0);
    lv_obj_set_style_bg_color(al.btn, UI_COL_RED, 0);
    lv_obj_set_style_bg_color(al.btn, lv_color_hex(0xA8322C), LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(al.btn, COL_STOP_DONE, LV_STATE_DISABLED);
    lv_obj_set_style_text_color(al.btn, lv_color_white(), 0);
    lv_obj_set_style_text_color(al.btn, lv_color_hex(0xE8B4AE), LV_STATE_DISABLED);

    al.timer = lv_timer_create(alert_anim_cb, LV_DEF_REFR_PERIOD, NULL);
    alert_anim_cb(NULL);
}

static void alert_update(void)
{
    bool ringing = app_timer_ringing();
    if (ringing && !al.root) {
        alert_open();
    } else if (ringing && al.stop_t && !al.fading) {
        al.stop_t = 0;          /* sonne de nouveau pendant l'amortissement */
        al.amp = 1;
        lv_obj_remove_state(al.btn, LV_STATE_DISABLED);
    } else if (!ringing) {
        alert_stop();           /* arrêté ailleurs : bouton Wakeup, joystick, fin des 5 min */
    }
}

void ui_timer_tick(void)
{
    alert_update();
    if (lbl_running) {
        uint32_t left = app_timer_remaining_s();
        if (!left) {
            ui_modal_close();   /* fini ou arrêté ailleurs */
            lbl_running = NULL;
            return;
        }
        char t[16];
        fmt_left(t, sizeof t, left);
        ui_set_text(lbl_running, t);
    }
}
