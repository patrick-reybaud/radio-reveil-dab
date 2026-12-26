/* Adresse montrée en QR code : un carré clair, prêt à être visé par un téléphone. */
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
