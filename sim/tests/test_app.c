/* Tests de la logique des réveils (App/app/app.c). */
#include <stdio.h>
#include <string.h>

#include "app.h"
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

int main(void)
{
    test_next_occurrence();
    test_ring_with_preroll();
    test_tone_fallback();
    test_lost_reception();
    test_kitchen_timer();
    test_low_power();
    printf("%s (%d échecs)\n", failures ? "ÉCHEC" : "OK", failures);
    return failures != 0;
}
