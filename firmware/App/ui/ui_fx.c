/* Effets sur la radio : fenêtre ouverte par « Effets », sur l'écran principal (moteur : fx.h).
 *
 * À gauche, un disque : il tourne avec la bande, et la bande suit le doigt qu'on y pose (scratch).
 * À droite, la vitesse (×0,5 à ×2, la hauteur du son suit), la boucle (les dernières secondes
 * entendues tournent sans fin), la lecture à l'envers et le mode Ambient. « Son normal » remet tout
 * au neutre. Les effets continuent fenêtre fermée : le bouton « Effets » de l'écran principal dit
 * alors lequel est en route. Ils s'arrêtent d'eux-mêmes quand la radio s'éteint ou qu'un réveil sonne.
 */
#include <math.h>
#include <stdio.h>

#include "app.h"
#include "fx.h"
#include "ui_priv.h"

#define DISC 260                /* diamètre du disque */
#define DISC_X 2
#define HOLE_R 82               /* rayon du cercle des trois lumières, qui montrent la rotation */
#define DEAD_R 22               /* au centre, le doigt arrête le disque sans le faire tourner */
#define COL_X 300               /* colonne des réglages */
#define COL_W (UI_CONTENT_W - COL_X)
#define ROW_LOOP 112
#define ROW_MODE 184
#define ROW_DEPTH 256
#define ROW_RESET 328
#define LOOPS 5

static const uint16_t loop_ms[LOOPS] = {250, 500, 1000, 2000, 4000};
static const char *const loop_name[LOOPS] = {"¼ s", "½ s", "1 s", "2 s", "4 s"};

static lv_obj_t *win;           /* contenu de la fenêtre, NULL si fermée */
static lv_obj_t *disc, *hole[3], *dot;
static lv_obj_t *sl_speed, *lbl_speed, *lbl_limit, *btn_loop[LOOPS], *btn_rev, *btn_amb;
static lv_obj_t *sl_depth, *lbl_depth, *btn_reset, *lbl_state, *lbl_tape, *btn_live;
static lv_timer_t *spin;
static fx_status_t st;
static uint32_t seen_ends, msg_until;
/* Doigt sur le disque : angle du dernier point lu, reste de rotation non encore transmis */
static bool touching, have_angle;
static float last_angle, carry;
static uint32_t last_tick;

void ui_fx_label(char *buf, size_t n)
{
    fx_status_t s;
    fx_get(&s);
    if (s.ambient)
        snprintf(buf, n, "Ambient");
    else if (s.loop_set)
        snprintf(buf, n, "Boucle");
    else if (s.reverse)
        snprintf(buf, n, "Envers");
    else if (s.speed != 1000)
        snprintf(buf, n, "×%u,%02u", s.speed / 1000, s.speed % 1000 / 10);
    else
        buf[0] = 0;
}

bool ui_fx_shown(void)
{
    return win != NULL;
}

/* --- Disque ------------------------------------------------------------------------------- */

static void disc_draw(void)
{
    float a = (float)st.angle * (6.2831853f / FX_TURN_UNITS);
    for (int i = 0; i < 3; i++) {
        float b = a + (float)i * 2.0943951f;
        lv_obj_align(hole[i], LV_ALIGN_CENTER, (int32_t)lroundf(HOLE_R * cosf(b)), (int32_t)lroundf(HOLE_R * sinf(b)));
    }
    lv_obj_align(dot, LV_ALIGN_CENTER, (int32_t)lroundf(30.0f * cosf(a)), (int32_t)lroundf(30.0f * sinf(a)));
}

static void spin_cb(lv_timer_t *t)
{
    (void)t;
    if (!win)
        return;
    fx_get(&st);
    disc_draw();
}

