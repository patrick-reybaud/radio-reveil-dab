/* Poste et enceinte ensemble : fenêtre ouverte depuis Réglages › Bluetooth. Ce que fait le
 * haut-parleur du poste quand une enceinte joue (il se tait, il joue aussi, ou chacun sa voie), le
 * retard qui le fait tomber avec l'enceinte, et l'écart de volume entre les deux (duo.h). Retard et
 * volumes sont ceux de l'enceinte reliée, gardés dans son profil (duoctl.h) ; ils se règlent ici à
 * l'oreille, au besoin sur des bips d'essai, ou depuis la page du poste avec le micro d'un téléphone.
 * Chaque geste s'entend aussitôt.
 *
 * « Réglage automatique » (radio 0.19.0) : le poste mesure lui-même le retard, par les micros de la carte du
 * module, sur un bip très court joué dans le silence ; il le refait à chaque connexion de l'enceinte, et
 * quand le son vers elle a été interrompu. La fenêtre guide la première
 * mesure, enceinte posée devant le poste, puis laisse régler le volume de l'un par rapport à l'autre, que
 * des micros enfermés dans le poste ne peuvent pas juger. */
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
#define BOTTOM_W ((UI_CONTENT_W - 2 * GAP) / 3)
#define MIC_STATE_Y 138
#define MIC_VOL_Y 210

static lv_obj_t *win;           /* contenu de la fenêtre, NULL si fermée */
static lv_obj_t *btn_mode[DUO_MODES], *lbl_hint, *lbl_delay, *sl_delay, *btn_less, *btn_more;
static lv_obj_t *btn_ear;
static lv_obj_t *lbl_vol[2], *sl_vol[2];        /* 0 : le poste, 1 : l'enceinte */
static uint32_t shown_seq;
/* « Régler avec le téléphone » : seconde fenêtre, qui prend la place de la première */
static lv_obj_t *phone, *lbl_mic;
static ui_visit_t visit;
/* « Réglage automatique » : troisième fenêtre, de même */
static lv_obj_t *autow, *lbl_auto, *btn_auto, *sw_auto, *lbl_avol[2], *sl_avol[2];
static uint8_t auto_refused;    /* duoctl_why_t : pourquoi la dernière demande n'a pas pu partir */
static uint8_t toast_mic;       /* dernier état annoncé sur l'écran, hors de ces fenêtres */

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

/* ---------------------------------------------------------------- réglage automatique */

static const char *why_text(uint8_t why)
{
    switch (why) {
    case DUOCTL_WHY_SPEAKER: return "Aucune enceinte n'est reliée : reliez-la d'abord, Réglages, Bluetooth.";
    case DUOCTL_WHY_STANDBY: return "Le poste est en veille : allumez-le pour faire la mesure.";
    case DUOCTL_WHY_RINGING: return "Un réveil ou un minuteur sonne : arrêtez-le d'abord.";
    case DUOCTL_WHY_SOUND:   return "Pas de mesure pour l'instant : rien ne joue encore, le volume est à zéro, ou la station n'est pas à 48 kHz.";
    case DUOCTL_WHY_BIPS:    return "Des bips de mesure jouent déjà : attendez leur fin.";
    case DUOCTL_WHY_MODULE:  return "Le module Bluetooth ne répond pas à la demande : il lui faut la version " DUOCTL_MIC_MODULE_MIN ".";
    case DUOCTL_WHY_CODEC:   return "Les micros du poste ne se mettent pas en marche.";
    case DUOCTL_WHY_LOCAL:   return "Les micros n'ont pas entendu le bip du poste. Recommencez ; si cela dure, déclarez un bug.";
    case DUOCTL_WHY_REMOTE:  return "Le bip de l'enceinte n'a pas été entendu : posez-la devant le poste, puis recommencez.";
    case DUOCTL_WHY_LOUD:    return "L'enceinte est trop forte pour les micros du poste : éloignez-la un peu, puis recommencez.";
    case DUOCTL_WHY_BUSY:    return "Le module Bluetooth est trop occupé en ce moment (Wi-Fi, replay) : recommencez dans un instant.";
    case DUOCTL_WHY_UNSTABLE: return "Le retard de l'enceinte change d'une mesure à l'autre : rapprochez-la du poste, puis recommencez.";
    default: return "";
    }
}

