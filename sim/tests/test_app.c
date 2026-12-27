/* Tests de la logique des réveils (App/app/app.c). */
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "app.h"
#include "clock.h"
#include "duo.h"
#include "fx.h"
#include "platform.h"
#include "replay.h"
#include "settings.h"
#include "stations.h"
#include "sons.h"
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
    fake_web_supported = true;
    fake_web_fail = false;
    fake_web_plays = 0;
    fake_web_delay_ms = 3000;
    radio_stop();
    while (webradio_fav_count()) {
        webradio_t w;
        webradio_fav_get(0, &w, NULL);
        webradio_fav_remove(w.url);
    }
    webradio_set_last(NULL);
    webradio_preset_clear_all();
    app_init();
    /* Les réglages d'origine : app_init() relit ceux que l'essai d'avant a laissés s'écrire (le stockage est
     * commun à tous), et un réglage d'écran ou de veille resté là fausserait l'essai suivant. */
    settings_defaults(settings_get());
    memset(settings_get()->presets, 0, sizeof settings_get()->presets);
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

/* Sons de l'utilisateur (sons.h) : un réveil sonne avec le fichier choisi ; supprimé depuis la page
 * de configuration, le fichier laisse la cloche aux réveils et au minuteur qui s'en servaient, et à eux
 * seuls. */