/* Angle du doigt autour du centre du disque ; faux s'il est trop près du centre pour en avoir un */
static bool finger_angle(float *angle)
{
    lv_indev_t *indev = lv_indev_active();
    if (!indev)
        return false;
    lv_point_t p;
    lv_area_t a;
    lv_indev_get_point(indev, &p);
    lv_obj_get_coords(disc, &a);
    float dx = (float)(p.x - (a.x1 + a.x2) / 2), dy = (float)(p.y - (a.y1 + a.y2) / 2);
    if (dx * dx + dy * dy < DEAD_R * DEAD_R)
        return false;
    *angle = atan2f(dy, dx);    /* l'axe y descend : l'angle croît dans le sens des aiguilles */
    return true;
}

static void disc_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    float ang = 0.0f;
    bool ok = finger_angle(&ang);
    if (code == LV_EVENT_PRESSED) {
        touching = true;
        have_angle = ok;
        last_angle = ang;
        carry = 0.0f;
        last_tick = lv_tick_get();
        fx_scratch(true, 0, 0);
        lv_obj_set_style_border_color(disc, UI_COL_ACCENT, 0);
    } else if (code == LV_EVENT_PRESSING && touching) {
        uint32_t now = lv_tick_get(), dt = now - last_tick;
        if (!dt)
            return;
        last_tick = now;
        int32_t units = 0;
        if (ok && have_angle) {
            float d = ang - last_angle;
            if (d > 3.1415927f)
                d -= 6.2831853f;
            if (d < -3.1415927f)
                d += 6.2831853f;
            carry += d * (FX_TURN_UNITS / 6.2831853f);
            units = (int32_t)carry;
            carry -= (float)units;
        }
        have_angle = ok;
        last_angle = ang;
        fx_scratch(true, units, dt);
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        touching = false;
        fx_scratch(false, 0, 0);
        lv_obj_set_style_border_color(disc, UI_COL_LINE, 0);
    }
}

static lv_obj_t *circle(lv_obj_t *parent, int32_t d, lv_color_t color)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, d, d);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o, color, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_center(o);
    return o;
}