static void auto_refresh(void)
{
    duoctl_status_t s;
    char buf[200];
    duoctl_get(&s);
    lv_color_t col = UI_COL_DIM;
    if (s.mic == DUOCTL_MIC_RUNNING) {
        snprintf(buf, sizeof buf, "Mesure en cours, essai %u : silence, puis un bip bref et fort dans l'enceinte. Gardez le silence.", (unsigned)s.mic_try);
        col = UI_COL_ACCENT;
        auto_refused = DUOCTL_WHY_NONE;
    } else if (auto_refused) {
        snprintf(buf, sizeof buf, "%s", why_text(auto_refused));
    } else if (!s.speaker) {
        snprintf(buf, sizeof buf, "%s", why_text(DUOCTL_WHY_SPEAKER));
    } else if (s.mic == DUOCTL_MIC_OK) {
        snprintf(buf, sizeof buf, LV_SYMBOL_OK "  Le poste joue %u ms plus tard, avec l'enceinte. Remettez-la à sa place, puis réglez les volumes.",
                 (unsigned)s.mic_ms);
        col = UI_COL_GREEN;
    } else if (s.mic == DUOCTL_MIC_FAILED) {
        snprintf(buf, sizeof buf, "%s", why_text(s.mic_why));
        col = UI_COL_RED;
    } else {
        snprintf(buf, sizeof buf, s.mode == DUO_OFF ? "Le poste se tait quand l'enceinte joue : « Régler » le fera jouer avec elle."
                                                    : "L'enceinte est reliée : retard du poste, %u ms.", (unsigned)s.delay_ms);
    }
    ui_set_text(lbl_auto, buf);
    ui_set_text_color(lbl_auto, col);
    ui_set_text(lv_obj_get_child(btn_auto, 0), s.mic == DUOCTL_MIC_RUNNING ? "Arrêter" : s.mic == DUOCTL_MIC_NONE ? "Régler" : "Recommencer");
    if (s.mic_auto)
        lv_obj_add_state(sw_auto, LV_STATE_CHECKED);
    else
        lv_obj_remove_state(sw_auto, LV_STATE_CHECKED);
    vol_text(buf, sizeof buf, "Poste", s.vol_local);
    ui_set_text(lbl_avol[0], buf);
    vol_text(buf, sizeof buf, "Enceinte", s.vol_remote);
    ui_set_text(lbl_avol[1], buf);
    const uint8_t vol[2] = {s.vol_local, s.vol_remote};
    for (int i = 0; i < 2; i++) {
        int32_t v = -(int32_t)((vol[i] + VOL_STEP / 2) / VOL_STEP);
        if (lv_slider_get_value(sl_avol[i]) != v)
            lv_slider_set_value(sl_avol[i], v, LV_ANIM_OFF);
        /* les volumes sont ceux d'une enceinte qui joue avec le poste ; pendant la mesure, on n'y touche pas */
        bool off = !s.profile || s.mode == DUO_OFF || s.mic == DUOCTL_MIC_RUNNING;
        dim(lbl_avol[i], off, false);
        dim(sl_avol[i], off, true);
    }
}

static void auto_go_cb(lv_event_t *e)
{
    duoctl_status_t s;
    (void)e;
    duoctl_get(&s);
    if (s.mic == DUOCTL_MIC_RUNNING) {
        duoctl_mic_cancel();
        return;
    }
    /* sans cela il n'y a rien à accorder : le poste joue désormais avec l'enceinte */
    if (s.speaker && s.mode == DUO_OFF)
        duoctl_set_mode(DUO_BOTH);
    auto_refused = (uint8_t)duoctl_mic_start();
    auto_refresh();
}

static void auto_sw_cb(lv_event_t *e)
{
    duoctl_mic_auto(lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED));
}

static void auto_vol_cb(lv_event_t *e)
{
    duoctl_status_t s;
    duoctl_get(&s);
    uint8_t v = (uint8_t)(-lv_slider_get_value(lv_event_get_target_obj(e)) * VOL_STEP);
    if (lv_event_get_target_obj(e) == sl_avol[0])
        duoctl_set_volumes(v, s.vol_remote);
    else
        duoctl_set_volumes(s.vol_local, v);
    auto_refresh();
}

static void closed_cb(lv_event_t *e);

