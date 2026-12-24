/* Volume de l'écran principal : une molette, en haut à droite.
 *
 * Le doigt se pose n'importe où dans la zone et glisse : vers la droite le son monte, vers la gauche
 * il baisse, d'où que l'on parte. Rien ne saute à l'endroit touché, comme le faisait le curseur.
 *
 * Le doigt cache la molette : pendant qu'on la tourne, et une seconde et demie après, le niveau
 * s'affiche en grand à la place de l'heure, du côté que la main ne couvre pas. On y lit le volume,
 * la barre, le repère du seuil où l'ampli se coupe, et les deux butées :
 *   - en bas, « Ampli coupé » (ou « Silence » si la coupure est désactivée) ;
 *   - en haut, « Maximum ».
 * Arrivée en butée, la molette ne tourne plus sous le doigt : elle cède de quelques points et
 * revient, et la butée s'allume en rouge tant qu'on insiste.
 *
 * Le passage de l'ampli coupé au premier volume audible, et retour, demande plus de course que les
 * autres pas : c'est le cran de l'interrupteur d'un potentiomètre, on ne le franchit pas par mégarde.
 */
#include <math.h>
#include <stdio.h>

#include "app.h"
#include "settings.h"
#include "ui_priv.h"

#define ZONE_X 566              /* zone sensible : du symbole au bord droit, sur toute la hauteur du bandeau */
#define ZONE_H 72
#define WHEEL_X 604
#define WHEEL_Y 13
#define WHEEL_W 180
#define WHEEL_H 38
#define PX_PER_STEP 3           /* course du doigt pour un pas de volume : toute la plage en une largeur et demie */
#define DETENT_PX 14            /* course pour franchir le cran de l'ampli */
#define SLOP_PX 6               /* un doigt posé bouge toujours un peu : en deçà, ce n'est pas un geste */
#define PITCH 12.0f             /* écart des stries, sur la surface de la molette */
#define GIVE_MAX 7.0f           /* ce que la molette cède en butée, en points */
#define HUD_MS 1500             /* le niveau reste affiché ce temps après le dernier geste */
#define STOP_MS 450             /* la butée reste rouge ce temps après la dernière poussée */

#define HUD_W 456
#define HUD_BAR_X 52
#define HUD_BAR_W 300

static lv_obj_t *zone, *wheel, *icon, *level;
static lv_obj_t *hud, *hud_icon, *hud_bar, *hud_num, *hud_text, *hud_floor, *hud_stop[2];
static lv_obj_t *behind;        /* ce que le niveau remplace : l'heure et la date */

static bool pressing, moving;   /* doigt posé ; il a commencé à glisser */
static int32_t last_x, acc;     /* dernier point lu, course pas encore convertie en pas */
static float phase, give;       /* rotation de la molette, et ce qu'elle cède en butée */
static int stop_side;           /* butée poussée en dernier : -1 en bas, +1 en haut */
static uint32_t stop_tick, hud_tick;
static bool stop_lit, hud_on;
static bool toast_cut;          /* une notification a été retirée pour montrer le niveau : à remontrer */

/* --- Dessin de la molette ------------------------------------------------------------------- */

/* Un cylindre vu de face : les stries se resserrent et s'assombrissent vers les bords, et celle qui
 * est sous le doigt le suit exactement */
static void wheel_draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(wheel, &a);
    const float r = (float)(a.x2 - a.x1) / 2.0f - 6.0f, span = r * 1.5707963f;
    const int32_t cx = (a.x1 + a.x2) / 2;
    lv_color_t lit = pressing ? UI_COL_TEXT : UI_COL_DIM;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = 1;
    float s = fmodf(phase + give, PITCH);
    if (s < 0)
        s += PITCH;
    for (s -= ceilf(span / PITCH) * PITCH; s < span; s += PITCH) {
        if (s <= -span)
            continue;
        float ang = s / r, c = cosf(ang);
        int32_t x = cx + (int32_t)lroundf(r * sinf(ang)), w = c > 0.8f ? 3 : c > 0.45f ? 2 : 1;
        d.bg_color = lv_color_mix(lit, UI_COL_PANEL, (uint8_t)(40.0f + 215.0f * c));
        lv_area_t bar = { x - w / 2, a.y1 + 6, x - w / 2 + w - 1, a.y2 - 6 };
        lv_draw_rect(layer, &d, &bar);
    }
    if (stop_lit) {         /* la butée contre laquelle on pousse */
        d.bg_color = UI_COL_RED;
        d.radius = 2;
        lv_area_t bar = { stop_side < 0 ? a.x1 + 3 : a.x2 - 6, a.y1 + 4, stop_side < 0 ? a.x1 + 6 : a.x2 - 3, a.y2 - 4 };
        lv_draw_rect(layer, &d, &bar);
    }
}

