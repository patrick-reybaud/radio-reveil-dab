/* Poste et enceinte ensemble : fenêtre ouverte depuis Réglages › Bluetooth. Ce que fait le
 * haut-parleur du poste quand une enceinte joue (il se tait, il joue aussi, ou chacun sa voie), le
 * retard qui le fait tomber avec l'enceinte, et l'écart de volume entre les deux (duo.h). Retard et
 * volumes sont ceux de l'enceinte reliée, gardés dans son profil (duoctl.h) ; ils se règlent ici à
 * l'oreille, au besoin sur des bips d'essai, ou depuis la page du poste avec le micro d'un téléphone.
 * Chaque geste s'entend aussitôt. */
#include <stdio.h>

#include "duo.h"
#include "duoctl.h"
#include "spkprof.h"
#include "ui_priv.h"

#define GAP 12
#define BTN_W ((UI_CONTENT_W - GAP) / 2)
#define BTN_H 54
#define HINT_Y (2 * (BTN_H + GAP) + 2)
#define DELAY_Y 158
#define STEP_W 72
#define STEP_H 44
#define VOL_Y 250
#define VOL_W ((UI_CONTENT_W - 32) / 2)
#define VOL_STEP 5              /* le curseur va par demi-décibels */
#define BOTTOM_H 52

static lv_obj_t *win;           /* contenu de la fenêtre, NULL si fermée */
static lv_obj_t *btn_mode[DUO_MODES], *lbl_hint, *lbl_delay, *sl_delay, *btn_less, *btn_more;
static lv_obj_t *btn_ear;
static lv_obj_t *lbl_vol[2], *sl_vol[2];        /* 0 : le poste, 1 : l'enceinte */
static uint32_t shown_seq;
/* « Régler avec le téléphone » : seconde fenêtre, qui prend la place de la première */
static lv_obj_t *phone, *lbl_mic;
static ui_visit_t visit;

static const char *const mode_name[DUO_MODES] = {
    "Le poste se tait", "Le poste joue aussi", "Stéréo : poste à gauche", "Stéréo : poste à droite"};
static const char *const mode_hint[DUO_MODES] = {
    "Seule l'enceinte joue. Les réveils sonnent toujours dans le poste.",
    "Le poste et l'enceinte jouent la même chose.",
    "Le poste joue la voie gauche, l'enceinte la droite : placez l'enceinte à droite du poste.",
    "Le poste joue la voie droite, l'enceinte la gauche : placez l'enceinte à gauche du poste."};

const char *ui_duo_label(void)
{
    static const char *const names[DUO_MODES] = {"se tait", "joue aussi", "stéréo, à gauche", "stéréo, à droite"};
    duoctl_status_t s;
    duoctl_get(&s);
    return names[s.mode < DUO_MODES ? s.mode : 0];
}

static void dim(lv_obj_t *o, bool off, bool input)
{
    lv_obj_set_style_opa(o, off ? LV_OPA_40 : LV_OPA_COVER, 0);
    if (input) {
        if (off)
            lv_obj_add_state(o, LV_STATE_DISABLED);
        else
            lv_obj_remove_state(o, LV_STATE_DISABLED);
    }
}

static void vol_text(char *buf, size_t n, const char *who, uint8_t tenths)
{
    if (tenths)
        snprintf(buf, n, "%s : -%u,%u dB", who, tenths / 10u, tenths % 10u);
    else
        snprintf(buf, n, "%s : 0 dB", who);
}

static void redraw(void)
{
    duoctl_status_t s;
    char buf[64];
    duoctl_get(&s);
    shown_seq = s.seq;
    for (int i = 0; i < DUO_MODES; i++) {
        if (i == s.mode)
            lv_obj_add_state(btn_mode[i], LV_STATE_CHECKED);
        else
            lv_obj_remove_state(btn_mode[i], LV_STATE_CHECKED);
    }
    ui_set_text(lbl_hint, s.ear ? "Retard : jusqu'à ne plus entendre les bips doublés. Volumes : jusqu'à deux bruits aussi forts."
                                : mode_hint[s.mode]);
    ui_set_text_color(lbl_hint, s.ear ? UI_COL_ACCENT : UI_COL_DIM);
    if (s.ear)
        lv_obj_add_state(btn_ear, LV_STATE_CHECKED);
    else
        lv_obj_remove_state(btn_ear, LV_STATE_CHECKED);
    snprintf(buf, sizeof buf, "Retard du poste : %u ms%s", (unsigned)s.delay_ms, s.measured ? "  ·  mesuré au micro" : "");
    ui_set_text(lbl_delay, buf);
    if (lv_slider_get_value(sl_delay) != (int32_t)(s.delay_ms / DUO_DELAY_STEP_MS))
        lv_slider_set_value(sl_delay, (int32_t)(s.delay_ms / DUO_DELAY_STEP_MS), LV_ANIM_OFF);
    vol_text(buf, sizeof buf, "Poste", s.vol_local);
    ui_set_text(lbl_vol[0], buf);
    vol_text(buf, sizeof buf, "Enceinte", s.vol_remote);
    ui_set_text(lbl_vol[1], buf);
    const uint8_t vol[2] = {s.vol_local, s.vol_remote};
    for (int i = 0; i < 2; i++) {
        int32_t v = -(int32_t)((vol[i] + VOL_STEP / 2) / VOL_STEP);
        if (lv_slider_get_value(sl_vol[i]) != v)
            lv_slider_set_value(sl_vol[i], v, LV_ANIM_OFF);
    }
    /* Le retard et le volume du poste sont sans objet tant qu'il se tait (il joue pourtant ses bips d'essai) ;
     * les volumes sont ceux d'une enceinte : sans enceinte connue, rien à régler */
    bool silent = s.mode == DUO_OFF && !s.ear;
    dim(lbl_delay, silent, false);
    dim(sl_delay, silent, true);
    dim(btn_less, silent, true);
    dim(btn_more, silent, true);
    dim(lbl_vol[0], silent || !s.profile, false);
    dim(sl_vol[0], silent || !s.profile, true);
    dim(lbl_vol[1], !s.profile, false);
    dim(sl_vol[1], !s.profile, true);
    dim(btn_ear, !s.speaker || !s.awake || (s.bips && !s.ear), true);
}

