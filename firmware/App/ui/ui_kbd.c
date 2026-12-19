/* Clavier tactile : une fenêtre pour saisir une ligne de texte (mot de passe du Wi-Fi, mots d'une
 * recherche). Disposition AZERTY, quatre jeux de touches : minuscules, majuscules, chiffres et
 * signes courants, autres signes et lettres accentuées. Tous les caractères d'un mot de passe
 * Wi-Fi y sont.
 *
 * La fenêtre prend la place de celle qui l'a ouverte (il n'y en a qu'une à la fois) : l'appelant
 * reçoit le texte, ou NULL si l'on a fermé par la croix, et rouvre alors ce qu'il veut. Fermée
 * par le poste lui-même (réveil, minuteur, délai), elle n'appelle personne.
 */
#include <stdio.h>
#include <string.h>

#include "ui_priv.h"

#define TEXT_MAX 96
#define KEY_H 68
#define KEYS_H (4 * KEY_H)

static lv_obj_t *win, *area, *keys, *lbl_hint, *btn_eye, *lbl_eye;
static ui_kbd_cb_t done_cb;
static void *done_user;
static int min_len;
static int max_bytes;
static bool hidden;                 /* mot de passe masqué */
static bool warned;                 /* le texte sous la saisie est un avertissement */
static char hint_text[96];
static char result[TEXT_MAX + 1];

typedef enum { L_LOWER, L_UPPER, L_NUM, L_SYM } layer_t;
static layer_t layer;
static bool caps;                   /* majuscules verrouillées, sinon pour une seule lettre */

#define K_DEL LV_SYMBOL_BACKSPACE
#define K_OK LV_SYMBOL_OK
#define K_SHIFT UI_SYM_SHIFT
#define K_SPACE "espace"

static const char *const map_lower[] = {
    "a", "z", "e", "r", "t", "y", "u", "i", "o", "p", "\n",
    "q", "s", "d", "f", "g", "h", "j", "k", "l", "m", "\n",
    K_SHIFT, "w", "x", "c", "v", "b", "n", "'", K_DEL, "\n",
    "123", K_SPACE, ".", "-", K_OK, ""};
static const char *const map_upper[] = {
    "A", "Z", "E", "R", "T", "Y", "U", "I", "O", "P", "\n",
    "Q", "S", "D", "F", "G", "H", "J", "K", "L", "M", "\n",
    K_SHIFT, "W", "X", "C", "V", "B", "N", "'", K_DEL, "\n",
    "123", K_SPACE, ".", "-", K_OK, ""};
static const char *const map_num[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "@", "#", "€", "_", "&", "-", "+", "(", ")", "/", "\n",
    "#+=", "*", "\"", "'", ":", ";", "!", "?", K_DEL, "\n",
    "abc", K_SPACE, ",", ".", K_OK, ""};
static const char *const map_sym[] = {
    "~", "`", "|", "\\", "<", ">", "{", "}", "[", "]", "\n",
    "$", "%", "^", "=", "£", "é", "è", "à", "ç", "ù", "\n",
    "123", "â", "ê", "î", "ô", "û", "ë", "ï", K_DEL, "\n",
    "abc", K_SPACE, ",", ".", K_OK, ""};

/* Largeurs relatives ; les touches de fonction ne se répètent pas quand on les tient */
#define FN LV_BUTTONMATRIX_CTRL_NO_REPEAT
static const lv_buttonmatrix_ctrl_t ctrl[] = {
    2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
    2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
    3 | FN, 2, 2, 2, 2, 2, 2, 2, 3,
    3 | FN, 9, 2, 2, 4 | FN | LV_BUTTONMATRIX_CTRL_CHECKED};
#define KEY_SHIFT 20

static void set_layer(layer_t l)
{
    static const char *const *const maps[] = {map_lower, map_upper, map_num, map_sym};
    layer = l;
    lv_buttonmatrix_set_map(keys, maps[l]);
    lv_buttonmatrix_set_ctrl_map(keys, ctrl);
    /* Maj allumée tant que les majuscules sont en place */
    if (l == L_UPPER)
        lv_buttonmatrix_set_button_ctrl(keys, KEY_SHIFT, LV_BUTTONMATRIX_CTRL_CHECKED);
}

static void show_hint(const char *text, bool warn)
{
    warned = warn;
    ui_set_text(lbl_hint, text);
    lv_obj_set_style_text_color(lbl_hint, warn ? UI_COL_RED : UI_COL_DIM, 0);
}

static void finish(void)
{
    const char *t = lv_textarea_get_text(area);
    if ((int)strlen(t) < min_len) {
        char msg[64];
        snprintf(msg, sizeof msg, "Il faut au moins %d caractères.", min_len);
        show_hint(msg, true);
        return;
    }
    if ((int)strlen(t) > max_bytes) {       /* les lettres accentuées comptent double */
        show_hint("C'est trop long.", true);
        return;
    }
    snprintf(result, sizeof result, "%s", t);
    ui_kbd_cb_t cb = done_cb;
    done_cb = NULL;
    win = NULL;
    ui_modal_close();
    if (cb)
        cb(result, done_user);
    memset(result, 0, sizeof result);    /* un mot de passe ne reste pas ici */
}

