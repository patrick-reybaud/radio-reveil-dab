/* Tests de la logique des réveils (App/app/app.c). */
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "fx.h"
#include "platform.h"
#include "settings.h"
#include "stations.h"
#include "stubs.h"
#include "tones.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("ÉCHEC ligne %d : %s\n", __LINE__, #cond); failures++; } } while (0)

static void setup(int64_t utc)
{
    fake_utc = utc;
    fake_radio_state = RADIO_PLAYING;
    fake_playing_sid = 0;
    fake_tone = fake_muted = false;
    fake_fade_calls = fake_play_calls = 0;
    fake_alarm_mark = 0;
    fake_clock_set = true;
    fake_dab_sync = 0;
    fake_sync_calls = 0;
    app_init();
    station_t st = { .sid = 0xF204, .eid = 0xF001, .khz = 176640, .ascty = 63, .bitrate = 88 };
    strcpy(st.label, "FIP");
    stations_merge_ensemble(0xF001, &st, 1);
    settings_t *s = settings_get();
    for (int i = 0; i < ALARMS_MAX; i++)
        s->alarms[i].on = false;
    s->last_sid = 0xF204;
}

static void test_next_occurrence(void)
{
    alarm_t a = { .on = true, .hh = 6, .mm = 45, .days = 0x1F };   /* lundi-vendredi */
    /* vendredi 23/10/2026 07:00 -> lundi 26/10 06:45, après le passage à l'heure d'hiver */
    CHECK(app_alarm_next_utc(&a, 1792731600) == 1792993500);
    /* vendredi 27/03/2026 06:45 pile -> lundi 30/03 06:45 heure d'été */
    CHECK(app_alarm_next_utc(&a, 1774590300) == 1774845900);
    CHECK(app_alarm_next_utc(&a, 1774590300 - 1) == 1774590300);
    alarm_t we = { .on = true, .hh = 8, .mm = 30, .days = 0x60 };   /* samedi, dimanche */
    CHECK(app_alarm_next_utc(&we, 1792731600) == 1792823400);
    alarm_t once = { .on = true, .hh = 6, .mm = 45, .days = 0 };
    CHECK(app_alarm_next_utc(&once, 1793079840) == 1793079900);
    once.on = false;
    CHECK(app_alarm_next_utc(&once, 1793079840) == 0);
}

static void test_ring_with_preroll(void)
{
    setup(1793079900 - 300);        /* mardi 27/10/2026 06:40 */
    settings_t *s = settings_get();
    s->alarms[0] = (alarm_t){ true, 6, 45, 0x7F, ALARM_SRC_STATION, 0, 40, 30, 9, TONE_BELL };
    fake_advance(1);
    CHECK(fake_wakeup == 1793079900 - 90);
    fake_advance(205);              /* T-94 s : pas encore démarrée */
    CHECK(fake_playing_sid == 0);
    fake_advance(10);               /* T-84 s : pré-démarrage en sourdine */
    CHECK(fake_playing_sid == 0xF204 && fake_muted);
    CHECK(app_mode() == APP_STANDBY);
    fake_advance(90);
    CHECK(app_mode() == APP_RINGING && app_ringing_alarm() == 0);
    CHECK(!fake_muted && fake_fade_calls == 1 && fake_volume == 40);
    fake_advance(120);
    CHECK(!fake_tone);
    app_snooze();
    CHECK(app_mode() == APP_STANDBY && fake_playing_sid == 0);
    fake_advance(9 * 60 + 1);
    CHECK(app_mode() == APP_RINGING);
    app_alarm_stop();
    CHECK(app_mode() == APP_STANDBY);
    fake_advance(3600);
    CHECK(app_mode() == APP_STANDBY);
}

static void test_tone_fallback(void)
{
    setup(1793079900 - 30);         /* trop tard pour le pré-démarrage */
    settings_get()->alarms[1] = (alarm_t){ true, 6, 45, 0, ALARM_SRC_STATION, 0, 50, 10, 5, TONE_SYNTH };
    fake_radio_state = RADIO_NO_SIGNAL;
    fake_advance(31);
    CHECK(app_mode() == APP_RINGING);
    CHECK(!fake_tone);
    fake_advance(65);               /* 60 s sans réception -> sonnerie */
    CHECK(fake_tone && fake_tone_id == TONE_SYNTH);   /* secours avec la sonnerie choisie */
    CHECK(!settings_get()->alarms[1].on);   /* réveil unique désactivé */
    app_toggle();                   /* bouton Wakeup : arrêt */
    CHECK(!fake_tone && app_mode() == APP_STANDBY);
}