/* --- Niveau --------------------------------------------------------------------------------- */

/* Met à l'écran le volume, la barre et les butées. Appelée à chaque rafraîchissement : ne touche
 * que ce qui change. */
static void show_level(void)
{
    const settings_t *s = settings_get();
    int v = s->volume, max = s->volume_max, floor = settings_volume_floor(s);
    bool cut = app_volume_cut(), at_max = v >= max;
    const char *sym = v == 0 ? LV_SYMBOL_MUTE : v < 50 ? LV_SYMBOL_VOLUME_MID : LV_SYMBOL_VOLUME_MAX;

    /* dans la zone de la molette : le symbole et un filet de niveau, toujours visibles */
    ui_set_text(icon, sym);
    ui_set_text_color(icon, cut ? UI_COL_RED : UI_COL_DIM);
    if (lv_bar_get_max_value(level) != max)
        lv_bar_set_range(level, 0, max);
    if (lv_bar_get_value(level) != v)
        lv_bar_set_value(level, v, LV_ANIM_OFF);
    if (!hud_on)
        return;

    char buf[8];
    snprintf(buf, sizeof buf, "%d", v);
    ui_set_text(hud_num, buf);
    ui_set_text(hud_icon, sym);
    ui_set_text_color(hud_icon, cut ? UI_COL_RED : UI_COL_ACCENT);
    ui_set_text_color(hud_num, cut ? UI_COL_RED : UI_COL_TEXT);
    if (lv_bar_get_max_value(hud_bar) != max)
        lv_bar_set_range(hud_bar, 0, max);
    if (lv_bar_get_value(hud_bar) != v)
        lv_bar_set_value(hud_bar, v, LV_ANIM_OFF);
    /* repère du seuil : inutile quand la coupure ne se fait qu'à zéro, ou jamais */
    ui_set_hidden(hud_floor, floor < 2);
    if (floor >= 2) {
        int32_t x = HUD_BAR_X + HUD_BAR_W * floor / max - 1;
        if (lv_obj_get_x(hud_floor) != x)
            lv_obj_set_x(hud_floor, x);
    }
    /* butées : celle où l'on se trouve est allumée, celle contre laquelle on pousse est rouge */
    ui_set_bg_color(hud_stop[0], (stop_lit && stop_side < 0) || cut ? UI_COL_RED : v == 0 ? UI_COL_ACCENT : UI_COL_LINE);
    ui_set_bg_color(hud_stop[1], stop_lit && stop_side > 0 ? UI_COL_RED : at_max ? UI_COL_ACCENT : UI_COL_LINE);
    const char *text = "Volume";
    lv_color_t col = UI_COL_DIM;
    if (v == 0) {
        text = cut ? "Ampli coupé" : "Silence";
        col = cut || (stop_lit && stop_side < 0) ? UI_COL_RED : UI_COL_ACCENT;
    } else if (at_max) {
        text = "Maximum";
        col = stop_lit && stop_side > 0 ? UI_COL_RED : UI_COL_ACCENT;
    } else if (floor && v == floor) {
        text = "Plus bas, l'ampli se coupe";
    }
    ui_set_text(hud_text, text);
    ui_set_text_color(hud_text, col);
}