static void test_user_sounds(void)
{
    setup(1793079900 - 30);
    settings_t *s = settings_get();
    s->alarms[1] = (alarm_t){ true, 6, 45, 0x7F, ALARM_SRC_TONE, 0, 50, 10, 5, SON_TONE_BASE + 2 };
    s->alarms[2] = (alarm_t){ false, 7, 0, 0, ALARM_SRC_TONE, 0, 50, 10, 5, SON_TONE_BASE + 5 };
    s->alarms[3] = (alarm_t){ false, 8, 0, 0, ALARM_SRC_STATION, 0, 50, 10, 5, TONE_CHIME };
    s->timer_tone = SON_TONE_BASE + 2;
    fake_advance(31);
    CHECK(app_mode() == APP_RINGING && fake_tone && fake_tone_id == SON_TONE_BASE + 2);
    app_toggle();
    fake_sons_deleted = 1u << 2;
    fake_advance(1);
    CHECK(s->alarms[1].tone == TONE_BELL && s->timer_tone == TONE_BELL);
    CHECK(s->alarms[2].tone == SON_TONE_BASE + 5 && s->alarms[3].tone == TONE_CHIME);
    CHECK(s->alarms[1].on && s->alarms[1].source == ALARM_SRC_TONE);    /* rien d'autre n'a bougé */
    s->timer_tone = 0;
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

/* ------------------------------------------------ radios en ligne */

static const webradio_t fip_jazz = {.name = "FIP Jazz", .url = "https://icecast.radiofrance.fr/fipjazz-hifi.aac",
                                    .country = "FR", .codec = 'A', .kbps = 192};

/* Réveil sur une radio en ligne favorite : elle est demandée pendant le pré-démarrage, dès que le
 * module a redémarré, et s'entend à l'heure dite */
static void test_web_alarm(void)
{
    setup(1793079900 - 300);        /* mardi 27/10/2026 06:40 */
    settings_t *s = settings_get();
    CHECK(webradio_fav_add(&fip_jazz));
    uint16_t uid = webradio_fav_uid(fip_jazz.url);
    CHECK(uid != 0);
    s->alarms[0] = (alarm_t){ true, 6, 45, 0x7F, ALARM_SRC_WEB, uid, 40, 30, 9, TONE_BELL };
    fake_web_supported = false;     /* en veille, le module est éteint */
    fake_advance(205);              /* T-95 s */
    CHECK(fake_web_plays == 0 && !fake_muted);
    fake_advance(10);               /* T-85 s : pré-démarrage, le module n'est pas encore là */
    CHECK(fake_muted && fake_web_plays == 0 && app_mode() == APP_STANDBY && fake_playing_sid == 0);
    CHECK(!app_low_power_wanted());
    fake_web_supported = true;      /* il s'est présenté */
    fake_advance(1);
    CHECK(fake_web_plays == 1 && !fake_web_playing());
    fake_advance(5);
    CHECK(fake_web_playing() && fake_muted && fake_web_plays == 1);
    fake_advance(80);               /* l'heure */
    CHECK(app_mode() == APP_RINGING && app_ringing_alarm() == 0);
    CHECK(!fake_muted && fake_fade_calls == 1 && fake_volume == 40);
    CHECK(fake_web_plays == 1);     /* pas redemandée : elle jouait déjà */
    fake_advance(300);
    CHECK(!fake_tone && !app_ringing_tone() && fake_web_playing() && fake_web_plays == 1);
    CHECK(fake_playing_sid == 0);   /* le DAB+ n'a pas été allumé pour autant */
    /* le flux se perd en pleine sonnerie : redemandé, il revient avant que la sonnerie ne parte */
    fake_web_drop();
    fake_advance(2);
    CHECK(fake_web_plays == 2 && !fake_tone);
    fake_advance(10);
    CHECK(fake_web_playing() && !fake_tone);
    /* rappel : tout s'arrête, puis la radio en ligne revient */
    app_snooze();
    CHECK(app_mode() == APP_STANDBY && !fake_web_playing());
    fake_advance(60);
    CHECK(fake_web_plays == 2);     /* rien n'est demandé entre-temps */
    fake_advance(8 * 60 + 1);
    CHECK(app_mode() == APP_RINGING && fake_web_plays == 3);
    fake_advance(10);
    CHECK(fake_web_playing() && !fake_tone);
    app_alarm_stop();
    CHECK(app_mode() == APP_STANDBY && !fake_web_playing());
    fake_advance(3600);
    CHECK(app_mode() == APP_STANDBY && fake_web_plays == 3);

    /* on écoutait justement cette station, en pause, quand l'heure arrive : elle repart, sans être
     * redemandée, et la sonnerie n'a pas à s'en mêler */
    setup(1793079900 - 600);
    s = settings_get();
    CHECK(webradio_fav_add(&fip_jazz));
    s->alarms[0] = (alarm_t){ true, 6, 45, 0x7F, ALARM_SRC_WEB, webradio_fav_uid(fip_jazz.url), 40, 30, 9, TONE_BELL };
    app_radio_on();
    app_play_web(&fip_jazz);
    fake_advance(10);
    CHECK(fake_web_playing() && fake_web_plays == 1);
    replay_pause(true);
    CHECK(!fake_web_playing() && fake_web_active());
    fake_advance(590);
    CHECK(app_mode() == APP_RINGING);
    fake_advance(2);
    CHECK(fake_web_playing() && fake_web_plays == 1 && !fake_tone);
    fake_advance(120);
    CHECK(fake_web_playing() && !fake_tone);
    app_alarm_stop();
}

/* Pas de Wi-Fi, station muette, module absent, favorite retirée : la sonnerie prend le relais */
static void test_web_alarm_fallback(void)
{
    /* la demande échoue aussitôt (aucun réseau Wi-Fi) : redemandée toutes les 5 s, puis la sonnerie
     * 20 s après l'heure */
    setup(1793079900 - 300);
    settings_t *s = settings_get();
    CHECK(webradio_fav_add(&fip_jazz));
    uint16_t uid = webradio_fav_uid(fip_jazz.url);
    s->alarms[0] = (alarm_t){ true, 6, 45, 0x7F, ALARM_SRC_WEB, uid, 40, 30, 9, TONE_SYNTH };
    fake_web_fail = true;
    fake_advance(300);
    CHECK(app_mode() == APP_RINGING && !fake_tone);
    CHECK(fake_web_plays >= 15 && fake_web_plays <= 19);    /* 85 s de pré-démarrage, une demande par 5 s */
    fake_advance(15);
    CHECK(!fake_tone && !app_ringing_tone());
    fake_advance(7);
    CHECK(fake_tone && fake_tone_id == TONE_SYNTH && app_ringing_tone() && !fake_muted);
    int plays = fake_web_plays;
    fake_advance(120);
    CHECK(fake_web_plays == plays);         /* la sonnerie joue : on ne redemande plus rien */
    app_alarm_stop();
    CHECK(!fake_tone && app_mode() == APP_STANDBY);

    /* elle se connecte sans jamais rien faire entendre */
    setup(1793079900 - 300);
    s = settings_get();
    CHECK(webradio_fav_add(&fip_jazz));
    s->alarms[0] = (alarm_t){ true, 6, 45, 0x7F, ALARM_SRC_WEB, webradio_fav_uid(fip_jazz.url), 40, 30, 9, TONE_BELL };
    fake_web_delay_ms = UINT32_MAX;
    fake_advance(300);
    CHECK(app_mode() == APP_RINGING && !fake_tone && fake_web_plays == 1);
    fake_advance(22);
    CHECK(fake_tone && fake_tone_id == TONE_BELL && !fake_web_playing());
    app_alarm_stop();

    /* réveil qui tombe radio allumée, donc sans pré-démarrage : une minute lui est laissée. Ici le
     * module ne répond pas du tout. */
    setup(1793079900 - 30);
    s = settings_get();
    CHECK(webradio_fav_add(&fip_jazz));
    s->alarms[0] = (alarm_t){ true, 6, 45, 0, ALARM_SRC_WEB, webradio_fav_uid(fip_jazz.url), 40, 30, 9, TONE_BELL };
    app_radio_on();
    fake_web_supported = false;
    fake_advance(31);
    CHECK(app_mode() == APP_RINGING && !fake_tone && fake_playing_sid == 0xF204);
    fake_advance(55);
    CHECK(!fake_tone && fake_web_plays == 0);
    fake_advance(8);
    CHECK(fake_tone && fake_playing_sid == 0);
    app_alarm_stop();

    /* la favorite a été retirée : le réveil sonne à l'heure, sans rien attendre */
    setup(1793079900 - 300);
    s = settings_get();
    s->alarms[0] = (alarm_t){ true, 6, 45, 0x7F, ALARM_SRC_WEB, 77, 40, 30, 9, TONE_DIGITAL };
    fake_advance(250);
    CHECK(!fake_muted && fake_web_plays == 0 && fake_playing_sid == 0);    /* pas de pré-démarrage */
    fake_advance(51);
    CHECK(app_mode() == APP_RINGING && fake_tone && fake_tone_id == TONE_DIGITAL && fake_web_plays == 0);
    app_alarm_stop();

    /* elle jouait, le Wi-Fi tombe pour de bon : sonnerie 20 s plus tard */
    setup(1793079900 - 300);
    s = settings_get();
    CHECK(webradio_fav_add(&fip_jazz));
    s->alarms[0] = (alarm_t){ true, 6, 45, 0x7F, ALARM_SRC_WEB, webradio_fav_uid(fip_jazz.url), 40, 30, 9, TONE_BELL };
    fake_advance(400);
    CHECK(app_mode() == APP_RINGING && fake_web_playing() && !fake_tone);
    fake_web_fail = true;
    fake_web_drop();
    fake_advance(18);
    CHECK(!fake_tone);
    fake_advance(5);
    CHECK(fake_tone);
    app_alarm_stop();

    /* réveil désactivé pendant le pré-démarrage : la radio en ligne s'arrête */
    setup(1793079900 - 300);
    s = settings_get();
    CHECK(webradio_fav_add(&fip_jazz));
    s->alarms[0] = (alarm_t){ true, 6, 45, 0x7F, ALARM_SRC_WEB, webradio_fav_uid(fip_jazz.url), 40, 30, 9, TONE_BELL };
    fake_advance(240);
    CHECK(fake_web_playing() && fake_muted);
    s->alarms[0].on = false;
    fake_advance(2);
    CHECK(!fake_web_playing() && !fake_muted);
    int n = fake_web_plays;
    fake_advance(120);
    CHECK(app_mode() == APP_STANDBY && fake_web_plays == n && !fake_tone);
}

/* La radio en ligne qu'on écoutait reprend quand on rallume le poste ; pas si l'on était revenu au DAB+ */
static void test_web_resume(void)
{
    webradio_t w;
    setup(1793079900 - 7200);
    app_radio_on();
    CHECK(fake_playing_sid == 0xF204 && fake_web_plays == 0);
    app_play_web(&fip_jazz);
    CHECK(fake_web_plays == 1 && webradio_last(&w) && !strcmp(w.url, fip_jazz.url) && app_mode() == APP_RADIO);
    CHECK(fake_playing_sid == 0xF204);      /* le DAB+ reste accordé dessous */
    fake_advance(60);
    CHECK(fake_web_playing() && fake_web_plays == 1);
    app_standby();
    fake_advance(1);                        /* le son descend d'abord, la radio s'arrête ensuite */
    CHECK(!fake_web_playing() && fake_playing_sid == 0);
    fake_advance(600);
    CHECK(fake_web_plays == 1);
    /* rallumé : le DAB+ tout de suite, la radio en ligne dès que le module s'est présenté */
    fake_web_supported = false;
    app_radio_on();
    CHECK(fake_playing_sid == 0xF204);
    fake_advance(3);
    CHECK(fake_web_plays == 1);
    fake_web_supported = true;
    fake_advance(1);
    CHECK(fake_web_plays == 2);
    fake_advance(10);
    CHECK(fake_web_playing() && fake_playing_sid == 0xF204);
    fake_advance(120);
    CHECK(fake_web_plays == 2);             /* une fois qu'on l'entend, plus rien n'est redemandé */
    /* elle se perd plus tard : on reste au DAB+, sans la redemander dans le dos de l'auditeur */
    fake_web_drop();
    fake_advance(60);
    CHECK(fake_web_plays == 2 && !fake_web_playing());
    /* éteint, rallumé : nouvel essai. Elle échoue (le lecteur dit pourquoi, une fois) : on en reste
     * au DAB+, sans insister */
    app_standby();
    fake_web_fail = true;
    app_radio_on();
    fake_advance(60);
    int n = fake_web_plays;
    CHECK(n == 3 && fake_playing_sid == 0xF204 && !fake_web_active());
    fake_advance(120);
    CHECK(fake_web_plays == n);
    fake_web_fail = false;
    /* elle se connecte sans jamais rien faire entendre : au bout de trente secondes on la lâche, pour
     * que le DAB+, accordé dessous, s'entende */
    app_standby();
    fake_web_delay_ms = UINT32_MAX;
    app_radio_on();
    fake_advance(25);
    CHECK(fake_web_plays == n + 1 && fake_web_active() && !fake_web_playing());
    fake_advance(10);
    CHECK(!fake_web_active() && fake_playing_sid == 0xF204);
    fake_advance(120);
    CHECK(fake_web_plays == n + 1 && !fake_web_active());
    fake_web_delay_ms = 3000;
    n = fake_web_plays;
    /* le module tarde à se présenter : la demande part quand il est là, même vingt secondes après,
     * et elle a ses trente secondes à elle */
    app_standby();
    fake_advance(2);                        /* le son descendu, la radio arrêtée */
    fake_web_supported = false;
    app_radio_on();
    fake_advance(20);
    CHECK(fake_web_plays == n);
    fake_web_supported = true;
    fake_advance(2);
    CHECK(fake_web_plays == n + 1);
    fake_advance(10);
    CHECK(fake_web_playing());
    n = fake_web_plays;
    /* il ne vient pas du tout : au bout de trente secondes on n'attend plus */
    app_standby();
    fake_advance(2);                        /* le son descendu, la radio arrêtée */
    fake_web_supported = false;
    app_radio_on();
    fake_advance(40);
    fake_web_supported = true;
    fake_advance(20);
    CHECK(fake_web_plays == n && !fake_web_active());
    /* l'auditeur choisit une station DAB+ pendant que la reprise se prépare : elle est abandonnée */
    app_standby();
    fake_advance(2);                        /* le son descendu, la radio arrêtée */
    fake_web_supported = false;
    app_radio_on();
    app_play_station(0xF204);
    fake_web_supported = true;
    fake_advance(20);
    CHECK(fake_web_plays == n && !webradio_last(&w));
    app_standby();
    app_radio_on();
    fake_advance(20);
    CHECK(fake_web_plays == n);             /* et le poste ne la reprend plus en se rallumant */
    /* choisir une station DAB+ pendant l'écoute l'arrête et l'oublie aussi */
    app_play_web(&fip_jazz);
    fake_advance(5);
    CHECK(fake_web_playing() && webradio_last(&w));
    int calls = fake_play_calls;
    app_play_station(0xF204);
    CHECK(!fake_web_playing() && !webradio_last(&w) && fake_playing_sid == 0xF204);
    CHECK(fake_play_calls == calls);        /* elle était restée accordée dessous : pas de nouvel accord */
    /* sans radio en ligne par-dessus, la redemander refait l'accord, comme avant */
    app_play_station(0xF204);
    CHECK(fake_play_calls == calls + 1);
    /* un réveil DAB+ qui sonne pendant l'écoute d'une radio en ligne l'arrête */
    app_play_web(&fip_jazz);
    fake_advance(5);
    settings_get()->alarms[0] = (alarm_t){ true, 6, 45, 0, ALARM_SRC_STATION, 0, 40, 30, 9, TONE_BELL };
    app_ring_now(0);
    CHECK(app_mode() == APP_RINGING && !fake_web_playing() && fake_playing_sid == 0xF204);
    app_alarm_stop();
}

/* Présélections : une touche garde une station DAB+ ou une radio en ligne, jamais les deux, et une
 * station n'occupe qu'une touche */
static void test_presets(void)
{
    static const webradio_t nova = {.name = "Radio Nova", .url = "http://novazz.ice.infomaniak.ch/novazz-128.mp3",
                                    .country = "FR", .codec = 'M', .kbps = 128};
    char name[WEBRADIO_NAME_MAX];
    webradio_t w;
    setup(1793079900 - 7200);
    settings_t *s = settings_get();
    station_t both[2] = {{ .sid = 0xF204, .eid = 0xF001, .khz = 176640, .ascty = 63, .bitrate = 88 },
                         { .sid = 0xF201, .eid = 0xF001, .khz = 176640, .ascty = 63, .bitrate = 88 }};
    strcpy(both[0].label, "FIP");
    strcpy(both[1].label, "FRANCE INTER");
    stations_merge_ensemble(0xF001, both, 2);
    for (int i = 0; i < PRESETS_MAX; i++)
        CHECK(app_preset_get(i, name, sizeof name) == APP_PRESET_EMPTY && !name[0]);

    /* une station DAB+, puis une radio en ligne sur la touche voisine */
    app_preset_store_station(0, 0xF204);
    CHECK(app_preset_get(0, name, sizeof name) == APP_PRESET_DAB && !strcmp(name, "FIP"));
    CHECK(app_preset_store_web(1, &fip_jazz));
    CHECK(app_preset_get(1, name, sizeof name) == APP_PRESET_WEB && !strcmp(name, "FIP Jazz"));
    CHECK(webradio_preset_find(fip_jazz.url) == 1 && webradio_preset_get(1, &w) && !strcmp(w.url, fip_jazz.url));
    CHECK(w.codec == 'A' && w.kbps == 192 && !strcmp(w.country, "FR"));
    /* un nom trop court pour le tampon est coupé, pas débordé */
    char tiny[4];
    CHECK(app_preset_get(1, tiny, sizeof tiny) == APP_PRESET_WEB && !strcmp(tiny, "FIP"));
    CHECK(app_preset_get(1, NULL, 0) == APP_PRESET_WEB);

    /* une station DAB+ prend la touche d'une radio en ligne, et l'inverse */
    app_preset_store_station(1, 0xF201);
    CHECK(app_preset_get(1, name, sizeof name) == APP_PRESET_DAB && !strcmp(name, "FRANCE INTER"));
    CHECK(webradio_preset_find(fip_jazz.url) < 0 && !webradio_preset_get(1, &w));
    CHECK(app_preset_store_web(0, &fip_jazz));
    CHECK(app_preset_get(0, name, sizeof name) == APP_PRESET_WEB && s->presets[0] == 0);

    /* une station n'occupe qu'une touche : mémorisée ailleurs, elle quitte la première */
    CHECK(app_preset_store_web(2, &fip_jazz));
    CHECK(app_preset_get(0, NULL, 0) == APP_PRESET_EMPTY && app_preset_get(2, NULL, 0) == APP_PRESET_WEB);
    app_preset_store_station(3, 0xF201);
    CHECK(app_preset_get(1, NULL, 0) == APP_PRESET_EMPTY && app_preset_get(3, NULL, 0) == APP_PRESET_DAB);
    /* remémorisée sur sa propre touche : rien ne bouge */
    uint32_t seq = webradio_preset_seq();
    CHECK(app_preset_store_web(2, &fip_jazz) && webradio_preset_seq() == seq);

    /* ce qui n'est pas une station n'est pas gardé, et un numéro hors limites ne touche à rien */
    webradio_t empty = {0};
    CHECK(!app_preset_store_web(4, &empty) && app_preset_get(4, NULL, 0) == APP_PRESET_EMPTY);
    CHECK(!app_preset_store_web(PRESETS_MAX, &fip_jazz) && !app_preset_store_web(-1, &fip_jazz));
    app_preset_store_station(PRESETS_MAX, 0xF204);
    app_preset_store_station(4, 0);
    CHECK(app_preset_get(4, NULL, 0) == APP_PRESET_EMPTY && app_preset_get(PRESETS_MAX, NULL, 0) == APP_PRESET_EMPTY);
    /* une station DAB+ disparue de la liste : la touche compte pour libre */
    s->presets[6] = 0xDEAD;
    CHECK(app_preset_get(6, name, sizeof name) == APP_PRESET_EMPTY && !name[0]);
    s->presets[6] = 0;

    /* les touches jouent l'une ou l'autre sorte ; choisir une station DAB+ quitte la radio en ligne */
    app_radio_on();
    CHECK(fake_playing_sid == 0xF204 && fake_web_plays == 0);
    app_play_preset(2);
    fake_advance(5);
    CHECK(fake_web_playing() && fake_web_plays == 1 && webradio_last(&w) && !strcmp(w.url, fip_jazz.url));
    CHECK(fake_playing_sid == 0xF204);      /* le DAB+ reste accordé dessous */
    app_play_preset(3);
    CHECK(fake_playing_sid == 0xF201 && !fake_web_active() && !webradio_last(&w) && s->last_sid == 0xF201);
    app_play_preset(7);                     /* touche libre : rien */
    app_play_preset(PRESETS_MAX);
    CHECK(fake_playing_sid == 0xF201 && fake_web_plays == 1);

    /* le joystick passe d'une touche occupée à la suivante, DAB+ ou en ligne : ici 2 (en ligne),
     * 3 (FRANCE INTER) et 5 (FIP) */
    app_preset_store_station(5, 0xF204);
    app_preset_step(1);
    CHECK(fake_playing_sid == 0xF204 && !fake_web_active());
    app_preset_step(1);
    fake_advance(5);
    CHECK(fake_web_playing() && fake_web_plays == 2);
    app_preset_step(1);
    CHECK(fake_playing_sid == 0xF201 && !fake_web_active());
    app_preset_step(-1);
    fake_advance(5);
    CHECK(fake_web_playing() && fake_web_plays == 3);
    app_preset_step(-1);
    CHECK(fake_playing_sid == 0xF204 && !fake_web_active());
    /* sans module, les radios en ligne sont sautées */
    fake_web_supported = false;
    app_preset_step(1);
    CHECK(fake_playing_sid == 0xF201 && fake_web_plays == 3);
    app_preset_step(-1);
    app_preset_step(-1);
    CHECK(fake_playing_sid == 0xF201 && fake_web_plays == 3);
    fake_web_supported = true;
    /* une radio en ligne qui n'est sur aucune touche : le joystick part de la première touche occupée */
    app_play_web(&nova);
    fake_advance(5);
    CHECK(fake_web_playing() && fake_web_plays == 4);
    app_preset_step(1);
    fake_advance(5);
    CHECK(fake_web_playing() && fake_web_plays == 5 && webradio_last(&w) && !strcmp(w.url, fip_jazz.url));

    /* une seule touche occupée, celle qu'on écoute : le joystick ne la redemande pas (le son se
     * couperait le temps de rouvrir le flux) */
    app_presets_clear();
    for (int i = 0; i < PRESETS_MAX; i++)
        CHECK(app_preset_get(i, NULL, 0) == APP_PRESET_EMPTY && !webradio_preset_get(i, &w) && !s->presets[i]);
    CHECK(app_preset_store_web(0, &fip_jazz));
    app_play_preset(0);
    fake_advance(5);
    int n = fake_web_plays;
    app_preset_step(1);
    app_preset_step(-1);
    CHECK(fake_web_plays == n && fake_web_playing());
    /* aucune touche occupée : le joystick ne fait rien */
    app_presets_clear();
    int calls = fake_play_calls;
    app_preset_step(1);
    CHECK(fake_web_plays == n && fake_play_calls == calls);

    /* Les deux mémoires s'écrivent séparément : après une coupure de courant entre les deux, une
     * touche peut garder l'une et l'autre. Au démarrage, la radio en ligne, mémorisée en dernier, reste. */
    app_standby();
    CHECK(webradio_preset_set(4, &nova));
    s->presets[4] = 0xF204;
    s->presets[5] = 0xF201;
    settings_save();
    fake_advance(3);            /* le temps que les réglages soient écrits */
    app_init();
    stations_merge_ensemble(0xF001, both, 2);   /* la liste des stations n'est pas enregistrée par cet essai */
    s = settings_get();
    CHECK(s->presets[4] == 0 && s->presets[5] == 0xF201);
    CHECK(app_preset_get(4, name, sizeof name) == APP_PRESET_WEB && !strcmp(name, "Radio Nova"));
    CHECK(app_preset_get(5, name, sizeof name) == APP_PRESET_DAB && !strcmp(name, "FRANCE INTER"));
    app_presets_clear();
}

/* Allumage et extinction en douceur du son */
static void test_soft_power(void)
{
    settings_t *s;
    setup(1793079900 + 5 * 3600 + 900);     /* le jour */
    s = settings_get();
    s->volume = 40;
    fake_bt = (btctl_status_t){0};
    fake_soft_starts = fake_fade_outs = 0;

    /* allumé par l'utilisateur : le son montera à partir du premier son sorti */
    app_radio_on();
    CHECK(fake_soft_starts == 1 && fake_playing_sid == 0xF204 && app_mode() == APP_RADIO);
    fake_advance(5);
    CHECK(fake_soft_starts == 1);
    /* éteint : le son descend d'abord. La veille est là tout de suite pour l'écran ; la radio joue encore,
     * l'ampli reste, la basse consommation attend ; puis la radio s'arrête. */
    fake_stop_calls = fake_low_power_calls = 0;
    app_standby();
    CHECK(app_mode() == APP_STANDBY && fake_fade_outs == 1 && fake_fading && fake_stop_calls == 0 && fake_playing_sid == 0xF204);
    CHECK(app_speaker_wanted(false, false));
    fake_ms += 400;
    app_tick();
    CHECK(fake_stop_calls == 0 && app_speaker_wanted(false, false) && fake_low_power_calls == 0);
    fake_ms += 500;                         /* la descente est finie (0,7 s) : l'arrêt attend encore un peu */
    app_tick();
    CHECK(fake_stop_calls == 0 && app_speaker_wanted(false, false));
    fake_ms += 150;
    app_tick();
    CHECK(fake_stop_calls == 1 && fake_playing_sid == 0 && !fake_fading && !app_speaker_wanted(false, false));
    fake_advance(30);
    CHECK(fake_stop_calls == 1 && fake_low_power_calls == 1);      /* arrêtée une fois, et la veille suit son cours */

    /* rallumé pendant la descente : elle est annulée, rien ne s'arrête, le son remonte */
    app_radio_on();
    fake_advance(5);
    fake_stop_calls = 0;
    fake_soft_starts = 0;
    app_standby();
    fake_ms += 200;
    app_tick();
    CHECK(fake_fading);
    fake_play_calls = 0;
    app_radio_on();
    CHECK(!fake_fading && fake_soft_starts == 1 && app_mode() == APP_RADIO);
    CHECK(fake_play_calls == 0);            /* la station joue encore : pas de nouvel accord */
    fake_advance(5);
    CHECK(fake_stop_calls == 0 && fake_playing_sid == 0xF204);

    /* un réveil sonne pendant la descente : elle est annulée, et l'arrêt différé ne vient pas le couper */
    s->alarms[0] = (alarm_t){.on = true, .hh = 7, .mm = 0, .days = 0x7F, .source = ALARM_SRC_STATION, .sid = 0xF204, .volume = 30};
    app_standby();
    CHECK(fake_fading);
    fake_stop_calls = fake_play_calls = 0;
    app_ring_now(0);
    /* (l'arrêt est fait tout de suite, puis le réveil part d'une radio arrêtée, comme d'habitude) */
    CHECK(!fake_fading && app_mode() == APP_RINGING && fake_stop_calls == 1 && fake_play_calls == 1);
    fake_stop_calls = 0;
    fake_advance(3);
    CHECK(fake_stop_calls == 0 && app_mode() == APP_RINGING && fake_playing_sid == 0xF204);
    /* le réveil arrêté : tout de suite, sans fondu ; rallumer après un réveil : pas de fondu non plus, il joue déjà */
    fake_fade_outs = 0;
    app_alarm_stop();
    CHECK(fake_stop_calls == 1 && fake_fade_outs == 0 && !fake_fading);
    app_ring_now(0);
    fake_soft_starts = 0;
    app_radio_on();
    CHECK(fake_soft_starts == 0 && app_mode() == APP_RADIO);
    s->alarms[0].on = false;
    fake_advance(5);

    /* arrêt complet (appui long) : tout de suite, la carte s'arrête dans la foulée */
    fake_stop_calls = fake_fade_outs = 0;
    app_deep_off();
    CHECK(fake_stop_calls >= 1 && !fake_fading && fake_playing_sid == 0);
    app_user_activity();

    /* rien à descendre : volume sous le seuil où l'ampli est coupé, radio pas encore accordée, ou en sourdine */
    app_radio_on();
    fake_advance(5);
    s->volume = 0;
    fake_stop_calls = fake_fade_outs = 0;
    app_standby();
    CHECK(fake_fade_outs == 0 && fake_stop_calls == 1);
    s->volume = 40;
    app_radio_on();
    fake_radio_state = RADIO_TUNING;
    fake_stop_calls = 0;
    app_standby();
    CHECK(fake_fade_outs == 0 && fake_stop_calls == 1);
    fake_radio_state = RADIO_PLAYING;

    /* le téléphone joue : rien ne l'interrompt. Pas de montée si on allume le poste, pas de descente si on
     * l'éteint : lui continue de jouer poste en veille. */
    fake_bt.phone = fake_bt.phone_playing = true;
    fake_soft_starts = fake_fade_outs = 0;
    app_radio_on();
    CHECK(fake_soft_starts == 0);
    fake_advance(3);
    fake_stop_calls = 0;
    app_standby();
    CHECK(fake_fade_outs == 0 && fake_stop_calls == 1 && !fake_fading);
    fake_bt = (btctl_status_t){0};

    /* le direct en pause, ou en sourdine : rien ne s'entend, rien à descendre */
    app_radio_on();
    fake_advance(3);
    fake_paused = true;
    fake_stop_calls = fake_fade_outs = 0;
    app_standby();
    CHECK(fake_fade_outs == 0 && fake_stop_calls == 1);
    fake_paused = false;
    app_radio_on();
    fake_advance(3);
    fake_muted = true;
    fake_stop_calls = 0;
    app_standby();
    CHECK(fake_fade_outs == 0 && fake_stop_calls == 1);
    fake_muted = false;

    /* Une émission en replay s'éteint en douceur elle aussi, même sans DAB+ dessous (pas de réception) ;
     * pendant qu'elle se charge, il n'y a rien à descendre. */
    fake_radio_state = RADIO_TUNING;
    app_radio_on();
    fake_advance(3);
    fake_episode(true);
    fake_advance(1);                        /* elle se charge encore (trois secondes) */
    fake_stop_calls = fake_fade_outs = 0;
    app_standby();
    CHECK(fake_fade_outs == 0 && fake_stop_calls == 1);
    app_radio_on();
    fake_advance(3);
    fake_episode(true);
    fake_advance(5);                        /* elle joue */
    fake_stop_calls = fake_fade_outs = 0;
    app_standby();
    CHECK(fake_fade_outs == 1 && fake_stop_calls == 0);
    fake_advance(2);
    CHECK(fake_stop_calls == 1);
    fake_episode(false);
    fake_radio_state = RADIO_PLAYING;

    /* L'heure du poste n'est pas connue : en veille il la demande au DAB+. Pendant la descente du son, la
     * demande attend : sinon elle interromprait la radio sans la remettre à l'heure, et l'arrêt ne viendrait
     * jamais (radio allumée en veille, poste qui ne s'endort plus). */
    fake_clock_set = false;
    app_radio_on();
    fake_advance(3);
    fake_sync_calls = fake_stop_calls = 0;
    app_standby();
    fake_ms += 400;
    app_tick();
    CHECK(fake_sync_calls == 0 && fake_stop_calls == 0 && fake_fading);
    fake_advance(2);
    CHECK(fake_stop_calls == 1 && fake_playing_sid == 0 && fake_sync_calls >= 1);
    fake_clock_set = true;
    /* de même à 03 h 30, heure de la remise à l'heure de la nuit */
    setup(1793079900 - 3 * 3600 - 900 - 20);            /* 03:29:40 */
    s = settings_get();
    s->volume = 40;
    s->auto_time = true;
    app_radio_on();
    fake_advance(19);                       /* 03:29:59 */
    fake_sync_calls = fake_stop_calls = 0;
    app_standby();
    fake_advance(5);
    CHECK(fake_stop_calls == 1 && fake_playing_sid == 0 && fake_sync_calls == 1);

    /* Le pré-démarrage d'un réveil tombe pendant la descente : l'arrêt est fait d'abord, puis la station du
     * réveil est accordée en sourdine, comme depuis une radio arrêtée */
    setup(1793079900 + 5 * 3600 + 900);
    s = settings_get();
    s->volume = 40;
    app_radio_on();
    fake_advance(3);
    {
        struct tm l;
        clock_now(&l);
        int m = l.tm_hour * 60 + l.tm_min + 1;      /* dans une minute au plus : le pré-démarrage part aussitôt */
        s->alarms[0] = (alarm_t){.on = true, .hh = (uint8_t)(m / 60 % 24), .mm = (uint8_t)(m % 60), .days = 0x7F,
                                 .source = ALARM_SRC_STATION, .sid = 0xF204, .volume = 30, .snooze_min = 9};
        settings_save();
    }
    fake_advance(1);
    fake_stop_calls = fake_play_calls = 0;
    app_standby();
    CHECK(fake_fading && fake_stop_calls == 0);
    fake_ms += 200;
    app_tick();
    CHECK(fake_stop_calls == 1 && fake_play_calls == 1 && fake_muted && fake_playing_sid == 0xF204 && !fake_fading);
    fake_advance(3);
    CHECK(fake_stop_calls == 1 && fake_playing_sid == 0xF204);     /* l'arrêt différé ne vient pas l'arrêter */
    fake_advance(70);
    CHECK(app_mode() == APP_RINGING && fake_playing_sid == 0xF204 && !fake_muted);
    app_alarm_stop();
    s->alarms[0].on = false;
}

/* Trois notes de cloche quand l'écoute change : montantes vers le replay ou le téléphone, descendantes au
 * retour à la radio */
static void test_source_chime(void)
{
    settings_t *s;
    setup(1793079900 + 5 * 3600 + 900);
    s = settings_get();
    s->volume = 40;
    fake_bt = (btctl_status_t){0};
    fake_bips_left = 0;
    fake_web_delay_ms = 3000;
    app_radio_on();
    fake_overlay_calls = 0;
    fake_advance(5);
    CHECK(fake_overlay_calls == 0);         /* allumer le poste n'est pas un changement d'écoute */

    /* une émission en replay : montantes dès qu'elle est demandée (le DAB+ se tait à ce moment-là), au volume
     * de l'écoute ; rien de plus quand elle se met à jouer, ni si on la met en pause */
    fake_episode(true);
    fake_advance(1);
    CHECK(fake_overlay_calls == 1 && fake_overlay_tone == TONE_SWITCH_UP && fake_overlay_volume == 40);
    fake_advance(10);
    replay_pause(true);
    fake_advance(5);
    replay_pause(false);
    fake_advance(5);
    CHECK(fake_overlay_calls == 1);
    /* elle finit : descendantes */
    fake_episode(false);
    fake_advance(1);
    CHECK(fake_overlay_calls == 2 && fake_overlay_tone == TONE_SWITCH_DOWN);

    /* le téléphone : le son d'une notification prend la place de la radio une seconde, sans notes */
    fake_bt.phone = true;
    fake_bt.phone_playing = true;
    fake_advance(1);
    fake_bt.phone_playing = false;
    fake_advance(5);
    CHECK(fake_overlay_calls == 2);
    /* il joue pour de bon : montantes au bout d'une seconde et demie ; il s'arrête : descendantes */
    fake_bt.phone_playing = true;
    app_tick();
    fake_ms += 1000;
    app_tick();
    CHECK(fake_overlay_calls == 2);
    fake_advance(1);
    CHECK(fake_overlay_calls == 3 && fake_overlay_tone == TONE_SWITCH_UP);
    fake_advance(30);
    fake_bt.phone_playing = false;
    app_tick();
    fake_ms += 200;
    app_tick();
    CHECK(fake_overlay_calls == 3);         /* un trou d'un instant dans son flux n'est pas un retour à la radio */
    fake_ms += 200;
    app_tick();
    CHECK(fake_overlay_calls == 4 && fake_overlay_tone == TONE_SWITCH_DOWN);
    fake_advance(5);
    /* deux changements coup sur coup : les secondes notes remplacent les premières, encore en train de sonner */
    fake_episode(true);
    fake_advance(1);
    CHECK(fake_overlay_calls == 5 && fake_overlay && radio_tone_active());
    fake_episode(false);
    app_tick();
    fake_ms += 400;
    app_tick();
    CHECK(fake_overlay_calls == 6 && fake_overlay_tone == TONE_SWITCH_DOWN);
    fake_advance(5);
    fake_overlay_calls = 4;
    /* l'essai d'une sonnerie est en cours (écran des réveils) : il n'y a qu'une voie superposée, les notes ne
     * la lui prennent pas */
    radio_overlay(TONE_BELL, 8000, 50);
    fake_overlay_calls = 4;
    fake_episode(true);
    fake_advance(2);
    CHECK(fake_overlay_calls == 4 && fake_overlay_tone == TONE_BELL && radio_tone_active());
    fake_episode(false);
    fake_advance(2);
    CHECK(fake_overlay_calls == 4 && fake_overlay_tone == TONE_BELL);
    fake_advance(10);
    CHECK(!radio_tone_active());

    /* L'enceinte Bluetooth joue seule : son programme suit une pente plus douce que celle du poste, les notes
     * prennent le volume qui tombe dessus. Poste et enceinte ensemble : le volume de l'écoute, comme sans elle. */
    fake_duo = (duoctl_status_t){.speaker = true, .mode = DUO_OFF};
    fake_episode(true);
    fake_advance(1);
    CHECK(fake_overlay_calls == 5 && fake_overlay_volume == 60);       /* 40 → 60 */
    s->volume = 70;
    fake_episode(false);
    fake_advance(3);
    CHECK(fake_overlay_calls == 6 && fake_overlay_volume == 85);       /* 70 → 85 */
    fake_duo.mode = DUO_BOTH;
    fake_episode(true);
    fake_advance(3);
    CHECK(fake_overlay_calls == 7 && fake_overlay_volume == 70);
    fake_duo = (duoctl_status_t){0};
    s->volume = 40;
    fake_episode(false);
    fake_advance(5);
    fake_overlay_calls = 4;

    /* le téléphone par-dessus une émission, puis l'émission qui reprend : montantes les deux fois */
    fake_episode(true);
    fake_advance(8);
    CHECK(fake_overlay_calls == 5 && fake_overlay_tone == TONE_SWITCH_UP);
    fake_bt.phone_playing = true;
    fake_advance(3);
    CHECK(fake_overlay_calls == 6 && fake_overlay_tone == TONE_SWITCH_UP);
    fake_bt.phone_playing = false;
    fake_advance(2);
    CHECK(fake_overlay_calls == 7 && fake_overlay_tone == TONE_SWITCH_UP);
    fake_episode(false);
    fake_advance(2);
    CHECK(fake_overlay_calls == 8 && fake_overlay_tone == TONE_SWITCH_DOWN);
    fake_advance(5);

    /* une radio en ligne est du direct : pas de notes entre elle et le DAB+ */
    app_play_web(&fip_jazz);
    fake_advance(10);
    CHECK(fake_web_playing() && fake_overlay_calls == 8);
    app_play_station(0xF204);
    fake_advance(5);
    CHECK(!fake_web_active() && fake_overlay_calls == 8);

    /* le minuteur sonne : les notes lui prendraient sa voie, elles ne jouent pas */
    app_timer_start(2);
    fake_advance(4);
    CHECK(app_timer_ringing());
    int calls = fake_overlay_calls;
    uint8_t ring = fake_overlay_tone;
    fake_episode(true);
    fake_advance(3);
    CHECK(fake_overlay_calls == calls && fake_overlay_tone == ring && fake_overlay);
    app_timer_dismiss();
    fake_advance(2);
    calls = fake_overlay_calls;
    /* la mesure au micro est en cours : le téléphone écoute, pas de notes */
    fake_bips_left = 4;
    fake_episode(false);
    fake_advance(2);
    CHECK(fake_overlay_calls == calls);
    fake_bips_left = 0;
    /* volume sous le seuil où l'ampli est coupé : pas de notes */
    s->volume = 0;
    fake_episode(true);
    fake_advance(2);
    CHECK(fake_overlay_calls == calls);
    s->volume = 40;
    fake_episode(false);
    fake_advance(2);
    CHECK(fake_overlay_calls == calls + 1 && fake_overlay_tone == TONE_SWITCH_DOWN);
    calls = fake_overlay_calls;

    /* éteindre pendant une émission : pas de notes ; ni en veille quand le téléphone joue, ni en rallumant
     * pendant qu'il joue ; il s'arrête, poste allumé : descendantes */
    fake_episode(true);
    fake_advance(8);
    calls = fake_overlay_calls;
    app_standby();
    fake_advance(3);
    fake_episode(false);
    fake_bt.phone_playing = true;
    fake_advance(5);
    CHECK(fake_overlay_calls == calls);
    app_radio_on();
    fake_advance(5);
    CHECK(fake_overlay_calls == calls);
    fake_bt.phone_playing = false;
    fake_advance(1);
    CHECK(fake_overlay_calls == calls + 1 && fake_overlay_tone == TONE_SWITCH_DOWN);
    /* un réveil sonne pendant une émission, puis on l'arrête : pas de notes */
    calls = fake_overlay_calls;
    fake_advance(5);
    s->alarms[0] = (alarm_t){.on = true, .hh = 7, .mm = 0, .days = 0x7F, .source = ALARM_SRC_TONE, .tone = TONE_BELL, .volume = 30};
    app_ring_now(0);
    fake_advance(3);
    app_alarm_stop();
    fake_advance(3);
    CHECK(fake_overlay_calls == calls);
    s->alarms[0].on = false;
    fake_bt = (btctl_status_t){0};
}

/* power.c rallume la dalle : elle sort de son sommeil image éteinte, et il le dit à l'application */
static void panel_restored(void)
{
    platform_backlight(0);
    app_display_restored();
}

/* Éclairage progressif à l'allumage et à l'extinction */
static void test_backlight_ramp(void)
{
    settings_t *s;
    setup(1793079900 + 5 * 3600 + 900);     /* le jour */
    s = settings_get();
    s->bright_day = 20;
    s->standby_mode = STANDBY_CLOCK;
    fake_advance(25);
    CHECK(fake_backlight == 20);

    /* Allumage depuis l'heure affichée : pas de bascule. L'heure descend au noir, la vue ne change que là,
     * puis la vue de la radio monte. Jamais de niveau entre 1 et 4, où la dalle s'éteindrait d'elle-même. */
    app_radio_on();
    CHECK(app_mode() == APP_RADIO && app_view_mode() == APP_STANDBY);
    int prev = fake_backlight, steps = 0, at = 0, black = 0, changed_at = -1;
    bool rising = false;
    for (int i = 1; i <= 30; i++) {
        fake_ms += 50;
        app_tick();
        CHECK(fake_backlight == 0 || fake_backlight >= 5);
        if (!rising) {
            CHECK(fake_backlight <= prev);
            rising = fake_backlight == 0;
        } else {
            CHECK(fake_backlight >= prev);
        }
        if (fake_backlight == 0)
            black += 50;
        if (app_view_mode() == APP_RADIO && changed_at < 0) {
            changed_at = i * 50;
            CHECK(fake_backlight == 0);         /* la vue change dans le noir */
        }
        steps += fake_backlight != prev;
        if (fake_backlight == 100 && !at)
            at = i * 50;
        prev = fake_backlight;
    }
    CHECK(prev == 100 && steps >= 10 && at >= 500 && at <= 1200 && black >= 100 && black <= 250 && changed_at > 0);
    printf("  allumage : de 20 %% au noir puis à 100 %% en %d ms, vue changée à %d ms, %d ms de noir\n", at, changed_at, black);

    /* Extinction, l'heure reste affichée : la vue de la radio descend au noir ; l'heure ne vient qu'après, et
     * monte à son tour. Le mode, lui, est la veille tout de suite : le son et la télécommande n'attendent pas. */
    app_toggle();
    CHECK(app_mode() == APP_STANDBY && app_view_mode() == APP_RADIO);
    steps = at = black = 0;
    changed_at = -1;
    rising = false;
    int up_at = 0;
    for (int i = 1; i <= 30; i++) {
        fake_ms += 50;
        app_tick();
        CHECK(fake_backlight == 0 || fake_backlight >= 5);
        if (!rising) {
            CHECK(fake_backlight <= prev);
            CHECK(fake_backlight == 0 || app_view_mode() == APP_RADIO);     /* tant qu'il fait jour à l'écran : la radio */
            if (fake_backlight == 0) {
                rising = true;
                at = i * 50;
            }
        } else {
            CHECK(fake_backlight >= prev && app_view_mode() == APP_STANDBY);
            if (fake_backlight > 0 && !up_at)
                up_at = i * 50;
        }
        if (app_view_mode() == APP_STANDBY && changed_at < 0) {
            changed_at = i * 50;
            CHECK(fake_backlight == 0);
        }
        prev = fake_backlight;
    }
    CHECK(at >= 250 && at <= 900 && changed_at >= at && up_at >= changed_at + 50 && prev > 0);
    printf("  extinction : noir à %d ms, l'heure paraît à %d ms et monte jusqu'à %d %%\n", at, up_at, prev);
    fake_advance(30);
    CHECK(fake_backlight == 20);                /* puis son niveau de veille */

    /* Extinction, réglage « l'écran s'éteint » : la vue de la radio descend au noir, et le reste ; l'heure ne
     * se montre pas ; la dalle ne s'endort qu'une fois le noir fait. */
    s->standby_mode = STANDBY_DEEP;
    app_radio_on();
    fake_advance(3);
    CHECK(fake_backlight == 100 && app_view_mode() == APP_RADIO);
    fake_low_power_calls = 0;
    prev = 100;
    app_toggle();
    steps = at = 0;
    for (int i = 1; i <= 19; i++) {
        fake_ms += 50;
        app_tick();
        CHECK(fake_backlight <= prev && (fake_backlight == 0 || fake_backlight >= 5));
        CHECK(fake_backlight == 0 || app_view_mode() == APP_RADIO);
        steps += fake_backlight != prev;
        if (fake_backlight == 0 && !at)
            at = i * 50;
        prev = fake_backlight;
        CHECK(fake_backlight == 0 || fake_low_power_calls == 0);
    }
    CHECK(prev == 0 && steps >= 5 && at >= 250 && at <= 900 && app_view_mode() == APP_STANDBY);
    printf("  extinction, écran qui s'éteint : noir à %d ms, %d paliers\n", at, steps);
    fake_advance(2);
    CHECK(fake_low_power_calls == 1 && fake_low_power_level == PLATFORM_LP_DARK && fake_backlight == 0);

    /* Écran éteint, un toucher montre l'heure (power.c : dalle rallumée, puis app_peek) : elle monte par
     * paliers, bien que la veille reste demandée. Six secondes après power.c l'éteint : elle descend par
     * paliers, et power.c n'endort la dalle qu'une fois à zéro. */
    s->standby_touch = 1;
    fake_advance(25);                           /* (plus rien ne relève l'éclairage : son niveau de veille) */
    panel_restored();
    app_peek();
    prev = 0;
    steps = 0;
    for (int i = 0; i < 12; i++) {
        fake_ms += 50;
        app_tick();
        CHECK(fake_backlight >= prev && (fake_backlight == 0 || fake_backlight >= 5));
        steps += fake_backlight != prev;
        prev = fake_backlight;
    }
    CHECK(prev == 20 && steps >= 3 && app_low_power_wanted());
    CHECK(!app_fade_dark());
    steps = 0;
    for (int i = 0; i < 12 && !app_fade_dark(); i++) {
        fake_ms += 50;
        app_tick();
        CHECK(fake_backlight <= prev && (fake_backlight == 0 || fake_backlight >= 5));
        steps += fake_backlight != prev;
        prev = fake_backlight;
    }
    CHECK(app_fade_dark() && fake_backlight == 0 && steps >= 3);
    /* le minuteur tourne : l'écran reste allumé pour lui, power.c n'a rien à attendre */
    app_user_activity();
    app_timer_start(60);
    fake_advance(2);
    CHECK(fake_backlight > 0 && app_fade_dark());
    app_timer_start(0);
    app_user_activity();
    fake_advance(2);

    /* La dalle est rallumée par le bouton (power.c) et la radio s'allume : la vue change tout de suite, il
     * fait déjà noir ; l'éclairage attend que l'interface ait redessiné, puis monte. */
    s->standby_touch = 0;
    app_standby();
    fake_advance(5);
    panel_restored();
    app_user_activity();
    app_radio_on();
    CHECK(app_view_mode() == APP_RADIO);
    fake_ms += 50;
    app_tick();
    CHECK(fake_backlight == 0);
    prev = 0;
    for (int i = 0; i < 20; i++) {
        fake_ms += 50;
        app_tick();
        CHECK(fake_backlight >= prev && (fake_backlight == 0 || fake_backlight >= 5));
        prev = fake_backlight;
    }
    CHECK(prev == 100);

    /* Éteint puis rallumé pendant la descente : on revient à la vue qui était restée, sans passer par l'heure */
    s->standby_mode = STANDBY_CLOCK;
    app_toggle();
    fake_ms += 150;
    app_tick();
    CHECK(fake_backlight < 100 && fake_backlight > 0 && app_view_mode() == APP_RADIO);
    app_toggle();
    for (int i = 0; i < 20; i++) {
        fake_ms += 50;
        app_tick();
        CHECK(app_view_mode() == APP_RADIO && fake_backlight > 0);
    }
    CHECK(fake_backlight == 100 && app_mode() == APP_RADIO);
    /* Un réveil sonne pendant la descente : son écran tout de suite */
    s->alarms[0] = (alarm_t){.on = true, .hh = 7, .mm = 0, .days = 0x7F, .source = ALARM_SRC_TONE, .tone = TONE_BELL, .volume = 30};
    app_toggle();
    fake_ms += 100;
    app_tick();
    CHECK(app_view_mode() == APP_RADIO && app_mode() == APP_STANDBY);
    app_ring_now(0);
    CHECK(app_view_mode() == APP_RINGING);
    fake_advance(2);
    CHECK(fake_backlight > 0);
    app_alarm_stop();
    CHECK(app_mode() == APP_STANDBY);
    fake_advance(2);
    CHECK(app_view_mode() == APP_STANDBY);
    s->alarms[0].on = false;
    app_radio_on();
    fake_advance(3);
    CHECK(fake_backlight == 100 && app_view_mode() == APP_RADIO);

    /* Allumé depuis la veille puis éteint aussitôt, pendant la descente : l'heure n'a pas quitté l'écran, elle
     * y reste, la vue de la radio ne se montre pas */
    app_toggle();
    fake_advance(30);
    CHECK(app_mode() == APP_STANDBY && app_view_mode() == APP_STANDBY && fake_backlight == 20);
    app_toggle();
    fake_ms += 100;
    app_tick();
    CHECK(app_mode() == APP_RADIO && app_view_mode() == APP_STANDBY);
    app_toggle();
    for (int i = 0; i < 30; i++) {
        fake_ms += 50;
        app_tick();
        CHECK(app_view_mode() == APP_STANDBY);
    }
    CHECK(app_mode() == APP_STANDBY && fake_backlight > 0);

    /* Une station choisie poste en veille (écran des stations, page du module) : la même entrée en scène
     * qu'au bouton. Le poste est en marche tout de suite, l'heure descend au noir, puis la vue de la radio
     * monte ; et le son montera. */
    fake_advance(30);
    fake_soft_starts = 0;
    app_play_station(0xF204);
    CHECK(app_mode() == APP_RADIO && app_view_mode() == APP_STANDBY && fake_soft_starts == 1 && fake_playing_sid == 0xF204);
    changed_at = -1;
    for (int i = 1; i <= 30; i++) {
        fake_ms += 50;
        app_tick();
        if (app_view_mode() == APP_RADIO && changed_at < 0) {
            changed_at = i * 50;
            CHECK(fake_backlight == 0);
        }
    }
    CHECK(changed_at > 0 && fake_backlight == 100);

    /* Le réveil sonne : son écran tout de suite. On l'arrête : l'écran du réveil descend au noir, l'heure ne
     * vient qu'ensuite ; le poste, lui, est en veille tout de suite. */
    s->alarms[0] = (alarm_t){.on = true, .hh = 7, .mm = 0, .days = 0x7F, .source = ALARM_SRC_TONE, .tone = TONE_BELL, .volume = 30,
                             .snooze_min = 9};
    app_ring_now(0);
    CHECK(app_view_mode() == APP_RINGING);
    fake_advance(2);
    app_alarm_stop();
    CHECK(app_mode() == APP_STANDBY && app_view_mode() == APP_RINGING && !fake_tone);
    app_alarm_stop();                           /* un second appui sur « Arrêter », encore à l'écran : sans effet */
    CHECK(app_view_mode() == APP_RINGING);
    changed_at = -1;
    for (int i = 1; i <= 30; i++) {
        fake_ms += 50;
        app_tick();
        if (app_view_mode() == APP_STANDBY && changed_at < 0) {
            changed_at = i * 50;
            CHECK(fake_backlight == 0);
        }
    }
    CHECK(changed_at > 0 && fake_backlight > 0);
    s->alarms[0].on = false;

    /* « Rappel », puis un appui sur « Arrêter » qui tombe encore sur l'écran du réveil, en train de s'éteindre :
     * le rappel n'est pas perdu, le réveil sonne de nouveau à l'heure dite */
    s->alarms[0] = (alarm_t){.on = true, .hh = 7, .mm = 0, .days = 0x7F, .source = ALARM_SRC_TONE, .tone = TONE_BELL, .volume = 30,
                             .snooze_min = 9};
    for (int late = 100; late <= 500; late += 200) {
        app_ring_now(0);
        CHECK(app_mode() == APP_RINGING && fake_tone);
        fake_advance(2);
        app_snooze();
        CHECK(app_mode() == APP_STANDBY && app_view_mode() == APP_RINGING && !fake_tone);
        for (int t = 0; t < late; t += 50) {
            fake_ms += 50;
            app_tick();
        }
        CHECK(app_view_mode() == APP_RINGING || late >= 450);
        app_alarm_stop();                       /* (seulement s'il tombe encore sur l'écran du réveil) */
        fake_advance(9 * 60 - 5);
        CHECK(app_mode() == APP_STANDBY && !fake_tone);
        fake_advance(10);
        CHECK(app_mode() == APP_RINGING && fake_tone);      /* le rappel sonne */
        app_alarm_stop();
        CHECK(app_mode() == APP_STANDBY);
        fake_advance(5);
    }
    /* l'ordre inverse : « Arrêter », puis « Rappel » sur l'écran qui s'éteint : rien ne sonne plus */
    app_ring_now(0);
    fake_advance(2);
    app_alarm_stop();
    fake_ms += 100;
    app_tick();
    app_snooze();
    fake_advance(10 * 60);
    CHECK(app_mode() == APP_STANDBY && !fake_tone);
    s->alarms[0].on = false;

    /* « Radio » touché deux fois en veille : la descente au noir continue jusqu'au bout, la station n'est pas
     * redemandée (le second appui tombe sur l'heure encore à l'écran, scr_standby.c ne le transmet pas ; ici,
     * app_radio_on() rappelé pendant la descente ne la coupe pas non plus) */
    app_standby();
    fake_advance(30);
    fake_play_calls = 0;
    app_radio_on();
    fake_ms += 100;
    app_tick();
    int lit = fake_backlight;
    CHECK(app_view_mode() == APP_STANDBY && lit > 0);
    app_radio_on();
    CHECK(app_view_mode() == APP_STANDBY);
    changed_at = -1;
    for (int i = 1; i <= 30; i++) {
        fake_ms += 50;
        app_tick();
        if (app_view_mode() == APP_RADIO && changed_at < 0) {
            changed_at = i * 50;
            CHECK(fake_backlight == 0);
        }
    }
    CHECK(changed_at > 0 && fake_backlight == 100);
    fake_advance(3);

    /* Le curseur de l'éclairage vient d'être touché (son aperçu dure deux secondes) et l'on éteint : la descente
     * au noir se fait par paliers quand même, pas d'un coup */
    app_radio_on();
    fake_advance(3);
    app_backlight_preview(60);
    fake_ms += 50;
    app_tick();
    CHECK(fake_backlight == 60);
    app_toggle();
    fake_ms += 50;
    app_tick();
    CHECK(fake_backlight > 0 && fake_backlight < 60 && app_view_mode() == APP_RADIO);
    fake_advance(30);

    /* L'heure montrée un instant par power.c, puis un vrai geste : les paliers ne restent pas « tenus ». Une
     * fois la basse consommation demandée de nouveau, un changement de niveau s'applique d'un coup. */
    app_peek();
    app_user_activity();
    fake_advance(30);
    CHECK(app_low_power_wanted() && fake_backlight == 20);
    s->bright_day = 60;
    fake_ms += 50;
    app_tick();
    CHECK(fake_backlight == 60);
    s->bright_day = 20;
    fake_ms += 50;
    app_tick();
    CHECK(fake_backlight == 20);
    app_user_activity();
    app_radio_on();
    fake_advance(3);

    /* un tour qui tarde (200 ms) : le fondu continue, il ne saute pas au bout */
    app_toggle();
    fake_ms += 200;
    app_tick();
    CHECK(fake_backlight > 20 && fake_backlight < 100);
    fake_advance(2);
    panel_restored();
    app_user_activity();

    /* En veille à l'heure affichée, le toucher relève l'éclairage vingt secondes ; il redescend par paliers, et
     * la basse consommation attend qu'il ait fini : endormie au milieu, la carte le garderait à mi-chemin. */
    s->standby_mode = STANDBY_CLOCK;
    s->bright_day = 20;
    app_standby();
    fake_advance(40);
    app_user_activity();
    fake_advance(2);
    CHECK(fake_backlight == 100);
    fake_low_power_calls = 0;
    {
        bool mid = false;
        for (int i = 0; i < 25 * 20; i++) {
            fake_ms += 50;
            app_tick();
            mid |= fake_backlight > 20 && fake_backlight < 100;
            CHECK(fake_low_power_calls == 0 || fake_backlight == 20);
        }
        CHECK(mid && fake_backlight == 20 && fake_low_power_calls == 1);
    }
    /* La basse consommation une fois demandée, la carte ne tourne plus qu'un instant toutes les quinze
     * secondes : un changement de niveau (le passage au réglage de nuit) s'applique d'un coup */
    s->bright_day = 60;
    fake_ms += 50;
    app_tick();
    CHECK(fake_backlight == 60);
    s->bright_day = 20;
    fake_ms += 50;
    app_tick();
    CHECK(fake_backlight == 20);
    app_user_activity();

    /* l'aperçu d'un réglage suit le doigt : tout de suite */
    s->standby_mode = STANDBY_CLOCK;
    fake_advance(30);
    app_backlight_preview(60);
    fake_ms += 50;
    app_tick();
    CHECK(fake_backlight == 60);
    app_backlight_preview(15);
    fake_ms += 50;
    app_tick();
    CHECK(fake_backlight == 15);
}

/* Un son déposé par l'utilisateur, choisi pour un réveil ou pour le minuteur, reste choisi quand les réglages
 * s'écrivent (deux secondes après) et au démarrage suivant. Un numéro qui n'est ni une sonnerie du poste ni un
 * emplacement de son, lui, redevient la cloche. */
static void test_user_sound_kept(void)
{
    settings_t *s;
    setup(1793079900 + 5 * 3600 + 900);
    s = settings_get();
    s->alarms[1].tone = SON_TONE_BASE + 3;
    s->alarms[2].tone = TONE_SWITCH_UP;     /* un signal du poste n'est pas une sonnerie de réveil */
    s->alarms[3].tone = SON_TONE_BASE + SONS_MAX;
    s->timer_tone = SON_TONE_BASE;
    settings_save();
    fake_advance(5);
    CHECK(s->alarms[1].tone == SON_TONE_BASE + 3 && s->timer_tone == SON_TONE_BASE);
    CHECK(s->alarms[2].tone == TONE_BELL && s->alarms[3].tone == TONE_BELL);
    settings_init();
    s = settings_get();
    CHECK(s->alarms[1].tone == SON_TONE_BASE + 3 && s->timer_tone == SON_TONE_BASE);
    s->alarms[1].tone = TONE_BELL;
    s->timer_tone = TONE_CHIME;
    settings_save();
    fake_advance(5);
}

int main(void)
{
    test_user_sound_kept();
    test_soft_power();
    test_source_chime();
    test_backlight_ramp();
    test_presets();
    test_web_alarm();
    test_web_alarm_fallback();
    test_web_resume();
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
    test_user_sounds();
    test_alarm_resets_effects();
    test_lost_reception();
    test_kitchen_timer();
    test_low_power();
    printf("%s (%d échecs)\n", failures ? "ÉCHEC" : "OK", failures);
    return failures != 0;
}