/* Un effet laissé en route sur la radio (fx.h) ne doit pas déformer un réveil */
static void test_alarm_resets_effects(void)
{
    setup(1793079900 - 3600);
    app_radio_on();
    fx_set_speed(700);
    fx_set_ambient(true);
    fx_set_loop(1000);
    CHECK(!fx_neutral());
    app_ring_now(0);
    CHECK(app_mode() == APP_RINGING);
    CHECK(fx_neutral());
    app_alarm_stop();
}

static void test_lost_reception(void)
{
    setup(1793079900 - 200);
    settings_get()->alarms[0] = (alarm_t){ true, 6, 45, 0x7F, ALARM_SRC_STATION, 0, 30, 0, 9, TONE_BELL };
    fake_advance(220);
    CHECK(app_mode() == APP_RINGING && !fake_tone);
    fake_radio_state = RADIO_NO_SIGNAL;     /* la réception se perd */
    fake_advance(15);
    CHECK(!fake_tone);
    fake_advance(10);
    CHECK(fake_tone);
    app_alarm_stop();
}

static void test_kitchen_timer(void)
{
    setup(1793079900);
    app_radio_on();
    fake_overlay = fake_tone = false;
    app_timer_start(5 * 60);
    CHECK(app_timer_remaining_s() == 300);
    fake_advance(4 * 60);
    CHECK(!fake_overlay && !app_timer_ringing() && app_timer_remaining_s() <= 60);
    fake_advance(61);
    /* le minuteur sonne par-dessus la radio, qui continue */
    CHECK(fake_overlay && !fake_tone && app_timer_ringing() && app_mode() == APP_RADIO && fake_playing_sid);
    app_timer_dismiss();
    CHECK(!fake_overlay && !app_timer_ringing());

    /* en veille : pas de basse consommation tant que le minuteur tourne */
    app_standby();
    fake_low_power_calls = 0;
    app_timer_start(60);
    fake_advance(45);
    CHECK(fake_low_power_calls == 0);
    fake_advance(20);
    CHECK(app_timer_ringing());
    fake_advance(6 * 60);                   /* arrêt automatique au bout de 5 min */
    CHECK(!app_timer_ringing() && !fake_overlay);
}

static void test_low_power(void)
{
    setup(1793079900);
    fake_low_power_calls = 0;
    fake_advance(30);
    CHECK(fake_low_power_calls == 1);
    app_user_activity();
    fake_advance(30);
    CHECK(fake_low_power_calls == 2);
}

