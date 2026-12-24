/* Essai de ui_label_text_is (App/ui/ui_text.c) : un libellé coupé par « … » doit être reconnu
 * inchangé quand on lui redonne son texte, et changé pour tout autre texte, même s'il ne diffère
 * que sous les points ou après eux.
 *
 * Des milliers de textes (lettres simples et accentuées, deux et trois octets), des libellés d'une
 * et de deux lignes, de toutes largeurs. Référence : le texte qu'on a soi-même donné au libellé.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lvgl.h"

LV_FONT_DECLARE(ui_font_20)

bool ui_label_text_is(lv_obj_t *label, const char *text);
void ui_set_text(lv_obj_t *label, const char *text);

static int fails, checks, cut;
#define CHECK(c) do { checks++; if (!(c)) { if (fails++ < 10) printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); } } while (0)

static uint32_t seed = 12345;
static uint32_t rnd(uint32_t n)
{
    seed = seed * 1664525u + 1013904223u;
    return (seed >> 8) % n;
}

static const char *const glyphs[] = {"a", "b", "e", "i", "l", "m", "o", "r", "s", "t", " ", "W", "é", "à", "ç", "Œ", "…", "’", "1", "."};

static void make(char *buf, size_t size, int letters)
{
    size_t n = 0;
    for (int i = 0; i < letters; i++) {
        const char *g = glyphs[rnd(sizeof glyphs / sizeof glyphs[0])];
        if (n + strlen(g) + 1 >= size)
            break;
        strcpy(buf + n, g);
        n += strlen(g);
    }
    buf[n] = 0;
}

static uint32_t ticks;
static uint32_t tick_cb(void)
{
    return ticks += 5;
}

int main(void)
{
    static uint16_t fb[800 * 480];
    lv_init();
    lv_tick_set_cb(tick_cb);
    lv_display_t *d = lv_display_create(800, 480);
    lv_display_set_buffers(d, fb, NULL, sizeof fb, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_obj_t *label = lv_label_create(lv_screen_active());
    lv_obj_set_style_text_font(label, &ui_font_20, 0);
    lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);

    static char text[400], other[404];
    for (int round = 0; round < 6000; round++) {
        int lines = 1 + (int)rnd(2);
        lv_obj_set_size(label, 60 + (int32_t)rnd(440), lines * lv_font_get_line_height(&ui_font_20) + (lines > 1 ? 4 : 0));
        make(text, sizeof text, 1 + (int)rnd(70));
        lv_label_set_text(label, text);
        lv_obj_update_layout(label);
        bool is_cut = strcmp(lv_label_get_text(label), text) != 0;
        cut += is_cut;
        /* le même texte : inchangé, et le libellé n'est pas récrit */
        CHECK(ui_label_text_is(label, text));
        const char *before = lv_label_get_text(label);
        ui_set_text(label, text);
        CHECK(lv_label_get_text(label) == before);
        /* un octet changé, à chaque place : changé */
        size_t len = strlen(text);
        for (size_t i = 0; i < len; i++) {
            strcpy(other, text);
            other[i] = other[i] == 'x' ? 'y' : 'x';
            CHECK(!ui_label_text_is(label, other));
        }
        /* plus court, plus long, vide */
        for (size_t i = 0; i < len; i++) {
            memcpy(other, text, i);
            other[i] = 0;
            CHECK(!ui_label_text_is(label, other));
        }
        snprintf(other, sizeof other, "%sz", text);
        CHECK(!ui_label_text_is(label, other));
        /* le texte tel que LVGL le montre, avec ses points : ce n'est pas celui d'origine */
        if (is_cut) {
            snprintf(other, sizeof other, "%s", lv_label_get_text(label));
            CHECK(!ui_label_text_is(label, other));
        }
        /* un autre texte posé par ui_set_text est bien pris */
        make(other, sizeof other - 4, 1 + (int)rnd(70));
        ui_set_text(label, other);
        lv_obj_update_layout(label);
        CHECK(ui_label_text_is(label, other));
    }
    /* les autres modes ne coupent pas le texte : comparaison simple */
    lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
    lv_label_set_text(label, "France Inter");
    CHECK(ui_label_text_is(label, "France Inter") && !ui_label_text_is(label, "France Info"));

    printf(fails ? "textes coupés : %d échec(s) sur %d contrôles\n" : "textes coupés : tout passe (%d contrôles, %d textes coupés par LVGL)\n",
           fails ? fails : checks, fails ? checks : cut);
    return fails != 0 || cut < 1000;
}
