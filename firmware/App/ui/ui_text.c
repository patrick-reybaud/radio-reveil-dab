/* Texte d'un libellé posé à chaque rafraîchissement d'un écran : sans redessin s'il n'a pas changé.
 *
 * Comparer avec lv_label_get_text() ne suffit pas. Un libellé trop long pour sa place
 * (LV_LABEL_LONG_DOT) est coupé par LVGL dans son propre texte : trois points et une fin de chaîne
 * y remplacent quatre octets, mis de côté. Le texte relu n'est donc plus celui qu'on a donné, et le
 * libellé était récrit, donc redessiné, vingt fois par seconde tant qu'un titre long restait à
 * l'écran : sur la carte, autant d'images entières envoyées à la dalle. On compare ici avec le
 * texte d'origine, reconstitué sans le modifier.
 *
 * Cela lit la structure interne du libellé de LVGL 9.2 (lv_label_private.h, lv_label_refr_text et
 * lv_label_revert_dots dans lv_label.c) : à revoir avec toute autre version. Essai, sur des milliers
 * de textes : sim/tests/test_label.c.
 */
#include <string.h>

#include "lvgl.h"
#include "src/widgets/label/lv_label_private.h"

#if LVGL_VERSION_MAJOR != 9 || LVGL_VERSION_MINOR != 2
#error "ui_text.c lit la structure interne des libellés de LVGL 9.2 : à relire pour cette version"
#endif

#define DOT_END_INV 0xFFFFFFFFu     /* LV_LABEL_DOT_END_INV de lv_label.c : texte non coupé */

bool ui_label_text_is(lv_obj_t *label, const char *text)
{
    const lv_label_t *l = (const lv_label_t *)label;
    const char *cur = l->text;
    if (!cur)
        return false;
    if (l->long_mode != LV_LABEL_LONG_DOT || l->dot_end == DOT_END_INV)
        return !strcmp(cur, text);
    /* Texte coupé : `cur` s'arrête après les trois points. À leur place et à celle de la fin de
     * chaîne, le texte d'origine avait les quatre octets mis de côté ; sa suite est restée derrière. */
    size_t len = strlen(cur);
    if (len < LV_LABEL_DOT_NUM)
        return false;
    size_t at = len - LV_LABEL_DOT_NUM;
    if (strncmp(cur, text, at))
        return false;
    const char *saved = l->dot_tmp_alloc ? l->dot.tmp_ptr : l->dot.tmp;
    for (size_t i = 0; i <= LV_LABEL_DOT_NUM; i++) {
        if (text[at + i] != saved[i])
            return false;
        if (!saved[i])
            return true;        /* le texte d'origine finissait là, celui-ci aussi */
    }
    return !strcmp(cur + at + LV_LABEL_DOT_NUM + 1, text + at + LV_LABEL_DOT_NUM + 1);
}

void ui_set_text(lv_obj_t *label, const char *text)
{
    if (!ui_label_text_is(label, text))
        lv_label_set_text(label, text);
}
