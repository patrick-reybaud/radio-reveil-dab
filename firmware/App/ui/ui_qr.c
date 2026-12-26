/* Adresse montrée en QR code : un carré clair, prêt à être visé par un téléphone. Et de quoi mener
 * l'utilisateur à une section de la page du poste : les étapes, l'adresse et son QR code. */
#include <stdio.h>
#include <string.h>

#include "ui_priv.h"

typedef struct {
    lv_obj_t *code;
    char url[UI_QR_URL_MAX];        /* celle qui est dessinée */
} qr_t;

static void delete_cb(lv_event_t *e)
{
    lv_free(lv_obj_get_user_data(lv_event_get_target_obj(e)));
}

lv_obj_t *ui_qr_create(lv_obj_t *parent, int32_t modules, int32_t px)
{
    qr_t *q = lv_malloc_zeroed(sizeof *q);
    lv_obj_t *box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    /* la norme demande un bord clair de 4 modules ; 2 suffisent aux téléphones */
    lv_obj_set_size(box, UI_QR_SIZE(modules, px), UI_QR_SIZE(modules, px));
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(box, UI_COL_TEXT, 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(box, 8, 0);
    q->code = lv_qrcode_create(box);
    lv_qrcode_set_size(q->code, modules * px);
    lv_qrcode_set_dark_color(q->code, UI_COL_BG);
    lv_qrcode_set_light_color(q->code, UI_COL_TEXT);
    lv_obj_center(q->code);
    lv_obj_set_user_data(box, q);
    lv_obj_add_event_cb(box, delete_cb, LV_EVENT_DELETE, NULL);
    lv_obj_add_flag(box, LV_OBJ_FLAG_HIDDEN);
    return box;
}

void ui_qr_set(lv_obj_t *box, const char *url)
{
    qr_t *q = lv_obj_get_user_data(box);
    if (url && strcmp(url, q->url)) {       /* redessiné seulement si l'adresse a changé */
        snprintf(q->url, sizeof q->url, "%s", url);
        if (strlen(url) >= sizeof q->url || lv_qrcode_update(q->code, url, (uint32_t)strlen(url)) != LV_RESULT_OK)
            url = NULL, q->url[0] = 0;
    }
    ui_set_hidden(box, !url);
}

/* ---------------------------------------------------------------- une section de la page du poste */

#define VISIT_PX 8

static void wifi_cb(lv_event_t *e)
{
    (void)e;
    ui_wifi_open(false);
}

void ui_visit_create(ui_visit_t *v, lv_obj_t *win, const char *section, const char *step3, const char *module_min)
{
    v->section = section;
    v->step3 = step3;
    v->module_min = module_min;
    int32_t box = UI_QR_SIZE(UI_QR_MODULES_LONG, VISIT_PX);
    v->steps = ui_label(win, "", &ui_font_20, UI_COL_TEXT);
    lv_obj_set_width(v->steps, UI_CONTENT_W - box - 24);
    lv_label_set_long_mode(v->steps, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_line_space(v->steps, 8, 0);
    lv_obj_set_pos(v->steps, 0, 4);
    v->url = ui_label(win, "", &ui_font_20, UI_COL_ACCENT);
    lv_obj_set_pos(v->url, 0, 236);
    v->wifi = ui_btn(win, LV_SYMBOL_WIFI "  Choisir un réseau", &ui_font_20, wifi_cb, NULL);
    lv_obj_set_size(v->wifi, 280, 56);
    lv_obj_set_pos(v->wifi, 0, 120);
    v->qr = ui_qr_create(win, UI_QR_MODULES_LONG, VISIT_PX);
    lv_obj_align(v->qr, LV_ALIGN_TOP_RIGHT, 0, 0);
}

void ui_visit_refresh(ui_visit_t *v)
{
    static const char *const why[] = {
        [UI_PAGE_COMING] = "Le Wi-Fi s'allume pour ouvrir la page…",
        [UI_PAGE_UNREACHABLE] = "Le réseau Wi-Fi du poste ne répond pas. Le code s'affichera ici dès qu'il reviendra.",
        [UI_PAGE_NO_WIFI] = "Il faut d'abord relier le poste à un réseau Wi-Fi.",
        [UI_PAGE_OLD_MODULE] = "Le module sans fil est trop ancien pour cette page. Mettez-le à jour : Réglages, Mises à jour.",
        [UI_PAGE_NO_MODULE] = "Le poste ne communique pas avec son module sans fil.",
    };
    ui_page_t p = ui_wifi_page();
    if (v->module_min && ui_gh.modem && ui_gh.modem_version[0] && maj_version_newer(v->module_min, ui_gh.modem_version))
        p = UI_PAGE_OLD_MODULE;
    bool ready = p == UI_PAGE_READY;
    char url[UI_QR_URL_MAX], text[320];
    snprintf(url, sizeof url, "http://%s/#%s", ui_wf.ip, v->section);
    snprintf(text, sizeof text, "1.  Reliez votre téléphone au même Wi-Fi que le poste.\n"
                                "2.  Visez le carré avec son appareil photo.\n%s", v->step3);
    ui_set_text(v->steps, ready ? text : why[p]);
    ui_set_text(v->url, ready ? url : "");
    ui_qr_set(v->qr, ready ? url : NULL);
    ui_set_hidden(v->wifi, p != UI_PAGE_NO_WIFI && p != UI_PAGE_UNREACHABLE);
}