/* Ce que fait l'écran quand on éteint la radio, selon les réglages */
static void test_standby_modes(void)
{
    settings_t *s;

    /* par défaut : l'heure reste affichée, la veille est demandée après 20 s */
    setup(1793079900);
    s = settings_get();
    app_radio_on();
    fake_advance(5);
    fake_low_power_calls = 0;
    app_toggle();                           /* le bouton : radio éteinte */
    CHECK(app_mode() == APP_STANDBY);
    fake_advance(3);
    CHECK(fake_low_power_calls == 0 && fake_backlight > 0);
    fake_advance(20);
    CHECK(fake_low_power_calls == 1 && fake_low_power_level == PLATFORM_LP_CLOCK && fake_backlight > 0);

    /* « l'écran s'éteint » : éteint aussitôt, veille écran éteint demandée dans les deux secondes */
    setup(1793079900);
    s = settings_get();
    s->standby_mode = STANDBY_DEEP;
    app_radio_on();
    fake_advance(5);
    fake_low_power_calls = 0;
    app_toggle();
    fake_advance(1);
    CHECK(fake_backlight == 0);
    fake_advance(2);
    CHECK(fake_low_power_calls == 1 && fake_low_power_level == PLATFORM_LP_DARK && app_low_power_wanted());
    /* un toucher (transmis à l'interface) rallume l'écran et annule la veille ; 20 s plus tard elle revient */
    app_user_activity();
    fake_advance(1);
    CHECK(fake_backlight > 0 && !app_low_power_wanted());
    fake_advance(25);
    CHECK(fake_low_power_calls == 2 && fake_low_power_level == PLATFORM_LP_DARK);

    /* avec l'option : le toucher montre l'heure. Le coup d'œil rallume l'écran sans annuler la veille */
    setup(1793079900);
    s = settings_get();
    s->standby_mode = STANDBY_DEEP;
    s->standby_touch = 1;
    app_radio_on();
    fake_advance(5);
    fake_low_power_calls = 0;
    app_toggle();
    fake_advance(3);
    CHECK(fake_low_power_calls == 1 && fake_low_power_level == PLATFORM_LP_DARK_TOUCH && fake_backlight == 0);
    app_peek();
    fake_advance(1);
    CHECK(fake_backlight > 0 && app_low_power_wanted() && fake_low_power_calls == 1);

    /* un réveil arrêté ramène à l'heure affichée pendant 20 s, même avec « l'écran s'éteint » */
    setup(1793079900);
    s = settings_get();
    s->standby_mode = STANDBY_DEEP;
    app_ring_now(0);
    fake_advance(2);
    fake_low_power_calls = 0;
    app_alarm_stop();
    fake_advance(5);
    CHECK(fake_backlight > 0 && fake_low_power_calls == 0);
    fake_advance(20);
    CHECK(fake_low_power_calls == 1 && fake_low_power_level == PLATFORM_LP_DARK);

    /* l'appui long reste un arrêt complet, quel que soit le réglage */
    for (int mode = STANDBY_CLOCK; mode <= STANDBY_DEEP; mode++) {
        setup(1793079900);
        s = settings_get();
        s->standby_mode = (uint8_t)mode;
        s->standby_touch = 1;
        app_radio_on();
        fake_advance(5);
        app_deep_off();
        CHECK(fake_low_power_level == PLATFORM_LP_OFF && fake_backlight == 0 && app_low_power_wanted());
    }

    /* radio éteinte pendant que le minuteur tourne : l'écran reste allumé pour le montrer, et l'alerte se voit */
    setup(1793079900);
    s = settings_get();
    s->standby_mode = STANDBY_DEEP;
    app_radio_on();
    app_timer_start(30);
    fake_advance(5);
    fake_low_power_calls = 0;
    app_toggle();
    fake_advance(10);
    CHECK(fake_backlight > 0 && fake_low_power_calls == 0);
    fake_advance(30);
    CHECK(app_timer_ringing() && fake_backlight > 0);
    app_timer_dismiss();
}

/* Éclairage : la nuit, l'heure qu'on réveille d'un toucher reste au niveau de nuit réglé */
static void test_backlight(void)
{
    settings_t *s;

    /* mardi 27/10/2026 06:45, la nuit (22 h à 7 h) : veille au niveau de nuit, toucher compris */
    setup(1793079900);
    s = settings_get();
    s->bright_night = 8;
    s->bright_day = 70;
    fake_advance(25);
    CHECK(fake_backlight == 8);
    app_user_activity();                    /* toucher transmis à l'interface : les menus */
    fake_advance(1);
    CHECK(fake_backlight == 8);
    fake_advance(25);
    CHECK(fake_backlight == 8);
    /* écran éteint en veille, le toucher montre l'heure : au niveau de nuit aussi, même juste
     * après l'arrêt de la radio */
    s->standby_mode = STANDBY_DEEP;
    s->standby_touch = 1;
    app_radio_on();
    fake_advance(2);
    CHECK(fake_backlight == 40);            /* radio allumée la nuit : au moins 40 % */
    app_toggle();
    fake_advance(3);
    CHECK(fake_backlight == 0);
    app_peek();
    fake_advance(1);
    CHECK(fake_backlight == 8);
    /* le minuteur de cuisine qui sonne se voit, même la nuit */
    s->standby_mode = STANDBY_CLOCK;
    app_user_activity();
    app_timer_start(30);
    fake_advance(25);
    CHECK(fake_backlight == 8);
    fake_advance(10);
    CHECK(app_timer_ringing() && fake_backlight == 40);
    app_timer_dismiss();
    fake_advance(1);
    CHECK(fake_backlight == 8);

    /* le même jour à 12:00 : veille au niveau de jour, un toucher donne le plein éclairage 20 s */
    setup(1793079900 + 5 * 3600 + 900);
    s = settings_get();
    s->bright_night = 8;
    s->bright_day = 70;
    fake_advance(25);
    CHECK(fake_backlight == 70);
    app_user_activity();
    fake_advance(1);
    CHECK(fake_backlight == 100);
    fake_advance(25);
    CHECK(fake_backlight == 70);
}

/* Redémarrage du poste : app repart de zéro, la plateforme garde l'heure du dernier réveil déclenché */
static void reboot(int64_t utc)
{
    int64_t mark = fake_alarm_mark;
    settings_t saved = *settings_get();
    setup(utc);
    fake_alarm_mark = mark;
    *settings_get() = saved;
}