static void hud_show(void)
{
    hud_tick = lv_tick_get();
    if (hud_on)
        return;
    hud_on = true;
    /* une notification occupait peut-être la place : elle reviendra quand le niveau s'effacera */
    if (ui_toast_end())
        toast_cut = true;
    lv_obj_add_flag(behind, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(hud, LV_OBJ_FLAG_HIDDEN);
}

static void hud_hide(void)
{
    if (!hud_on)
        return;
    hud_on = false;
    lv_obj_add_flag(hud, LV_OBJ_FLAG_HIDDEN);
    /* Une notification arrivée entre-temps a pris la place : c'est elle qui rendra l'heure. Sinon
     * celle que le niveau avait chassée revient, si l'on est toujours sur cet écran. */
    if (ui_toast_active()) {
        toast_cut = false;
        return;
    }
    lv_obj_remove_flag(behind, LV_OBJ_FLAG_HIDDEN);
    if (toast_cut && ui_current() == UI_SCR_RADIO)
        ui_toast_again();
    toast_cut = false;
}

/* --- Gestes --------------------------------------------------------------------------------- */

/* Butée atteinte : la molette cède un peu sous la poussée `push` (en points de course), et la butée
 * s'allume */
static void blocked(int side, int32_t push)
{
    float g = (float)push / 3.0f;
    give = g > GIVE_MAX ? GIVE_MAX : g < -GIVE_MAX ? -GIVE_MAX : g;
    stop_side = side;
    stop_tick = lv_tick_get();
    stop_lit = true;
}

/* Le doigt a glissé de `dx` points */
static void turn(int32_t dx)
{
    const settings_t *s = settings_get();
    int floor = settings_volume_floor(s);
    acc += dx;
    phase = fmodf(phase + (float)dx, PITCH * 64.0f);    /* seul le décalage des stries compte */
    for (;;) {
        int dir = acc > 0 ? 1 : -1;
        /* le cran de l'ampli : du premier volume audible à zéro, et retour */
        bool detent = floor && (dir > 0 ? s->volume == 0 : s->volume == floor);
        int need = detent ? DETENT_PX : PX_PER_STEP;
        if (acc * dir < need)
            break;
        if (!app_volume_step(dir)) {
            /* en butée : la course en trop n'est pas gardée, le geste inverse répond aussitôt */
            phase -= (float)acc;
            blocked(dir, acc);
            acc = 0;
            break;
        }
        acc -= dir * need;
    }
    hud_show();
    lv_obj_invalidate(wheel);
}

static void zone_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_active();
    lv_point_t p = { 0, 0 };
    if (indev)
        lv_indev_get_point(indev, &p);
    /* L'écran a changé sous le doigt (un réveil sonne, retour à l'horloge) : la zone garde l'appui,
     * mais le geste s'arrête là, le volume ne doit plus bouger derrière un autre écran */
    if (ui_current() != UI_SCR_RADIO) {
        pressing = false;
        acc = 0;
        lv_obj_set_style_border_color(wheel, UI_COL_LINE, 0);
        return;
    }
    if (code == LV_EVENT_PRESSED) {
        pressing = true;
        moving = false;
        last_x = p.x;
        acc = 0;
        hud_show();
        lv_obj_set_style_border_color(wheel, UI_COL_ACCENT, 0);
    } else if (code == LV_EVENT_PRESSING && pressing) {
        int32_t dx = p.x - last_x;
        /* tant que le doigt n'a pas vraiment glissé, rien ne tourne : un simple toucher montre le
         * niveau sans le changer. Ensuite toute la course compte, celle du début comprise. */
        if (!moving && LV_ABS(dx) < SLOP_PX)
            dx = 0;
        if (dx) {
            moving = true;
            last_x = p.x;
            turn(dx);
        } else {
            hud_tick = lv_tick_get();   /* doigt posé sans bouger : le niveau reste affiché */
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        /* le dernier bout de course, si le doigt s'est levé avant d'avoir été relu une dernière fois */
        int32_t dx = p.x - last_x;
        if (code == LV_EVENT_RELEASED && pressing && (moving ? dx != 0 : LV_ABS(dx) >= SLOP_PX))
            turn(dx);
        pressing = false;
        acc = 0;
        lv_obj_set_style_border_color(wheel, UI_COL_LINE, 0);
    }
}

void ui_volume_notify(int delta, bool moved)
{
    if (moved)
        phase += (float)(delta * PX_PER_STEP);
    else
        blocked(delta > 0 ? 1 : -1, delta * 4);
    hud_show();
    lv_obj_invalidate(wheel);
}

void ui_volume_refresh(void)
{
    uint32_t now = lv_tick_get();
    /* doigt levé sans que la zone l'ait su (changement d'écran pendant le geste) */
    if (pressing) {
        bool down = false;
        for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i))
            down = down || (lv_indev_get_type(i) == LV_INDEV_TYPE_POINTER && lv_indev_get_state(i) == LV_INDEV_STATE_PRESSED);
        if (!down) {
            pressing = false;
            acc = 0;
            lv_obj_set_style_border_color(wheel, UI_COL_LINE, 0);
        }
    }
    /* la molette revient de ce qu'elle avait cédé, et la butée s'éteint */
    if (give != 0.0f) {
        give *= 0.45f;
        if (fabsf(give) < 0.5f)
            give = 0.0f;
        lv_obj_invalidate(wheel);
    }
    if (stop_lit && now - stop_tick > STOP_MS) {
        stop_lit = false;
        lv_obj_invalidate(wheel);
    }
    if (hud_on && (ui_toast_active() || (!pressing && now - hud_tick > HUD_MS)))
        hud_hide();
    show_level();
}

