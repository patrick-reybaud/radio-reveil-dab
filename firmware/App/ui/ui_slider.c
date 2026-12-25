/* Curseurs de l'interface : une poignée faite pour le doigt. Tous passent par ui_style_slider().
 *
 * Le curseur de LVGL est pensé pour une souris : une poignée ronde de la hauteur de la piste, et une
 * valeur qui va se mettre sous le pointeur. Sous un doigt, qui ne se pose jamais au centre de la
 * poignée, la valeur changeait dès la prise ; rien ne bougeait avant dix points de course, puis elle
 * sautait d'autant ; elle changeait encore quand le doigt se levait, son point de contact glissant
 * en quittant la dalle ; et un geste un peu penché faisait défiler la page.
 *
 * Ici :
 *  - la poignée est allongée, deux demi-disques et un rectangle, large comme un doigt ;
 *  - prise par sa poignée, la valeur part de là où elle est et suit le doigt, sans saut et dès le
 *    premier point : on peut la déplacer d'un seul cran ;
 *  - le geste appartient alors au curseur : la page ne défile pas dessous ;
 *  - toucher la piste ailleurs y amène la poignée, comme avant ;
 *  - le petit déplacement d'un doigt qui se lève n'est pas compté.
 *
 * LVGL n'est pas modifiée. Son curseur lit la position du pointeur à chaque événement : on la lui
 * présente corrigée le temps qu'il la lise, par un rappel placé avant son traitement, et on la remet
 * par un rappel placé après. Essais : sim/tests/test_touch.py, cas « curseur ».
 */
#include "lvgl.h"
#include "src/indev/lv_indev_private.h"
#include "src/widgets/slider/lv_slider_private.h"
#include "ui_priv.h"

#define TRACK_H 12              /* épaisseur habituelle de la piste */
#define KNOB_W UI_SLIDER_KNOB_W
#define KNOB_H 36
#define HIT_PAD 22              /* zone sensible autour de la piste : 56 points de haut en tout */
#define GRAB_HALF (KNOB_W / 2 + 8)  /* à cette distance du centre de la poignée, c'est elle qu'on prend */
#define LIFT_PX 4               /* course d'un doigt arrêté qui se lève : en dessous, elle n'est pas comptée */
#define HIST 6                  /* positions gardées : les 150 à 200 dernières millisecondes */

static struct {
    lv_obj_t *obj;              /* curseur sous le doigt, NULL sinon */
    bool grabbed;               /* pris par la poignée */
    int32_t offset;             /* du centre de la poignée au doigt, à la prise */
    bool shifted;               /* la position du pointeur est corrigée : `real` est à remettre */
    lv_point_t real;
    struct {
        int32_t x;
    } hist[HIST];               /* dernières positions du doigt, la plus récente en `n - 1` */
    uint8_t n;
} hold;

/* Abscisse du centre de la poignée, d'après la valeur */
static int32_t knob_x(lv_obj_t *s)
{
    lv_area_t a;
    lv_obj_get_coords(s, &a);
    int32_t left = lv_obj_get_style_pad_left(s, LV_PART_MAIN), right = lv_obj_get_style_pad_right(s, LV_PART_MAIN);
    int32_t w = lv_area_get_width(&a) - left - right;
    int32_t min = lv_slider_get_min_value(s), max = lv_slider_get_max_value(s);
    if (max <= min)
        return a.x1 + left;
    return a.x1 + left + (int32_t)((int64_t)(lv_slider_get_value(s) - min) * w / (max - min));
}

static void note(int32_t x)
{
    if (hold.n == HIST) {
        lv_memmove(&hold.hist[0], &hold.hist[1], sizeof hold.hist[0] * (HIST - 1));
        hold.n--;
    }
    hold.hist[hold.n].x = x;
    hold.n++;
}

/* Position à retenir quand le doigt se lève. Un doigt arrêté glisse de quelques points en quittant la
 * dalle : s'il était à l'arrêt un instant plus tôt (deux positions de suite au même endroit) et n'a
 * fait depuis que cette petite course, c'est l'endroit de l'arrêt qui compte. Un doigt encore en
 * mouvement, lui, est pris là où il se lève. */