static void auto_cb(lv_event_t *e)
{
    (void)e;
    autow = ui_modal_open("Réglage automatique");
    lv_obj_add_event_cb(autow, closed_cb, LV_EVENT_DELETE, NULL);
    auto_refused = DUOCTL_WHY_NONE;
    lv_obj_t *l = ui_label(autow,
                           "1.  Posez l'enceinte allumée devant le poste, à un mètre au plus.\n"
                           "2.  Touchez « Régler » : le son se tait, et le poste écoute par ses micros deux bips brefs, "
                           "forts dans l'enceinte.\n"
                           "3.  Remettez l'enceinte à sa place, puis réglez ici le volume de l'un par rapport à l'autre.",
                           &ui_font_20, UI_COL_TEXT);
    lv_obj_set_width(l, UI_CONTENT_W);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(l, 0, 0);
    lbl_auto = ui_label(autow, "", &ui_font_20, UI_COL_DIM);
    lv_obj_set_width(lbl_auto, UI_CONTENT_W);
    lv_label_set_long_mode(lbl_auto, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(lbl_auto, 0, MIC_STATE_Y);
    for (int i = 0; i < 2; i++) {
        int32_t x = i * (VOL_W + 32);
        lbl_avol[i] = ui_label(autow, "", &ui_font_20, UI_COL_TEXT);
        lv_obj_set_pos(lbl_avol[i], x, MIC_VOL_Y);
        sl_avol[i] = lv_slider_create(autow);
        ui_style_slider(sl_avol[i]);
        lv_slider_set_range(sl_avol[i], -SPKPROF_VOL_MAX / VOL_STEP, 0);
        lv_obj_set_size(sl_avol[i], VOL_W - 2 * UI_SLIDER_MARGIN, 12);
        lv_obj_set_pos(sl_avol[i], x + UI_SLIDER_MARGIN, MIC_VOL_Y + 40);
        lv_obj_add_event_cb(sl_avol[i], auto_vol_cb, LV_EVENT_VALUE_CHANGED, NULL);
    }
    btn_auto = ui_btn(autow, "Régler", &ui_font_20, auto_go_cb, NULL);
    lv_obj_set_size(btn_auto, BOTTOM_W, BOTTOM_H);
    lv_obj_align(btn_auto, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    sw_auto = lv_switch_create(autow);
    ui_style_switch(sw_auto);
    lv_obj_align(sw_auto, LV_ALIGN_BOTTOM_RIGHT, 0, -8);
    lv_obj_add_event_cb(sw_auto, auto_sw_cb, LV_EVENT_VALUE_CHANGED, NULL);
    l = ui_label(autow, "Refaire la mesure à chaque connexion", &ui_font_20, UI_COL_TEXT);
    lv_obj_align_to(l, sw_auto, LV_ALIGN_OUT_LEFT_MID, -16, 0);
    auto_refresh();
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
    if (lv_event_get_target_obj(e) == autow) {
        duoctl_status_t s;
        duoctl_get(&s);
        if (s.mic == DUOCTL_MIC_RUNNING && s.mic_asked)
            duoctl_mic_cancel();
        autow = NULL;
    }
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

    lv_obj_t *b = ui_btn(win, "Réglage automatique", &ui_font_20, auto_cb, NULL);
    lv_obj_set_size(b, BOTTOM_W, BOTTOM_H);
    lv_obj_align(b, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    b = ui_btn(win, "Avec le téléphone", &ui_font_20, phone_cb, NULL);
    lv_obj_set_size(b, BOTTOM_W, BOTTOM_H);
    lv_obj_align(b, LV_ALIGN_BOTTOM_MID, 0, 0);
    btn_ear = ui_btn(win, "Bips d'essai", &ui_font_20, ear_cb, NULL);
    ui_btn_set_checked_style(btn_ear);
    lv_obj_set_size(btn_ear, BOTTOM_W, BOTTOM_H);
    lv_obj_align(btn_ear, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
    redraw();
}

bool ui_duo_shown(void)
{
    return win || phone || autow;
}

/* L'enceinte arrive ou s'en va, la page de mesure du téléphone règle le retard : la fenêtre suit */
void ui_duo_tick(void)
{
    duoctl_status_t s;
    duoctl_poll();              /* les profils modifiés s'écrivent d'ici, à l'écart du son */
    if (phone)
        phone_refresh();
    if (autow)
        auto_refresh();
    duoctl_get(&s);
    /* La mesure faite d'office (à la connexion, ou après une interruption du son vers l'enceinte) coupe le son
     * deux secondes : dit sur l'écran, quel qu'il soit, pour qu'on ne croie pas à une panne ; son échec aussi,
     * une fois */
    if (s.mic != toast_mic) {
        toast_mic = s.mic;
        if (!autow && !s.mic_asked) {
            if (s.mic == DUOCTL_MIC_RUNNING)
                ui_toast(LV_SYMBOL_BLUETOOTH "  Synchronisation de l'enceinte…");
            else if (s.mic == DUOCTL_MIC_FAILED && s.mic_why >= DUOCTL_WHY_MODULE)
                ui_toast(LV_SYMBOL_BLUETOOTH "  Enceinte : synchronisation manquée");
        }
    }
    if (!win)
        return;
    if (s.seq != shown_seq)
        redraw();
}