/* --- Construction --------------------------------------------------------------------------- */

static lv_obj_t *block(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h, lv_color_t col)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_style_radius(o, 2, 0);
    lv_obj_set_style_bg_color(o, col, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *bar(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h)
{
    lv_obj_t *b = lv_bar_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_style_bg_color(b, UI_COL_LINE, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(b, UI_COL_ACCENT, LV_PART_INDICATOR);
    lv_obj_set_style_anim_duration(b, 0, 0);
    return b;
}

void ui_volume_create(lv_obj_t *scr, lv_obj_t *clock_zone)
{
    behind = clock_zone;

    icon = ui_label(scr, LV_SYMBOL_VOLUME_MAX, &ui_font_20, UI_COL_DIM);
    lv_obj_set_pos(icon, 572, 26);
    wheel = lv_obj_create(scr);
    lv_obj_remove_style_all(wheel);
    lv_obj_set_size(wheel, WHEEL_W, WHEEL_H);
    lv_obj_set_pos(wheel, WHEEL_X, WHEEL_Y);
    lv_obj_set_style_radius(wheel, 8, 0);
    lv_obj_set_style_bg_color(wheel, UI_COL_PANEL, 0);
    lv_obj_set_style_bg_opa(wheel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(wheel, UI_COL_LINE, 0);
    lv_obj_set_style_border_width(wheel, 2, 0);
    lv_obj_remove_flag(wheel, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(wheel, wheel_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    level = bar(scr, WHEEL_X + 2, WHEEL_Y + WHEEL_H + 5, WHEEL_W - 4, 4);

    /* Zone sensible, par-dessus : le doigt qui en sort en tournant ne lâche pas la molette, et elle
     * ne fait pas de son de touche (ce n'est pas un bouton) */
    zone = lv_obj_create(scr);
    lv_obj_remove_style_all(zone);
    lv_obj_set_size(zone, UI_W - ZONE_X, ZONE_H);
    lv_obj_set_pos(zone, ZONE_X, 0);
    lv_obj_remove_flag(zone, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(zone, LV_OBJ_FLAG_CLICKABLE | UI_FLAG_DRAG);
    lv_obj_add_event_cb(zone, zone_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(zone, zone_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(zone, zone_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(zone, zone_cb, LV_EVENT_PRESS_LOST, NULL);

    /* Niveau en grand, à la place de l'heure */
    hud = lv_obj_create(scr);
    lv_obj_remove_style_all(hud);
    lv_obj_set_size(hud, HUD_W, ZONE_H);
    lv_obj_set_pos(hud, UI_PAD, 0);
    lv_obj_remove_flag(hud, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    hud_icon = ui_label(hud, LV_SYMBOL_VOLUME_MAX, &ui_font_28, UI_COL_ACCENT);
    lv_obj_set_pos(hud_icon, 0, 14);
    hud_stop[0] = block(hud, HUD_BAR_X - 8, 12, 4, 26, UI_COL_LINE);
    hud_bar = bar(hud, HUD_BAR_X, 18, HUD_BAR_W, 14);
    hud_floor = block(hud, HUD_BAR_X, 12, 2, 26, UI_COL_DIM);
    hud_stop[1] = block(hud, HUD_BAR_X + HUD_BAR_W + 4, 12, 4, 26, UI_COL_LINE);
    hud_text = ui_label(hud, "", &ui_font_16, UI_COL_DIM);
    lv_obj_set_pos(hud_text, HUD_BAR_X, 44);
    hud_num = ui_label(hud, "", &ui_font_36, UI_COL_TEXT);
    lv_obj_set_width(hud_num, HUD_W - HUD_BAR_X - HUD_BAR_W - 16);
    lv_obj_set_style_text_align(hud_num, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(hud_num, HUD_BAR_X + HUD_BAR_W + 16, 12);
    lv_obj_add_flag(hud, LV_OBJ_FLAG_HIDDEN);
}