static void disc_build(void)
{
    disc = circle(win, DISC, UI_COL_PANEL);
    lv_obj_align(disc, LV_ALIGN_TOP_LEFT, DISC_X, 0);
    lv_obj_set_style_border_color(disc, UI_COL_LINE, 0);
    lv_obj_set_style_border_width(disc, 3, 0);
    /* Le doigt qui sort du disque en tournant ne lâche pas la bande ; le disque ne fait pas de son
     * de touche (ce n'est pas un bouton) */
    lv_obj_add_flag(disc, LV_OBJ_FLAG_CLICKABLE | UI_FLAG_DRAG);
    lv_obj_set_ext_click_area(disc, 8);
    lv_obj_add_event_cb(disc, disc_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(disc, disc_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(disc, disc_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(disc, disc_cb, LV_EVENT_PRESS_LOST, NULL);
    /* Deux sillons, puis les trois lumières et l'étiquette, qui tournent avec la bande */
    for (int i = 0; i < 2; i++) {
        lv_obj_t *ring = circle(disc, DISC - 26 - i * 14, UI_COL_PANEL);
        lv_obj_set_style_bg_opa(ring, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_color(ring, UI_COL_LINE, 0);
        lv_obj_set_style_border_width(ring, 1, 0);
    }
    for (int i = 0; i < 3; i++)
        hole[i] = circle(disc, 38, UI_COL_BG);
    lv_obj_t *label = circle(disc, 84, UI_COL_ACCENT);
    (void)label;
    dot = circle(disc, 10, UI_COL_ON_ACC);
    circle(disc, 14, UI_COL_BG);
}

/* --- Réglages ----------------------------------------------------------------------------- */

/* Curseur de -100 à +100 : une octave de part et d'autre de la vitesse normale */
static uint16_t speed_of(int32_t v)
{
    if (v > -5 && v < 5)
        return 1000;            /* cran au milieu */
    return (uint16_t)lroundf(1000.0f * powf(2.0f, (float)v / 100.0f));
}

static int32_t slider_of(uint16_t speed)
{
    return (int32_t)lroundf(100.0f * log2f((float)speed / 1000.0f));
}

static void check(lv_obj_t *b, bool on)
{
    if (on)
        lv_obj_add_state(b, LV_STATE_CHECKED);
    else
        lv_obj_remove_state(b, LV_STATE_CHECKED);
}

static void enable(lv_obj_t *o, bool on)
{
    if (on)
        lv_obj_remove_state(o, LV_STATE_DISABLED);
    else
        lv_obj_add_state(o, LV_STATE_DISABLED);
}

static void show(lv_obj_t *o, bool on)
{
    if (on)
        lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static void redraw(void)
{
    char buf[80];
    fx_get(&st);
    snprintf(buf, sizeof buf, "×%u,%02u", st.speed / 1000, st.speed % 1000 / 10);
    ui_set_text(lbl_speed, buf);
    if (!lv_obj_has_state(sl_speed, LV_STATE_PRESSED))
        lv_slider_set_value(sl_speed, slider_of(st.speed), LV_ANIM_OFF);
    /* On ne dépasse pas le direct : l'accélération attend qu'il y ait du retard à rattraper */
    show(lbl_limit, st.at_live && st.speed > 1000);
    for (int i = 0; i < LOOPS; i++)
        check(btn_loop[i], st.loop_set == loop_ms[i]);
    check(btn_rev, st.reverse);
    check(btn_amb, st.ambient);
    enable(sl_depth, st.ambient);
    lv_obj_set_style_text_color(lbl_depth, st.ambient ? UI_COL_TEXT : UI_COL_FAINT, 0);
    if (!lv_obj_has_state(sl_depth, LV_STATE_PRESSED))
        lv_slider_set_value(sl_depth, st.depth, LV_ANIM_OFF);
    enable(btn_reset, !fx_neutral());

    /* Sous le disque : où en est l'écoute, et ce que la bande garde derrière la tête */
    bool late = ui_rs.paused || ui_rs.delay_s;
    if (st.ends != seen_ends) {
        seen_ends = st.ends;
        msg_until = lv_tick_get() + 3000;
    }
    bool msg = msg_until && (int32_t)(lv_tick_get() - msg_until) < 0;
    if (msg) {
        /* la lecture à l'envers a buté sur le début de ce que la bande garde, et repart à l'endroit */
        ui_set_text(lbl_state, "Début de la bande");
        lv_obj_set_style_text_color(lbl_state, UI_COL_ACCENT, 0);
    } else if (ui_rs.state != RADIO_PLAYING) {
        msg_until = 0;
        ui_set_text(lbl_state, "Pas de réception");
        lv_obj_set_style_text_color(lbl_state, UI_COL_RED, 0);
    } else if (late) {
        msg_until = 0;
        snprintf(buf, sizeof buf, "%s  −%02u:%02u", ui_rs.paused ? LV_SYMBOL_PAUSE : "Retard",
                 (unsigned)(ui_rs.delay_s / 60), (unsigned)(ui_rs.delay_s % 60));
        ui_set_text(lbl_state, buf);
        lv_obj_set_style_text_color(lbl_state, UI_COL_ACCENT, 0);
    } else {
        msg_until = 0;
        ui_set_text(lbl_state, "• En direct");
        lv_obj_set_style_text_color(lbl_state, UI_COL_GREEN, 0);
    }
    show(btn_live, late && !msg);
    snprintf(buf, sizeof buf, "Tournez le disque du doigt,\nle son suit. Bande : %u s en arrière.",
             (unsigned)(st.behind_ms / 1000));
    ui_set_text(lbl_tape, buf);
}

static void speed_cb(lv_event_t *e)
{
    fx_set_speed(speed_of(lv_slider_get_value(lv_event_get_target_obj(e))));
    redraw();
}

static void speed_reset_cb(lv_event_t *e)
{
    (void)e;
    fx_set_speed(1000);
    redraw();
}

static void loop_cb(lv_event_t *e)
{
    uint16_t ms = loop_ms[(uintptr_t)lv_event_get_user_data(e)];
    fx_get(&st);
    fx_set_loop(st.loop_set == ms ? 0 : ms);    /* un second appui la relâche */
    redraw();
}

static void rev_cb(lv_event_t *e)
{
    (void)e;
    fx_get(&st);
    fx_set_reverse(!st.reverse);
    redraw();
}

static void amb_cb(lv_event_t *e)
{
    (void)e;
    fx_get(&st);
    fx_set_ambient(!st.ambient);
    redraw();
}

static void depth_cb(lv_event_t *e)
{
    fx_set_depth((uint8_t)lv_slider_get_value(lv_event_get_target_obj(e)));
}

static void reset_cb(lv_event_t *e)
{
    (void)e;
    fx_reset();
    redraw();
}

static void live_cb(lv_event_t *e)
{
    (void)e;
    if (ui_rs.paused)
        radio_resume();
    radio_go_live();
}

static void closed_cb(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) != win)
        return;
    win = NULL;
    if (spin)
        lv_timer_delete(spin);
    spin = NULL;
    touching = false;
    fx_scratch(false, 0, 0);
    fx_open(false);             /* les effets réglés continuent ; au neutre, le moteur rend la main */
}

static lv_obj_t *toggle(const char *text, int32_t x, int32_t y, int32_t w, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = ui_btn(win, text, &ui_font_20, cb, ud);
    ui_btn_set_checked_style(b);
    lv_obj_set_size(b, w, 56);
    lv_obj_set_pos(b, x, y);
    return b;
}

void ui_fx_open(void)
{
    win = ui_modal_open("Effets");
    lv_obj_add_event_cb(win, closed_cb, LV_EVENT_DELETE, NULL);
    fx_open(true);
    fx_get(&st);
    seen_ends = st.ends;
    msg_until = 0;
    touching = false;

    disc_build();
    lbl_state = ui_label(win, "", &ui_font_20, UI_COL_GREEN);
    lv_obj_set_pos(lbl_state, DISC_X + 2, DISC + 24);
    btn_live = ui_btn(win, "DIRECT " LV_SYMBOL_NEXT, &ui_font_16, live_cb, NULL);
    lv_obj_set_size(btn_live, 104, 40);
    lv_obj_set_pos(btn_live, DISC_X + DISC - 104, DISC + 16);
    lbl_tape = ui_label(win, "", &ui_font_16, UI_COL_DIM);
    lv_obj_set_width(lbl_tape, COL_X - 16);
    lv_obj_set_style_text_line_space(lbl_tape, 4, 0);
    lv_obj_align(lbl_tape, LV_ALIGN_BOTTOM_LEFT, DISC_X + 2, 0);

    /* Vitesse */
    lv_obj_t *l = ui_label(win, "Vitesse", &ui_font_20, UI_COL_DIM);
    lv_obj_set_pos(l, COL_X, 10);
    lbl_speed = ui_label(win, "", &ui_font_28, UI_COL_ACCENT);
    lv_obj_set_pos(lbl_speed, COL_X + 96, 4);
    lbl_limit = ui_label(win, "au direct : pas plus vite que lui", &ui_font_16, UI_COL_DIM);
    lv_obj_set_pos(lbl_limit, COL_X + 190, 14);
    lv_obj_t *b = ui_btn(win, "×1", &ui_font_20, speed_reset_cb, NULL);
    lv_obj_set_size(b, 64, 44);
    lv_obj_set_pos(b, UI_CONTENT_W - 64, 0);
    sl_speed = lv_slider_create(win);
    ui_style_slider(sl_speed);
    lv_slider_set_range(sl_speed, -100, 100);
    lv_slider_set_mode(sl_speed, LV_SLIDER_MODE_SYMMETRICAL);       /* la barre part du milieu, ×1 */
    lv_obj_set_size(sl_speed, COL_W - 2 * UI_SLIDER_MARGIN, 12);
    lv_obj_set_pos(sl_speed, COL_X + UI_SLIDER_MARGIN, 62);
    lv_obj_add_event_cb(sl_speed, speed_cb, LV_EVENT_VALUE_CHANGED, NULL);
    static const char *const marks[3] = {"×0,5", "×1", "×2"};
    for (int i = 0; i < 3; i++) {
        l = ui_label(win, marks[i], &ui_font_16, UI_COL_DIM);
        lv_obj_set_width(l, 60);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(l, COL_X + UI_SLIDER_MARGIN + i * (COL_W - 2 * UI_SLIDER_MARGIN) / 2 - 30, 86);
    }

    /* Boucle : cinq longueurs, un appui la lance, un second la relâche */
    l = ui_label(win, "Boucle", &ui_font_20, UI_COL_DIM);
    lv_obj_set_pos(l, COL_X, ROW_LOOP + 16);
    const int32_t lw = (COL_W - 92 - (LOOPS - 1) * 8) / LOOPS;
    for (int i = 0; i < LOOPS; i++)
        btn_loop[i] = toggle(loop_name[i], COL_X + 92 + i * (lw + 8), ROW_LOOP, lw, loop_cb, (void *)(uintptr_t)i);

    /* Envers, Ambient et sa profondeur */
    const int32_t hw = (COL_W - 8) / 2;
    btn_rev = toggle(UI_SYM_REWIND "  À l'envers", COL_X, ROW_MODE, hw, rev_cb, NULL);
    btn_amb = toggle(UI_SYM_AMBIENT "  Ambient", COL_X + hw + 8, ROW_MODE, hw, amb_cb, NULL);
    lbl_depth = ui_label(win, "Profondeur", &ui_font_20, UI_COL_FAINT);
    lv_obj_set_pos(lbl_depth, COL_X, ROW_DEPTH + 10);
    sl_depth = lv_slider_create(win);
    ui_style_slider(sl_depth);
    lv_slider_set_range(sl_depth, 0, 100);
    lv_obj_set_size(sl_depth, COL_W - 150 - UI_SLIDER_MARGIN, 12);
    lv_obj_set_pos(sl_depth, COL_X + 150, ROW_DEPTH + 17);
    lv_obj_set_style_bg_color(sl_depth, UI_COL_FAINT, LV_PART_INDICATOR | LV_STATE_DISABLED);
    lv_obj_set_style_bg_color(sl_depth, UI_COL_DIM, LV_PART_KNOB | LV_STATE_DISABLED);
    lv_obj_add_event_cb(sl_depth, depth_cb, LV_EVENT_VALUE_CHANGED, NULL);

    btn_reset = ui_btn(win, "Son normal", &ui_font_20, reset_cb, NULL);
    lv_obj_set_size(btn_reset, COL_W, 56);
    lv_obj_set_pos(btn_reset, COL_X, ROW_RESET);
    lv_obj_set_style_bg_color(btn_reset, UI_COL_RED, 0);
    lv_obj_set_style_bg_color(btn_reset, UI_COL_PANEL, LV_STATE_DISABLED);

    redraw();
    disc_draw();
    if (spin)       /* fenêtre rouverte avant que la précédente ait fini de se fermer */
        lv_timer_delete(spin);
    spin = lv_timer_create(spin_cb, 33, NULL);
}

void ui_fx_tick(void)
{
    if (!win)
        return;
    /* La radio n'est plus ce qu'on écoute (veille, réveil, minuteur qui sonne, téléphone, replay) :
     * la fenêtre n'a plus d'objet */
    if (app_mode() != APP_RADIO || app_timer_ringing() || ui_bt.phone_playing || ui_rp.state != REPLAY_OFF) {
        ui_modal_close();
        return;
    }
    redraw();
}