static void key_cb(lv_event_t *e)
{
    uint32_t id = lv_buttonmatrix_get_selected_button(keys);
    const char *t = id == LV_BUTTONMATRIX_BUTTON_NONE ? NULL : lv_buttonmatrix_get_button_text(keys, id);
    (void)e;
    if (!t)
        return;
    if (!strcmp(t, K_OK)) {
        finish();
    } else if (!strcmp(t, K_DEL)) {
        lv_textarea_delete_char(area);
    } else if (!strcmp(t, K_SHIFT)) {
        /* une lettre en majuscule ; un second appui les verrouille, un troisième revient */
        if (layer == L_LOWER) {
            caps = false;
            set_layer(L_UPPER);
        } else if (!caps) {
            caps = true;
        } else {
            set_layer(L_LOWER);
        }
    } else if (!strcmp(t, "123")) {
        set_layer(L_NUM);
    } else if (!strcmp(t, "#+=")) {
        set_layer(L_SYM);
    } else if (!strcmp(t, "abc")) {
        set_layer(L_LOWER);
    } else {
        lv_textarea_add_text(area, strcmp(t, K_SPACE) ? t : " ");
        if (layer == L_UPPER && !caps)
            set_layer(L_LOWER);
        if (warned)
            show_hint(hint_text, false);
    }
}

static void eye_cb(lv_event_t *e)
{
    (void)e;
    hidden = !hidden;
    lv_textarea_set_password_mode(area, hidden);
    ui_set_text(lbl_eye, hidden ? LV_SYMBOL_EYE_CLOSE : LV_SYMBOL_EYE_OPEN);
}

static void closed_cb(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) != win)
        return;
    win = NULL;
    ui_kbd_cb_t cb = done_cb;
    done_cb = NULL;
    memset(result, 0, sizeof result);
    if (cb && ui_modal_closed_by_user())
        cb(NULL, done_user);
}

bool ui_kbd_shown(void)
{
    return win != NULL;
}

void ui_kbd_open(const ui_kbd_cfg_t *cfg, ui_kbd_cb_t cb, void *user)
{
    done_cb = NULL;              /* la fenêtre remplacée, si c'est un clavier, n'appelle personne */
    win = ui_modal_open(cfg->title);
    lv_obj_add_event_cb(win, closed_cb, LV_EVENT_DELETE, NULL);
    done_cb = cb;
    done_user = user;
    min_len = cfg->min_len;
    max_bytes = cfg->max_len > 0 && cfg->max_len < TEXT_MAX ? cfg->max_len : TEXT_MAX;
    hidden = false;
    caps = false;
    snprintf(hint_text, sizeof hint_text, "%s", cfg->hint ? cfg->hint : "");

    const int eye_w = cfg->password ? 72 : 0;
    area = lv_textarea_create(win);
    lv_textarea_set_one_line(area, true);
    lv_textarea_set_max_length(area, (uint32_t)max_bytes);
    lv_textarea_set_text(area, cfg->initial ? cfg->initial : "");
    lv_obj_set_size(area, UI_CONTENT_W - eye_w - (eye_w ? 8 : 0), 60);
    lv_obj_set_pos(area, 0, 0);
    lv_obj_set_style_text_font(area, &ui_font_28, 0);
    lv_obj_set_style_text_color(area, UI_COL_TEXT, 0);
    lv_obj_set_style_bg_color(area, UI_COL_PANEL, 0);
    lv_obj_set_style_border_color(area, UI_COL_ACCENT, 0);
    lv_obj_set_style_border_width(area, 2, 0);
    lv_obj_set_style_radius(area, 12, 0);
    lv_obj_set_style_pad_hor(area, 16, 0);
    lv_obj_set_style_pad_ver(area, 10, 0);
    lv_obj_set_style_bg_color(area, UI_COL_ACCENT, LV_PART_CURSOR);
    lv_obj_set_style_bg_opa(area, LV_OPA_COVER, LV_PART_CURSOR);
    lv_obj_set_style_width(area, 2, LV_PART_CURSOR);
    lv_obj_add_state(area, LV_STATE_FOCUSED);    /* le curseur se voit */
    if (cfg->password) {
        /* Affiché par défaut : on saisit plus juste en voyant ce qu'on tape ; l'œil le masque */
        btn_eye = ui_btn(win, LV_SYMBOL_EYE_OPEN, &ui_font_28, eye_cb, NULL);
        lbl_eye = lv_obj_get_child(btn_eye, 0);
        lv_obj_set_size(btn_eye, eye_w, 60);
        lv_obj_set_pos(btn_eye, UI_CONTENT_W - eye_w, 0);
    }
    lbl_hint = ui_label(win, "", &ui_font_16, UI_COL_DIM);
    lv_obj_set_width(lbl_hint, UI_CONTENT_W);
    lv_label_set_long_mode(lbl_hint, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(lbl_hint, 4, 68);
    show_hint(hint_text, false);

    keys = lv_buttonmatrix_create(win);
    lv_obj_remove_style_all(keys);
    lv_obj_set_size(keys, UI_CONTENT_W + 8, KEYS_H);
    lv_obj_set_pos(keys, -4, UI_CONTENT_H - KEYS_H + 8);
    lv_obj_set_style_pad_all(keys, 4, 0);
    lv_obj_set_style_pad_gap(keys, 6, 0);
    lv_obj_set_style_text_font(keys, &ui_font_28, 0);
    lv_obj_set_style_text_color(keys, UI_COL_TEXT, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(keys, UI_COL_BTN, LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(keys, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_radius(keys, 10, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(keys, UI_COL_BTN_PR, LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(keys, UI_COL_ACCENT, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_text_color(keys, UI_COL_ON_ACC, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_add_flag(keys, UI_FLAG_CLICK_ZONE);
    lv_obj_add_event_cb(keys, key_cb, LV_EVENT_VALUE_CHANGED, NULL);
    set_layer(cfg->upper ? L_UPPER : L_LOWER);
}