static void test_reboot_around_alarm(void)
{
    const int64_t T = 1793079900;      /* mardi 27/10/2026 06:45 */
    const alarm_t daily = { true, 6, 45, 0x7F, ALARM_SRC_STATION, 0, 40, 30, 9, TONE_BELL };

    /* Redémarrage à cheval sur l'heure du réveil (installation d'une mise à jour, chien de garde) :
     * il sonne en retard au lieu de sauter au lendemain */
    setup(T - 600);
    settings_get()->alarms[0] = daily;
    fake_advance(30);
    CHECK(app_mode() == APP_STANDBY);
    reboot(T + 25);
    fake_advance(1);
    CHECK(app_mode() == APP_RINGING);
    CHECK(fake_alarm_mark == T);

    /* Il sonne, on l'arrête, le poste redémarre : il ne resonne pas */
    app_alarm_stop();
    CHECK(app_mode() == APP_STANDBY);
    reboot(T + 120);
    fake_advance(5);
    CHECK(app_mode() == APP_STANDBY);
    CHECK(fake_wakeup == T + 86400 + 3600 - 3600 - 90 || fake_wakeup > T);   /* armé pour le lendemain */

    /* Redémarrage plus d'une demi-heure après : trop tard, il attend le lendemain */
    setup(T - 600);
    settings_get()->alarms[0] = daily;
    fake_advance(5);
    reboot(T + 1800 + 60);
    fake_advance(5);
    CHECK(app_mode() == APP_STANDBY);

    /* Redémarrage sans réveil échu : rien ne sonne */
    setup(T - 600);
    settings_get()->alarms[0] = daily;
    fake_advance(5);
    reboot(T - 300);
    fake_advance(5);
    CHECK(app_mode() == APP_STANDBY && fake_wakeup == T - 90);
}

static void test_time_lost(void)
{
    const int64_t T = 1793079900;
    const alarm_t daily = { true, 6, 45, 0x7F, ALARM_SRC_STATION, 0, 40, 30, 9, TONE_BELL };

    /* Courant revenu : le RTC est reparti de zéro. Le poste demande l'heure au DAB tout de suite,
     * puis toutes les 10 minutes, même si l'heure automatique est désactivée */
    setup(946684800);                   /* 1er janvier 2000 */
    fake_clock_set = false;
    settings_get()->alarms[0] = daily;
    settings_get()->auto_time = false;
    fake_radio_state = RADIO_OFF;
    fake_advance(2);
    CHECK(fake_sync_calls == 1);
    CHECK(fake_wakeup == 0);            /* sans heure, aucun réveil armé */
    fake_low_power_calls = 0;
    fake_advance(60);
    CHECK(fake_low_power_calls == 0);   /* la recherche de l'heure n'est pas interrompue par la veille */
    fake_advance(540);
    CHECK(fake_sync_calls == 2);

    /* Le DAB donne l'heure quatre minutes après celle du réveil : il sonne quand même */
    fake_utc = T + 240;
    fake_clock_set = true;
    fake_dab_sync = T + 240;
    fake_advance(1);
    CHECK(app_mode() == APP_RINGING);

    /* Heure réglée à la main juste après l'heure d'un réveil : il ne sonne pas, on est devant le poste */
    setup(946684800);
    fake_clock_set = false;
    settings_get()->alarms[0] = daily;
    fake_radio_state = RADIO_OFF;
    fake_advance(2);
    fake_utc = T + 240;
    fake_clock_set = true;              /* fake_dab_sync reste à 0 : réglage manuel */
    fake_advance(2);
    CHECK(app_mode() == APP_STANDBY && fake_wakeup > T);
}

static void test_ui_hold(void)
{
    /* Un menu ou une fenêtre à l'écran retient la veille, sans compter comme une activité */
    setup(1793079900);
    fake_low_power_calls = 0;
    for (int i = 0; i < 60; i++) {
        app_hold_low_power();
        fake_advance(1);
    }
    CHECK(fake_low_power_calls == 0);
    fake_advance(25);
    CHECK(fake_low_power_calls == 1 && app_low_power_wanted());
    /* une veille déjà demandée est annulée quand l'interface a de nouveau quelque chose à montrer */
    app_hold_low_power();
    CHECK(!app_low_power_wanted());
    /* un arrêt complet demandé au bouton ne l'est pas */
    app_deep_off();
    app_hold_low_power();
    CHECK(app_low_power_wanted());
}