static int32_t settled_x(int32_t x_end)
{
    for (int i = hold.n - 1; i >= 1; i--)
        if (LV_ABS(hold.hist[i].x - hold.hist[i - 1].x) <= 1)
            return LV_ABS(x_end - hold.hist[i].x) <= LIFT_PX ? hold.hist[i].x : x_end;
    return x_end;
}

static void restore(lv_indev_t *indev)
{
    if (hold.shifted && indev)
        indev->pointer.act_point = hold.real;
    hold.shifted = false;
}

/* Avant le traitement de LVGL : il va lire la position du pointeur */
static void before_cb(lv_event_t *e)
{
    lv_obj_t *s = lv_event_get_target_obj(e);
    lv_indev_t *indev = lv_indev_active();
    if (hold.obj != s || !indev || lv_indev_get_type(indev) != LV_INDEV_TYPE_POINTER)
        return;
    restore(indev);
    int32_t x = indev->pointer.act_point.x;
    if (lv_event_get_code(e) == LV_EVENT_PRESSING)
        note(x);
    else
        x = settled_x(x);
    hold.real = indev->pointer.act_point;
    indev->pointer.act_point.x = x - hold.offset;
    hold.shifted = true;
}

/* Après le traitement de LVGL */
static void after_cb(lv_event_t *e)
{
    lv_obj_t *s = lv_event_get_target_obj(e);
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_active();
    if (code != LV_EVENT_PRESSED) {
        if (hold.obj != s)
            return;
        restore(indev);
        if (code != LV_EVENT_PRESSING)
            hold.obj = NULL;        /* doigt levé */
        return;
    }
    hold.obj = NULL;
    hold.shifted = false;
    if (!indev || lv_indev_get_type(indev) != LV_INDEV_TYPE_POINTER)
        return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    int32_t d = p.x - knob_x(s);
    hold.obj = s;
    hold.grabbed = LV_ABS(d) <= GRAB_HALF;
    hold.offset = hold.grabbed ? d : 0;
    hold.n = 0;
    note(p.x);
    if (hold.grabbed) {
        /* Le curseur de LVGL attend dix points de course avant de bouger, mesurés depuis ce point :
         * on le recule, il part au premier. Et le geste ne passe plus à la page, même penché. */
        ((lv_slider_t *)s)->pressed_point.x -= 1000;
        lv_obj_remove_flag(s, LV_OBJ_FLAG_SCROLL_CHAIN_VER);    /* LVGL le remet quand le doigt se lève */
    }
}

void ui_style_slider(lv_obj_t *s)
{
    lv_obj_set_style_bg_color(s, UI_COL_LINE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s, UI_COL_ACCENT, LV_PART_INDICATOR);
    /* Poignée allongée, cerclée de la couleur du fond pour se détacher de la piste */
    lv_obj_set_style_bg_color(s, UI_COL_TEXT, LV_PART_KNOB);
    lv_obj_set_style_radius(s, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_pad_hor(s, (KNOB_W - TRACK_H) / 2, LV_PART_KNOB);
    lv_obj_set_style_pad_ver(s, (KNOB_H - TRACK_H) / 2, LV_PART_KNOB);
    lv_obj_set_style_border_color(s, UI_COL_BG, LV_PART_KNOB);
    lv_obj_set_style_border_width(s, 3, LV_PART_KNOB);
    lv_obj_set_style_border_opa(s, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_shadow_width(s, 0, LV_PART_KNOB);
    lv_obj_set_style_bg_color(s, UI_COL_ACCENT, LV_PART_KNOB | LV_STATE_PRESSED);   /* tenue : elle le montre */
    lv_obj_set_style_transform_width(s, 0, LV_PART_KNOB | LV_STATE_PRESSED);
    lv_obj_set_style_transform_height(s, 0, LV_PART_KNOB | LV_STATE_PRESSED);
    lv_obj_set_ext_click_area(s, HIT_PAD);
    lv_obj_add_event_cb(s, before_cb, LV_EVENT_PRESSING | LV_EVENT_PREPROCESS, NULL);
    lv_obj_add_event_cb(s, before_cb, LV_EVENT_RELEASED | LV_EVENT_PREPROCESS, NULL);
    lv_obj_add_event_cb(s, before_cb, LV_EVENT_PRESS_LOST | LV_EVENT_PREPROCESS, NULL);
    lv_obj_add_event_cb(s, after_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s, after_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s, after_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s, after_cb, LV_EVENT_PRESS_LOST, NULL);
}
