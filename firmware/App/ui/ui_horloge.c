/* Fréquence des bus du processeur, à l'essai : fenêtre ouverte depuis « Recherche des stations ».
 *
 * D'origine les bus tournent à 200 MHz, dans la bande de la radio numérique : exactement dans le
 * multiplex 8C. Boîtier fermé, on ne peut pas mesurer ce que le tuner en reçoit ; on peut déplacer
 * l'horloge et refaire une recherche. Trois réglages la sortent de la bande (170, 165 et 162,5 MHz) ;
 * un quatrième, le témoin, la pose exprès sur le multiplex 8B : s'il se dégrade, la preuve est faite.
 * Le poste redémarre à chaque changement, et revient de lui-même à 200 MHz s'il ne tient pas ou si
 * le courant est coupé (CM7/Core/Src/main.c). */
#include <stdio.h>

#include "platform.h"
#include "ui_horloge.h"
#include "ui_priv.h"

static const struct {
    uint32_t khz;
    const char *label;
} choices[] = {
    {200000, "200 MHz\nd'origine"}, {170000, "170 MHz"}, {165000, "165 MHz"}, {162500, "162,5 MHz"}, {197500, "197,5 MHz\ntémoin"},
};
#define CHOICES ((int)(sizeof choices / sizeof choices[0]))

static lv_obj_t *win;               /* contenu de la fenêtre, NULL si fermée */
static lv_obj_t *btn[CHOICES], *btn_apply;
static int chosen;

static void mhz_text(char *out, size_t size, uint32_t khz)
{
    if (khz % 1000u)
        snprintf(out, size, "%lu,%lu MHz", (unsigned long)(khz / 1000u), (unsigned long)(khz % 1000u / 100u));
    else
        snprintf(out, size, "%lu MHz", (unsigned long)(khz / 1000u));
}

static void show(void)
{
    for (int i = 0; i < CHOICES; i++) {
        if (i == chosen)
            lv_obj_add_state(btn[i], LV_STATE_CHECKED);
        else
            lv_obj_remove_state(btn[i], LV_STATE_CHECKED);
    }
    if (choices[chosen].khz == platform_bus_khz())
        lv_obj_add_state(btn_apply, LV_STATE_DISABLED);
    else
        lv_obj_remove_state(btn_apply, LV_STATE_DISABLED);
}

static void closed_cb(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) == win)
        win = NULL;
}

static void pick_cb(lv_event_t *e)
{
    chosen = (int)(uintptr_t)lv_event_get_user_data(e);
    show();
}

static void apply_cb(lv_event_t *e)
{
    (void)e;
    if (choices[chosen].khz == platform_bus_khz())
        return;
    platform_bus_set(choices[chosen].khz);      /* sur la carte : le poste redémarre, on ne revient pas */
    ui_modal_close();
    ui_toast("Fréquence des bus changée");
}

void ui_horloge_open(void)
{
    char now[24], gone[24], buf[200];
    win = ui_modal_open("Fréquence des bus (essai de réception)");
    lv_obj_add_event_cb(win, closed_cb, LV_EVENT_DELETE, NULL);

    lv_obj_t *l = ui_label(win,
                           "L'horloge des bus du processeur tourne à 200 MHz, dans la bande de la radio numérique "
                           "(multiplex 8C). Ces réglages l'en sortent. Le poste redémarre ; refaites ensuite une recherche "
                           "des stations et comparez. Le témoin la pose exprès sur le multiplex 8B (France Inter, FIP…) : "
                           "s'il se dégrade, c'est bien elle qui gêne le tuner.",
                           &ui_font_16, UI_COL_DIM);
    lv_obj_set_width(l, UI_CONTENT_W);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_line_space(l, 6, 0);
    lv_obj_set_pos(l, 0, 0);

    chosen = 0;
    const int w = (UI_CONTENT_W - (CHOICES - 1) * 8) / CHOICES;
    for (int i = 0; i < CHOICES; i++) {
        btn[i] = ui_btn(win, choices[i].label, &ui_font_20, pick_cb, (void *)(uintptr_t)i);
        ui_btn_set_checked_style(btn[i]);
        lv_obj_set_size(btn[i], w, 84);
        lv_obj_set_pos(btn[i], i * (w + 8), 132);
        if (choices[i].khz == platform_bus_khz())
            chosen = i;
    }

    mhz_text(now, sizeof now, platform_bus_khz());
    if (platform_bus_abandoned_khz()) {
        mhz_text(gone, sizeof gone, platform_bus_abandoned_khz());
        snprintf(buf, sizeof buf, "En service : %s. Le réglage %s a été abandonné : le poste ne tenait pas dix minutes avec lui.",
                 now, gone);
    } else {
        snprintf(buf, sizeof buf, "En service : %s.", now);
    }
    l = ui_label(win, buf, &ui_font_20, UI_COL_TEXT);
    lv_obj_set_width(l, UI_CONTENT_W);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(l, 0, 232);

    l = ui_label(win, "Une coupure de courant ramène 200 MHz.", &ui_font_16, UI_COL_DIM);
    lv_obj_align(l, LV_ALIGN_BOTTOM_LEFT, 0, -20);

    btn_apply = ui_btn(win, LV_SYMBOL_REFRESH "  Appliquer et redémarrer", &ui_font_20, apply_cb, NULL);
    lv_obj_set_size(btn_apply, 340, 64);
    lv_obj_align(btn_apply, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
    show();
}