/* Ce que les mises à jour demandent avant de redémarrer le poste (majauto.c, fwupdate_defer) */
static void test_restart_unwelcome(void)
{
    const int64_t T = 1793079900;      /* mardi 27/10/2026 06:45 */
    setup(T - 3600);
    settings_get()->alarms[0] = (alarm_t){ true, 6, 45, 0x7F, ALARM_SRC_STATION, 0, 40, 30, 9, TONE_BELL };
    fake_advance(1);
    CHECK(app_alarm_near(3600) && !app_alarm_near(1800) && !app_restart_unwelcome());
    fake_advance(3600 - 60);
    CHECK(app_restart_unwelcome());    /* dans moins de deux minutes */
    fake_advance(65);
    CHECK(app_mode() == APP_RINGING && app_alarm_near(0) && app_restart_unwelcome());
    app_snooze();                      /* le rappel n'est qu'en mémoire vive : redémarrer le perdrait */
    fake_advance(1);
    CHECK(app_mode() == APP_STANDBY && app_alarm_near(600) && !app_alarm_near(60) && app_restart_unwelcome());
    fake_advance(9 * 60);
    CHECK(app_mode() == APP_RINGING);
    app_alarm_stop();
    fake_advance(1);
    CHECK(!app_alarm_near(1800) && !app_restart_unwelcome());
    app_timer_start(300);
    CHECK(app_alarm_near(0) && app_restart_unwelcome());
    app_timer_start(0);
    CHECK(!app_restart_unwelcome());

    app_user_activity();
    uint32_t idle = app_idle_ms();
    fake_advance(90);
    CHECK(idle == 0 && app_idle_ms() == 90000);

    /* Nuit de 22 h à 7 h (réglages d'origine), heure de Paris (UTC+1 ce jour-là) ; puis pas de nuit */
    settings_t *s = settings_get();
    s->night_from = 22, s->night_to = 7;
    const int64_t midnight = T - 6 * 3600 - 45 * 60;
    CHECK(app_quiet_hours(midnight + 6 * 3600 + 3599) && !app_quiet_hours(midnight + 7 * 3600));
    CHECK(!app_quiet_hours(midnight + 22 * 3600 - 1) && app_quiet_hours(midnight + 22 * 3600));
    s->night_from = s->night_to = 0;
    CHECK(app_quiet_hours(midnight + 9 * 3600 - 1) && !app_quiet_hours(midnight + 9 * 3600));
    CHECK(!app_quiet_hours(midnight + 20 * 3600 - 1) && app_quiet_hours(midnight + 20 * 3600));
    s->night_from = 22, s->night_to = 7;
}