static void mode_cb(lv_event_t *e)
{
    duoctl_set_mode((uint8_t)(uintptr_t)lv_event_get_user_data(e));
    redraw();
}

static void set_delay(int32_t ms)
{
    duoctl_set_delay((uint16_t)(ms < 0 ? 0 : ms > (int32_t)DUO_DELAY_MAX_MS ? (int32_t)DUO_DELAY_MAX_MS : ms));
    redraw();
}

static void slider_cb(lv_event_t *e)
{
    set_delay(lv_slider_get_value(lv_event_get_target_obj(e)) * (int32_t)DUO_DELAY_STEP_MS);
}

static void step_cb(lv_event_t *e)
{
    duoctl_status_t s;
    duoctl_get(&s);
    set_delay((int32_t)s.delay_ms + (int32_t)(intptr_t)lv_event_get_user_data(e) * (int32_t)DUO_DELAY_STEP_MS);
}

static void vol_cb(lv_event_t *e)
{
    duoctl_status_t s;
    duoctl_get(&s);
    uint8_t v = (uint8_t)(-lv_slider_get_value(lv_event_get_target_obj(e)) * VOL_STEP);
    if (lv_event_get_target_obj(e) == sl_vol[0])
        duoctl_set_volumes(v, s.vol_remote);
    else
        duoctl_set_volumes(s.vol_local, v);
    redraw();
}

static void ear_cb(lv_event_t *e)
{
    duoctl_status_t s;
    (void)e;
    duoctl_get(&s);
    if (!duoctl_ear(!s.ear))
        ui_set_text(lbl_hint, "Pas de bips d'essai pour l'instant : un réveil sonne, ou la station n'est pas à 48 kHz.");
    /* (le bouton et l'aide suivent dès que les bips commencent ou cessent : ui_duo_tick) */
}

static void closed_cb(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) == win) {
        duoctl_status_t s;
        duoctl_get(&s);
        if (s.ear)
            duoctl_ear(false);
        win = NULL;
    }
    if (lv_event_get_target_obj(e) == phone)
        phone = NULL;
}

/* Où en est la mesure, vue du poste */
static void phone_refresh(void)
{
    duoctl_status_t s;
    char buf[160], a[32], b[32];
    duoctl_get(&s);
    ui_visit_refresh(&visit);
    if (!s.speaker)
        snprintf(buf, sizeof buf, "Aucune enceinte n'est reliée : reliez-la d'abord, Réglages, Bluetooth.");
    else if (!s.awake)
        snprintf(buf, sizeof buf, "Le poste est en veille : allumez-le pour faire la mesure.");
    else if (s.bips)
        snprintf(buf, sizeof buf, s.ear ? "Bips d'essai : bien réglés, le poste et l'enceinte n'en font qu'un."
                                        : "Mesure en cours : gardez le silence, sans déplacer le téléphone.");
    else if (s.measured) {
        vol_text(a, sizeof a, "poste", s.vol_local);
        vol_text(b, sizeof b, "enceinte", s.vol_remote);
        snprintf(buf, sizeof buf, LV_SYMBOL_OK "  Réglé au micro : retard du poste %u ms, %s, %s.", (unsigned)s.delay_ms, a, b);
    } else
        snprintf(buf, sizeof buf, "L'enceinte est reliée, et n'a pas encore été mesurée au micro.");
    ui_set_text(lbl_mic, buf);
    ui_set_text_color(lbl_mic, s.speaker && (s.bips || s.measured) ? UI_COL_ACCENT : UI_COL_DIM);
}