/* Volume, seuil de coupure de l'ampli, et ce qui allume le haut-parleur */
static void test_volume(void)
{
    setup(1793079900);
    settings_t *s = settings_get();
    s->volume_max = 90;
    app_radio_on();

    /* D'origine : l'ampli n'est coupé qu'à zéro */
    CHECK(s->amp_cut == 0 && settings_volume_floor(s) == 1);
    app_set_volume(30);
    CHECK(s->volume == 30 && fake_volume == 30 && !app_volume_cut());
    CHECK(app_speaker_wanted(false, false) && app_click_volume() == 30);
    CHECK(app_volume_step(-29) && s->volume == 1 && app_speaker_wanted(false, false));
    CHECK(app_volume_step(-1) && s->volume == 0 && app_volume_cut());
    CHECK(!app_speaker_wanted(false, false) && app_click_volume() == 0);
    CHECK(!app_volume_step(-1) && s->volume == 0);           /* butée basse */
    CHECK(app_volume_step(1) && s->volume == 1 && app_speaker_wanted(false, false));
    /* butée haute : le volume maximal des réglages */
    CHECK(app_volume_step(200) && s->volume == 90 && !app_volume_step(1) && !app_volume_step(5) && s->volume == 90);
    app_set_volume(100);
    CHECK(s->volume == 90 && fake_volume == 90);

    /* Seuil à 12 : entre zéro et lui, pas de volume. On descend d'un pas à zéro, on remonte d'un pas au seuil */
    s->amp_cut = 12;
    app_set_volume(14);
    CHECK(settings_volume_floor(s) == 12 && s->volume == 14 && !app_volume_cut());
    CHECK(app_volume_step(-1) && app_volume_step(-1) && s->volume == 12 && !app_volume_cut());
    CHECK(app_volume_step(-1) && s->volume == 0 && fake_volume == 0 && app_volume_cut());
    CHECK(!app_speaker_wanted(false, false));
    CHECK(app_volume_step(1) && s->volume == 12 && fake_volume == 12 && app_speaker_wanted(false, false));
    CHECK(app_volume_step(-5) && s->volume == 0);             /* joystick : même cran */
    CHECK(app_volume_step(5) && s->volume == 12);
    CHECK(app_volume_step(5) && s->volume == 17);
    /* en descendant par pas de cinq, on s'arrête au seuil avant de couper */
    CHECK(app_volume_step(-5) && s->volume == 12 && !app_volume_cut());
    CHECK(app_volume_step(5) && app_volume_step(-200) && s->volume == 12);
    CHECK(app_volume_step(-5) && s->volume == 0 && app_volume_cut());
    CHECK(app_volume_step(5) && app_volume_step(5) && s->volume == 17);
    /* un volume demandé dans le vide va au plus proche */
    app_set_volume(5);
    CHECK(s->volume == 0);
    app_set_volume(6);
    CHECK(s->volume == 12);

    /* Ampli coupé pour l'écoute : un réveil, le minuteur ou l'essai d'une sonnerie l'allument quand même */
    app_set_volume(0);
    CHECK(!app_speaker_wanted(false, false));
    CHECK(app_speaker_wanted(true, false));                   /* essai d'une sonnerie dans les réglages */
    app_timer_start(1);
    fake_advance(3);
    CHECK(app_timer_ringing() && app_speaker_wanted(false, false));
    app_timer_dismiss();
    CHECK(!app_speaker_wanted(false, false));
    s->alarms[0].volume = 60;
    app_ring_now(0);
    CHECK(app_mode() == APP_RINGING && app_speaker_wanted(false, false) && fake_volume == 60);
    /* le volume d'écoute changé pendant la sonnerie (doigt resté sur la molette) ne la fait pas taire */
    app_volume_step(-1);
    app_set_volume(0);
    CHECK(fake_volume == 60 && s->volume == 0);
    app_alarm_stop();
    /* en veille : rien, sauf le téléphone qui joue, s'il y a du volume */
    CHECK(app_mode() == APP_STANDBY && !app_speaker_wanted(false, false) && !app_speaker_wanted(false, true));
    s->volume = 40;
    CHECK(!app_speaker_wanted(false, false) && app_speaker_wanted(false, true));

    /* « jamais » : l'ampli reste allumé à zéro, qui n'est plus qu'un silence ; les touches se taisent aussi */
    app_radio_on();
    s->amp_cut = SETTINGS_AMP_CUT_NEVER;
    app_set_volume(3);
    CHECK(settings_volume_floor(s) == 0 && s->volume == 3);
    CHECK(app_volume_step(-5) && s->volume == 0 && !app_volume_cut() && app_speaker_wanted(false, false));
    CHECK(app_click_volume() == 0 && !app_volume_step(-1));

    /* Le seuil ne dépasse jamais le volume maximal : celui-ci reste toujours audible */
    s->amp_cut = 30;
    s->volume_max = 20;
    app_set_volume(20);
    CHECK(settings_volume_floor(s) == 20 && s->volume == 20 && !app_volume_cut());
    CHECK(app_volume_step(-1) && s->volume == 0 && app_volume_step(1) && s->volume == 20);

    /* Réglages relus après un redémarrage : un volume resté dans le vide remonte au seuil ; un seuil
     * invalide redevient celui d'origine */
    s->volume_max = 90;
    s->amp_cut = 10;
    s->volume = 4;
    settings_save();
    fake_advance(3);
    settings_init();
    CHECK(settings_get()->volume == 10 && settings_get()->amp_cut == 10);
    settings_get()->amp_cut = 77;
    settings_save();
    fake_advance(3);
    settings_init();
    CHECK(settings_get()->amp_cut == 0);
    settings_get()->amp_cut = 0;
    app_set_volume(30);
    app_standby();
}

int main(void)
{
    test_volume();
    test_restart_unwelcome();
    test_reboot_around_alarm();
    test_time_lost();
    test_ui_hold();
    test_standby_modes();
    test_backlight();
    test_next_occurrence();
    test_ring_with_preroll();
    test_tone_fallback();
    test_alarm_resets_effects();
    test_lost_reception();
    test_kitchen_timer();
    test_low_power();
    printf("%s (%d échecs)\n", failures ? "ÉCHEC" : "OK", failures);
    return failures != 0;
}