static void phone_cb(lv_event_t *e)
{
    (void)e;
    phone = ui_modal_open("Régler avec le téléphone");
    lv_obj_add_event_cb(phone, closed_cb, LV_EVENT_DELETE, NULL);
    ui_visit_create(&visit, phone, "enceinte",
                    "3.  Touchez « Ouvrir la page sécurisée ». L'avertissement est normal : « Paramètres avancés », "
                    "« Continuer ».", DUOCTL_MODULE_MIN);
    lbl_mic = ui_label(phone, "", &ui_font_20, UI_COL_DIM);
    lv_obj_set_width(lbl_mic, UI_CONTENT_W);
    lv_label_set_long_mode(lbl_mic, LV_LABEL_LONG_WRAP);
    lv_obj_align(lbl_mic, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    phone_refresh();
}

void ui_duo_open(void)
{
    win = ui_modal_open("Poste et enceinte");
    lv_obj_add_event_cb(win, closed_cb, LV_EVENT_DELETE, NULL);

    for (int i = 0; i < DUO_MODES; i++) {
        lv_obj_t *b = ui_btn(win, mode_name[i], &ui_font_20, mode_cb, (void *)(uintptr_t)i);
        ui_btn_set_checked_style(b);
        lv_obj_set_size(b, BTN_W, BTN_H);
        lv_obj_set_pos(b, (i % 2) * (BTN_W + GAP), (i / 2) * (BTN_H + GAP));
        btn_mode[i] = b;
    }
    lbl_hint = ui_label(win, "", &ui_font_16, UI_COL_DIM);
    lv_obj_set_width(lbl_hint, UI_CONTENT_W);
    lv_label_set_long_mode(lbl_hint, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(lbl_hint, 0, HINT_Y);

    lbl_delay = ui_label(win, "", &ui_font_20, UI_COL_TEXT);
    lv_obj_set_pos(lbl_delay, 0, DELAY_Y + 10);
    btn_less = ui_btn(win, LV_SYMBOL_MINUS, &ui_font_20, step_cb, (void *)(intptr_t)-1);
    lv_obj_set_size(btn_less, STEP_W, STEP_H);
    lv_obj_set_pos(btn_less, UI_CONTENT_W - 2 * STEP_W - GAP, DELAY_Y);
    btn_more = ui_btn(win, LV_SYMBOL_PLUS, &ui_font_20, step_cb, (void *)(intptr_t)1);
    lv_obj_set_size(btn_more, STEP_W, STEP_H);
    lv_obj_set_pos(btn_more, UI_CONTENT_W - STEP_W, DELAY_Y);
    sl_delay = lv_slider_create(win);
    ui_style_slider(sl_delay);
    lv_slider_set_range(sl_delay, 0, (int32_t)(DUO_DELAY_MAX_MS / DUO_DELAY_STEP_MS));
    lv_obj_set_size(sl_delay, UI_CONTENT_W - 2 * UI_SLIDER_MARGIN, 12);
    lv_obj_set_pos(sl_delay, UI_SLIDER_MARGIN, DELAY_Y + STEP_H + 22);
    lv_obj_add_event_cb(sl_delay, slider_cb, LV_EVENT_VALUE_CHANGED, NULL);

    /* Le plus fort des deux est baissé, pour qu'il ne couvre pas l'autre : 0 dB à droite, -25 dB à gauche */
    for (int i = 0; i < 2; i++) {
        int32_t x = i * (VOL_W + 32);
        lbl_vol[i] = ui_label(win, "", &ui_font_20, UI_COL_TEXT);
        lv_obj_set_pos(lbl_vol[i], x, VOL_Y);
        sl_vol[i] = lv_slider_create(win);
        ui_style_slider(sl_vol[i]);
        lv_slider_set_range(sl_vol[i], -SPKPROF_VOL_MAX / VOL_STEP, 0);
        lv_obj_set_size(sl_vol[i], VOL_W - 2 * UI_SLIDER_MARGIN, 12);
        lv_obj_set_pos(sl_vol[i], x + UI_SLIDER_MARGIN, VOL_Y + 40);
        lv_obj_add_event_cb(sl_vol[i], vol_cb, LV_EVENT_VALUE_CHANGED, NULL);
    }

    lv_obj_t *b = ui_btn(win, "Régler avec le téléphone", &ui_font_20, phone_cb, NULL);
    lv_obj_set_size(b, BTN_W, BOTTOM_H);
    lv_obj_align(b, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    btn_ear = ui_btn(win, "Bips d'essai, à l'oreille", &ui_font_20, ear_cb, NULL);
    ui_btn_set_checked_style(btn_ear);
    lv_obj_set_size(btn_ear, BTN_W, BOTTOM_H);
    lv_obj_align(btn_ear, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
    redraw();
}

bool ui_duo_shown(void)
{
    return win || phone;
}

/* L'enceinte arrive ou s'en va, la page de mesure du téléphone règle le retard : la fenêtre suit */
void ui_duo_tick(void)
{
    duoctl_status_t s;
    duoctl_poll();              /* les profils modifiés s'écrivent d'ici, à l'écart du son */
    if (phone)
        phone_refresh();
    if (!win)
        return;
    duoctl_get(&s);
    if (s.seq != shown_seq)
        redraw();
}
