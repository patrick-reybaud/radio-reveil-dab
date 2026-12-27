/* Logique applicative : modes, réveils, snooze, minuterie, présélections, éclairage.
 *
 * Réveil : la radio est démarrée en sourdine PREROLL_S avant l'heure (initialisation du
 * dongle, accord, remplissage du tampon), puis le son monte progressivement à l'heure dite.
 * Si rien n'est joué à temps, ou si la réception se perd, la sonnerie locale prend le relais :
 * un réveil ne reste jamais muet.
 */
#include "app.h"

#include <string.h>

#include "audio_out.h"
#include "btctl.h"
#include "clock.h"
#include "duoctl.h"
#include "fx.h"
#include "log.h"
#include "platform.h"
#include "radio.h"
#include "replay.h"
#include "settings.h"
#include "sons.h"
#include "stations.h"

#define PREROLL_S 90
#define RING_MAX_MS (60u * 60 * 1000)       /* la sonnerie s'arrête seule au bout d'une heure */
#define GRACE_COLD_MS 60000                 /* déclenché sans pré-démarrage */
#define GRACE_WARM_MS 20000                 /* pré-démarré, ou réception perdue en cours */
#define MISSED_MAX_S 1800                   /* au-delà, un réveil manqué n'est plus joué */
#define IDLE_LOW_POWER_MS 20000             /* inactivité en veille avant basse consommation */
#define DARK_NOW_MS 1000                    /* … et quand l'écran doit s'éteindre dès l'arrêt de la radio */
#define UNSET_SYNC_PERIOD_MS 600000         /* heure inconnue : une demande au DAB toutes les 10 min */
#define PREVIEW_MS 2000                     /* durée d'un aperçu de luminosité après le dernier geste */
#define ACTIVITY_BOOST_MS 20000             /* éclairage relevé après un toucher en veille */
/* Allumage et extinction en douceur. Le son monte à partir du premier son sorti (l'accord prend une à
 * trois secondes) ; il descend avant que la radio s'arrête. L'éclairage, lui, avance par paliers d'un
 * quart environ à chaque tour (50 ms) : l'œil juge des rapports, pas des écarts ; 0,6 s de l'écran éteint
 * au plein éclairage, fini avant DARK_NOW_MS, où l'écran s'endort ; la basse consommation attend l'arrêt du son. */
#define ON_FADE_MS 1200
#define OFF_FADE_MS 700
/* L'arrêt vient un peu après la fin de la descente : quand le poste joue avec une enceinte Bluetooth, son
 * haut-parleur est retardé pour tomber avec elle, et finit donc sa descente après elle. */
#define OFF_STOP_MS (OFF_FADE_MS + 300)
#define BACKLIGHT_FLOOR 5           /* en dessous, la dalle s'éteint d'elle-même (display.h) */
#define BACKLIGHT_STEP_MS 50u
/* Allumage, extinction : la vue ne change que dans le noir. Le noir dure le temps que l'interface redessine,
 * et la descente qui le précède ne peut pas traîner : passé ce délai, la vue change quand même. */
#define VIEW_BLACK_MS 100u
#define VIEW_DIM_MAX_MS 1500u
/* Trois notes de cloche quand l'écoute change de nature (tones.h) : montantes vers le téléphone ou une
 * émission en replay, descendantes au retour à la radio. Le téléphone doit jouer depuis un moment : le son
 * d'une notification, qui prend la place de la radio une seconde, n'est pas un changement d'écoute. */
#define HEARD_PHONE_MS 1500
#define HEARD_DIRECT_MS 300
#define TIMER_RING_MAX_MS (5u * 60 * 1000)   /* le minuteur sonne au plus 5 min */
#define WEB_RETRY_MS 5000                   /* radio en ligne qui ne vient pas : nouvelle demande */
#define WEB_RESUME_MS 30000                 /* reprise à l'allumage : au-delà, on en reste au DAB+ */

static struct {
    app_mode_t mode;
    int ring_idx;
    uint32_t ring_start_ms;
    bool ring_tone;
    uint32_t silent_since;      /* 0 = la radio joue */
    uint32_t grace_ms;

    int64_t armed_utc;          /* prochain déclenchement (réveil ou snooze), 0 = aucun */
    int armed_idx;
    bool armed_snooze;
    int64_t last_fired;
    int64_t snooze_utc;
    int snooze_idx;
    bool preroll_active;
    int64_t preroll_utc;

    uint32_t timer_end_ms;      /* minuteur de cuisine, 0 = arrêté */
    uint32_t timer_ring_ms;     /* début de la sonnerie du minuteur, 0 = ne sonne pas */
    uint32_t activity_ms;
    uint32_t activity_up;       /* le même instant, en temps qui ne s'arrête pas en veille */
    uint32_t hold_ms;           /* dernier instant où l'interface a retenu la basse consommation */
    bool lp_requested;
    bool deep_off;
    bool dark_now;              /* radio éteinte par l'utilisateur, réglage « l'écran s'éteint » : sans attendre */
    bool off_pending;           /* radio éteinte par l'utilisateur : le son descend, l'arrêt suit (tick_off) */
    uint32_t off_ms;
    /* ce qui s'écoute, pour les trois notes du changement : retenu, vu à l'instant, et depuis quand */
    uint8_t heard, heard_seen;
    bool heard_known;
    uint32_t heard_ms, chime_ms;
    int backlight;
    uint32_t backlight_ms;      /* dernier palier de l'éclairage progressif */
    /* Allumage, extinction : l'écran descend au noir sur la vue d'avant (`view`), puis la vue change */
    bool view_dim;
    uint8_t view;               /* app_mode_t */
    uint32_t view_ms, view_black_ms;
    bool peek;                  /* power.c tient la carte éveillée (heure montrée un instant, fondu avant le
                                 * sommeil de la dalle) : paliers permis bien que la veille soit demandée */
    bool backlight_moving;      /* il n'est pas encore au niveau voulu */
    int preview_level;          /* aperçu de luminosité en cours (réglages), -1 sinon */
    uint32_t preview_ms;
    int64_t wakeup_set;
    int sync_yday;              /* jour de la dernière remise à l'heure nocturne */
    bool started;               /* le premier passage de app_tick est fait */
    bool clock_was_set;
    uint32_t unset_sync_ms;     /* dernière demande d'heure au DAB, heure inconnue */

    /* Radio en ligne à mettre en route dès que le module le peut : reprise de la dernière écoutée
     * quand on rallume le poste, ou station d'un réveil (pré-démarrage, puis sonnerie) */
    bool web_wanted, web_alarm, web_tried;
    bool ring_web;              /* le réveil qui sonne joue une radio en ligne */
    uint32_t web_since_ms, web_try_ms;
    webradio_t web;
} st;

static void note_activity(uint32_t now_ms)
{
    st.activity_ms = now_ms;
    st.activity_up = platform_uptime_ms();
}

static int64_t max64(int64_t a, int64_t b)
{
    return a > b ? a : b;
}

int64_t app_alarm_next_utc(const alarm_t *a, int64_t after)
{
    if (!a->on)
        return 0;
    struct tm l;
    clock_local(after, &l);
    for (int d = 0; d <= 8; d++) {
        struct tm c = l;
        c.tm_mday += d;
        c.tm_hour = a->hh;
        c.tm_min = a->mm;
        c.tm_sec = 0;
        int64_t utc = tz_paris_to_utc(&c);
        if (utc <= after)
            continue;
        struct tm check;
        clock_local(utc, &check);
        if (a->days == 0 || (a->days >> ((check.tm_wday + 6) % 7) & 1))
            return utc;
    }
    return 0;
}

static uint16_t resolve_sid(uint16_t wanted)
{
    settings_t *s = settings_get();
    if (wanted && stations_find(wanted))
        return wanted;
    if (s->last_sid && stations_find(s->last_sid))
        return s->last_sid;
    for (int i = 0; i < PRESETS_MAX; i++)
        if (s->presets[i] && stations_find(s->presets[i]))
            return s->presets[i];
    const station_t *first = stations_get(0);
    return first ? first->sid : 0;
}

static uint16_t alarm_sid(const alarm_t *a)
{
    return a->source == ALARM_SRC_STATION ? resolve_sid(a->sid) : 0;
}

/* Radio en ligne d'un réveil : sa favorite, si elle existe encore. Sinon le réveil sonne. */
static bool alarm_web(const alarm_t *a, webradio_t *w)
{
    return a->source == ALARM_SRC_WEB && webradio_fav_find(a->sid, w);
}

/* Demande cette radio en ligne : tick_web la met en route dès que le module est là, et la redemande
 * tant qu'elle ne vient pas. `alarm` : pour un réveil, jusqu'à ce que la sonnerie prenne le relais ;
 * sinon (reprise à l'allumage) pendant WEB_RESUME_MS. */
static void web_want(const webradio_t *w, bool alarm)
{
    st.web = *w;
    st.web_wanted = true;
    st.web_alarm = alarm;
    st.web_tried = false;
    st.web_since_ms = platform_millis();
}

static void tick_web(uint32_t now_ms)
{
    static replay_status_t rp;      /* hors de la pile */
    if (!st.web_wanted)
        return;
    replay_get(&rp);
    /* le lecteur a-t-il cette station en main (en cours d'ouverture, en route, en pause) ? */
    bool ours = rp.state != REPLAY_OFF && rp.live && !strcmp(rp.web.url, st.web.url);
    if (!st.web_alarm) {
        /* Reprise à l'allumage : une seule demande. Le DAB+ joue déjà dessous ; tant que le
         * lecteur tient la radio en ligne, c'est lui qu'on entendrait, ou rien si elle ne vient pas. */
        if (ours && rp.state == REPLAY_PLAYING) {
            st.web_wanted = false;  /* on l'entend : c'est fait */
        } else if (!ours && (st.web_tried || rp.state != REPLAY_OFF)) {
            st.web_wanted = false;  /* elle a échoué (le lecteur a dit pourquoi), ou l'auditeur écoute autre chose */
        } else if (now_ms - (st.web_tried ? st.web_try_ms : st.web_since_ms) > WEB_RESUME_MS) {
            if (ours)
                replay_stop();      /* elle se connecte sans rien faire entendre : le DAB+ reprend la parole */
            st.web_wanted = false;
        } else if (!ours && webradio_supported()) {
            st.web_tried = true;
            st.web_try_ms = now_ms;
            webradio_play(&st.web);
        }
        return;
    }
    /* Réveil : on la surveille jusqu'au bout, elle peut encore se perdre ; tick_ringing passe à la
     * sonnerie si rien ne s'entend à temps. */
    if (ours) {
        if (rp.state == REPLAY_PAUSED)
            replay_pause(false);    /* on l'écoutait, en pause, quand l'heure est venue */
        return;
    }
    if (!webradio_supported())
        return;                     /* le module n'est pas encore là : il redémarre au sortir de la veille */
    /* cinq secondes au moins entre deux demandes ; perdue après une longue écoute, elle est
     * redemandée aussitôt */
    if (st.web_tried && now_ms - st.web_try_ms < WEB_RETRY_MS)
        return;
    st.web_tried = true;
    st.web_try_ms = now_ms;
    webradio_play(&st.web);
}

static void start_tone(const alarm_t *a)
{
    st.web_wanted = false;
    radio_stop();
    radio_mute(false);
    radio_tone(true, a->tone);
    radio_fade_in(a->volume, a->fade_s > 20 ? 20 : a->fade_s);
    st.ring_tone = true;
}

static void stop_ringing(void)
{
    if (st.ring_tone)
        radio_tone(false, 0);
    st.ring_tone = false;
    st.ring_idx = -1;
}

/* `soft` : le son est en train de descendre (radio_fade_out), tick_off arrêtera la radio ensuite */
static void enter_standby_as(bool soft)
{
    st.web_wanted = false;
    st.peek = false;
    st.off_pending = soft;
    st.off_ms = platform_millis();
    if (!soft)
        radio_stop();
    radio_mute(false);
    st.mode = APP_STANDBY;
    st.preroll_active = false;
    st.lp_requested = false;
    st.dark_now = false;
    note_activity(st.off_ms);
}

static void enter_standby(void)
{
    enter_standby_as(false);
}

static bool phone_plays(void)
{
    btctl_status_t bt;
    btctl_get(&bt);
    return bt.phone && bt.phone_playing;
}

/* Y a-t-il, à l'extinction, un son qui va s'arrêter et qui vaut d'être descendu ? Pas celui du téléphone,
 * qui continue de jouer poste en veille ; pas sous le seuil où l'ampli est coupé. */
static bool heard_to_fade(void)
{
    radio_status_t rs;
    replay_status_t rp;
    if (app_volume_cut() || phone_plays())
        return false;
    radio_get_status(&rs);
    replay_get(&rp);
    return (rs.state == RADIO_PLAYING && !rs.paused && !rs.muted) || rp.state == REPLAY_PLAYING;
}

/* Extinction en douceur : la descente finie, la radio s'arrête. Rien d'autre n'a pu commencer entre-temps
 * sans passer par off_cancel() ou off_finish() : rallumage, réveil, pré-démarrage ; et la remise à l'heure
 * attend (tick_time_sync). Reste la recherche de stations, lancée depuis l'écran : on ne l'arrête pas. */
static void tick_off(uint32_t now_ms)
{
    radio_status_t rs;
    if (!st.off_pending || now_ms - st.off_ms < OFF_STOP_MS)
        return;
    st.off_pending = false;
    radio_get_status(&rs);
    if (st.mode == APP_STANDBY && !st.preroll_active && rs.state != RADIO_SCANNING)
        radio_stop();
    else
        radio_fade_out(0);
}

/* Une extinction en douceur en cours, quand on rallume : elle n'a plus lieu, ce qui jouait continue.
 * true : c'était le cas. */
static bool off_cancel(void)
{
    if (!st.off_pending)
        return false;
    st.off_pending = false;
    radio_fade_out(0);
    return true;
}

/* La même, quand un réveil ou son pré-démarrage arrive : l'arrêt est fait tout de suite, et ils partent
 * d'une radio arrêtée, comme ils en ont l'habitude */
static void off_finish(void)
{
    if (st.off_pending) {
        st.off_pending = false;
        radio_stop();
    }
}

/* --- La vue affichée, à l'allumage et à l'extinction ---------------------------------------- */

/* Le poste passe de `old` à `next` par un geste de l'utilisateur. Écran allumé, la vue d'avant reste le
 * temps que l'éclairage descende au noir (tick_backlight) ; écran éteint, elle change tout de suite. Un second
 * geste pendant la descente : s'il ramène à la vue restée à l'écran, il n'y a plus rien à changer ; sinon la
 * descente continue, vers la nouvelle vue. */
static void view_begin(app_mode_t old, app_mode_t next)
{
    uint32_t now = platform_millis();
    if (st.view_dim) {
        if ((app_mode_t)st.view == next)
            st.view_dim = false;
        return;
    }
    st.view_black_ms = now;
    if (st.backlight > 0 && old != next) {
        st.view = (uint8_t)old;
        st.view_dim = true;
        st.view_ms = now;
    }
}

/* Le poste passe en marche depuis `old` : depuis la veille, l'heure descend au noir, puis la vue de la radio
 * monte ; depuis un réveil qui sonne, la vue change tout de suite */
static void view_to_radio(app_mode_t old)
{
    if (old == APP_STANDBY)
        view_begin(old, APP_RADIO);
    else if (old != APP_RADIO)
        st.view_dim = false;
    /* (déjà en marche : une descente vers la vue de la radio, s'il y en a une, continue jusqu'au bout) */
    st.peek = false;
}

app_mode_t app_view_mode(void)
{
    return st.view_dim ? (app_mode_t)st.view : st.mode;
}

/* --- Trois notes au changement d'écoute ---------------------------------------------------- */

enum { HEARD_DIRECT, HEARD_REPLAY, HEARD_PHONE };

/* Ce qui s'écoute : le direct (DAB+ ou radio en ligne), une émission en replay, ou le téléphone. Une radio en
 * ligne est du direct : passer d'elle au DAB+ n'est pas un « retour à la radio ». Le replay compte dès qu'il
 * est demandé : le DAB+ se tait à ce moment-là, les notes occupent l'attente. */
static uint8_t heard_now(void)
{
    replay_status_t rp;
    if (phone_plays())
        return HEARD_PHONE;
    replay_get(&rp);
    return rp.state != REPLAY_OFF && !rp.live ? HEARD_REPLAY : HEARD_DIRECT;
}

/* Le volume des notes : celui de l'écoute. Quand l'enceinte Bluetooth joue seule (le poste se tait), son
 * programme suit une pente plus douce que celle du poste (audio_out.c, tap_apply : enceinte réglée à son
 * maximum par le module) ; les notes, qui partent chez elle au gain des sons superposés, y seraient 7 à
 * 17 dB sous le programme. On leur donne le volume qui tombe sur cette pente. */
static uint8_t chime_volume(void)
{
    uint8_t v = settings_get()->volume;
    duoctl_status_t d;
    duoctl_get(&d);
    if (d.speaker && d.mode == DUO_OFF)
        v = (uint8_t)(v < 50 ? v * 3 / 2 : 50 + v / 2);
    return v;
}

static void tick_heard(uint32_t now_ms)
{
    uint8_t h = heard_now();
    /* Hors marche (veille, réveil qui sonne), rien à annoncer ; au retour en marche, on repart de ce qui
     * s'écoute alors, sans notes : allumer le poste n'est pas un changement d'écoute. */
    if (st.mode != APP_RADIO) {
        st.heard_known = false;
        return;
    }
    if (!st.heard_known || h != st.heard_seen) {
        st.heard_seen = h;
        st.heard_ms = now_ms;
        if (!st.heard_known) {
            st.heard_known = true;
            st.heard = h;
        }
    }
    if (h == st.heard)
        return;
    if (now_ms - st.heard_ms < (h == HEARD_PHONE ? HEARD_PHONE_MS : h == HEARD_DIRECT ? HEARD_DIRECT_MS : 0u))
        return;
    st.heard = h;
    /* Pas par-dessus une autre sonnerie (minuteur, essai d'un réveil) : il n'y a qu'une voie superposée, les
     * notes la lui prendraient. Ni pendant la mesure au micro, que le téléphone écoute, ni ampli coupé. Les
     * notes d'avant, elles, cèdent la place. */
    bool ours = st.chime_ms && now_ms - st.chime_ms < TONE_SWITCH_MS;
    if (st.timer_ring_ms || (!ours && radio_tone_active()) || audio_out_bips_left() || app_volume_cut())
        return;
    st.chime_ms = now_ms | 1u;
    radio_overlay(h == HEARD_DIRECT ? TONE_SWITCH_DOWN : TONE_SWITCH_UP, TONE_SWITCH_MS, chime_volume());
    LOG("app", "écoute : %s", h == HEARD_PHONE ? "téléphone" : h == HEARD_REPLAY ? "replay" : "retour à la radio");
}

static void fire(int idx)
{
    settings_t *s = settings_get();
    const alarm_t *a = &s->alarms[idx];
    if (st.mode == APP_RINGING)
        stop_ringing();
    off_finish();
    st.view_dim = false;        /* l'écran du réveil tout de suite, sans passer par le noir */
    st.mode = APP_RINGING;
    st.ring_idx = idx;
    fx_reset();     /* un réveil sonne toujours avec le son normal, quel que soit l'effet laissé en route */
    st.ring_start_ms = platform_millis();
    st.silent_since = st.ring_start_ms;
    st.grace_ms = st.preroll_active ? GRACE_WARM_MS : GRACE_COLD_MS;
    st.preroll_active = false;
    st.deep_off = false;
    st.dark_now = false;
    st.lp_requested = false;
    note_activity(st.ring_start_ms);

    webradio_t w;
    st.ring_web = alarm_web(a, &w);
    LOG("app", "réveil %d : il sonne (%s)", idx + 1, st.ring_web ? "radio en ligne" : alarm_sid(a) ? "station DAB+" : "sonnerie");
    if (st.ring_web) {
        /* Radio en ligne : tick_web la demande, et la redemande si elle ne vient pas ; tick_ringing
         * passe à la sonnerie si rien ne s'entend à temps (pas de Wi-Fi, station muette). Déjà
         * demandée par le pré-démarrage : on ne la coupe pas pour la redemander. */
        st.ring_tone = false;
        if (!(st.web_wanted && st.web_alarm && !strcmp(st.web.url, w.url)))
            web_want(&w, true);
        radio_mute(false);
        radio_fade_in(a->volume, a->fade_s);
        return;
    }
    st.web_wanted = false;
    uint16_t sid = alarm_sid(a);
    if (!sid) {
        start_tone(a);
        return;
    }
    st.ring_tone = false;
    radio_play(sid);
    radio_mute(false);
    radio_fade_in(a->volume, a->fade_s);
}

void app_ring_now(int index)
{
    if (index >= 0 && index < ALARMS_MAX)
        fire(index);
}

/* Arme le prochain déclenchement strictement après `after` */
static void rearm_after(int64_t after)
{
    settings_t *s = settings_get();
    st.armed_utc = 0;
    st.armed_snooze = false;
    if (!clock_is_set())
        return;
    for (int i = 0; i < ALARMS_MAX; i++) {
        int64_t t = app_alarm_next_utc(&s->alarms[i], after);
        if (t && (!st.armed_utc || t < st.armed_utc)) {
            st.armed_utc = t;
            st.armed_idx = i;
        }
    }
    if (st.snooze_utc && (!st.armed_utc || st.snooze_utc <= st.armed_utc)) {
        st.armed_utc = st.snooze_utc;
        st.armed_idx = st.snooze_idx;
        st.armed_snooze = true;
    }
}

/* En marche : seuls comptent les réveils à venir */
static void rearm(int64_t now)
{
    rearm_after(max64(now - 1, st.last_fired));
}

/* L'heure vient d'être connue : au démarrage (redémarrage pour une mise à jour, chien de garde,
 * courant revenu avec un RTC resté à l'heure), ou par le DAB après une coupure de courant. Un réveil
 * dont l'heure est passée depuis moins de MISSED_MAX_S sonne en retard plutôt que pas du tout. Celui
 * qui a déjà sonné est connu de la plateforme, qui s'en souvient d'un redémarrage à l'autre. */
static void catch_up(int64_t now)
{
    st.last_fired = max64(st.last_fired, platform_alarm_mark());
    rearm_after(max64(now - MISSED_MAX_S, st.last_fired));
}

static void tick_alarms(int64_t now)
{
    settings_t *s = settings_get();
    bool set = clock_is_set();
    /* Pas après un réglage manuel de l'heure : l'utilisateur est devant le poste */
    if (set && (!st.started || (!st.clock_was_set && clock_last_dab_sync())))
        catch_up(now);
    st.started = true;
    st.clock_was_set = set;

    if (st.armed_utc && now >= st.armed_utc) {
        if (now - st.armed_utc < MISSED_MAX_S)
            fire(st.armed_idx);
        st.last_fired = st.armed_utc;
        platform_set_alarm_mark(st.armed_utc);
        if (st.armed_snooze) {
            st.snooze_utc = 0;
        } else if (s->alarms[st.armed_idx].days == 0) {
            s->alarms[st.armed_idx].on = false;     /* réveil unique */
            settings_save();
        }
    }
    rearm(now);

    /* Pré-démarrage en sourdine, seulement si la radio n'est pas déjà utilisée */
    if (st.mode == APP_STANDBY && st.armed_utc && st.armed_utc - now <= PREROLL_S
        && st.preroll_utc != st.armed_utc) {
        off_finish();
        st.preroll_utc = st.armed_utc;
        uint16_t sid = alarm_sid(&s->alarms[st.armed_idx]);
        webradio_t w;
        if (alarm_web(&s->alarms[st.armed_idx], &w)) {
            /* le module redémarre, rejoint le Wi-Fi, ouvre le flux : il a PREROLL_S pour cela */
            radio_mute(true);
            web_want(&w, true);
            st.preroll_active = true;
        } else if (sid) {
            radio_mute(true);
            radio_play(sid);
            st.preroll_active = true;
        }
    }
    /* Réveil modifié ou désactivé pendant le pré-démarrage */
    if (st.preroll_active && st.mode == APP_STANDBY && st.preroll_utc != st.armed_utc) {
        st.web_wanted = false;
        radio_stop();
        radio_mute(false);
        st.preroll_active = false;
    }

    int64_t wake = st.armed_utc ? st.armed_utc - PREROLL_S : 0;
    if (wake != st.wakeup_set) {
        st.wakeup_set = wake;
        platform_set_wakeup(wake);
    }
}

static void tick_ringing(uint32_t now_ms)
{
    if (st.mode != APP_RINGING)
        return;
    const alarm_t *a = &settings_get()->alarms[st.ring_idx];
    if (!st.ring_tone) {
        bool playing;
        if (st.ring_web) {
            static replay_status_t rp;      /* hors de la pile */
            replay_get(&rp);
            playing = rp.state == REPLAY_PLAYING && rp.live;
        } else {
            radio_status_t rs;
            radio_get_status(&rs);
            playing = rs.state == RADIO_PLAYING;
        }
        if (playing) {
            st.silent_since = 0;
            st.grace_ms = GRACE_WARM_MS;
        } else {
            if (!st.silent_since)
                st.silent_since = now_ms;
            if (now_ms - st.silent_since > st.grace_ms) {
                LOG("app", "réveil %d : la radio ne s'entend pas, la sonnerie prend sa place", st.ring_idx + 1);
                start_tone(a);
            }
        }
    }
    if (now_ms - st.ring_start_ms > RING_MAX_MS)
        app_alarm_stop();
}

/* Minuteur de cuisine : indépendant des modes ; il sonne (sonnerie locale) par-dessus la
 * radio, qui reprend quand on l'arrête. */
static void tick_kitchen_timer(uint32_t now_ms)
{
    if (st.timer_end_ms && (int32_t)(now_ms - st.timer_end_ms) >= 0) {
        st.timer_end_ms = 0;
        st.timer_ring_ms = now_ms ? now_ms : 1;
        LOG("app", "minuteur : il sonne");
        note_activity(now_ms);
        st.lp_requested = false;
        st.dark_now = false;        /* l'alerte du minuteur doit se voir */
        /* par-dessus la radio (baissée pendant ce temps), au moins à mi-volume */
        const settings_t *s = settings_get();
        uint8_t vol = s->volume < 50 ? 50 : s->volume;
        radio_overlay(s->timer_tone, RADIO_OVERLAY_FOREVER, vol > s->volume_max ? s->volume_max : vol);
    }
    if (st.timer_ring_ms && now_ms - st.timer_ring_ms > TIMER_RING_MAX_MS)
        app_timer_dismiss();
}

static bool is_night(int hour)
{
    settings_t *s = settings_get();
    if (s->night_from == s->night_to)
        return false;
    if (s->night_from > s->night_to)
        return hour >= s->night_from || hour < s->night_to;
    return hour >= s->night_from && hour < s->night_to;
}

bool app_quiet_hours(int64_t utc)
{
    const settings_t *s = settings_get();
    struct tm l;
    clock_local(utc, &l);
    if (s->night_from == s->night_to)
        return l.tm_hour < 9 || l.tm_hour >= 20;
    return is_night(l.tm_hour);
}

uint32_t app_idle_ms(void)
{
    return platform_uptime_ms() - st.activity_up;
}

bool app_alarm_near(int margin_s)
{
    return st.mode == APP_RINGING || st.timer_end_ms || st.timer_ring_ms ||
           (st.armed_utc && st.armed_utc - clock_utc() < margin_s);
}

bool app_restart_unwelcome(void)
{
    return app_alarm_near(120) || st.snooze_utc;
}

/* Éclairage : en veille, le réglage jour ou nuit ; radio allumée ou sonnerie : plein éclairage le
 * jour, au moins 40 % la nuit. Un toucher en veille relève l'éclairage pour 20 s, le jour
 * seulement : la nuit, l'heure qu'on réveille s'affiche au niveau de nuit réglé, sans éblouir.
 * Seul le minuteur de cuisine qui sonne le relève encore la nuit : son alerte doit se voir. */
static void tick_backlight(uint32_t now_ms)
{
    settings_t *s = settings_get();
    struct tm l;
    clock_now(&l);
    bool night = is_night(l.tm_hour);
    int idle = night ? s->bright_night : s->bright_day;
    int active = night ? (s->bright_night > 40 ? s->bright_night : 40) : 100;
    bool raised = st.mode != APP_STANDBY ||
                  (now_ms - st.activity_ms < ACTIVITY_BOOST_MS && (!night || st.timer_ring_ms));
    int level;
    if (st.preview_level >= 0 && now_ms - st.preview_ms >= PREVIEW_MS)
        st.preview_level = -1;
    if (st.deep_off || (st.dark_now && !st.timer_end_ms && !st.timer_ring_ms))
        level = 0;      /* écran éteint tout de suite ; power.c l'endort ensuite. Pas si le minuteur tourne : il s'affiche */
    else if (st.preview_level >= 0)
        level = st.preview_level;
    else if (raised)
        level = active > idle ? active : idle;
    else
        level = idle;
    /* On allume, on éteint : le noir d'abord, sur la vue d'avant ; la vue change (ui.c suit app_view_mode),
     * l'interface redessine dans le noir, puis l'éclairage monte au niveau de la nouvelle vue */
    if (st.view_dim) {
        if (st.backlight <= 0 || now_ms - st.view_ms >= VIEW_DIM_MAX_MS) {
            st.view_dim = false;
            st.view_black_ms = now_ms;
        } else {
            level = 0;
        }
    }
    if (!st.view_dim && st.backlight <= 0 && now_ms - st.view_black_ms < VIEW_BLACK_MS)
        level = st.backlight < 0 ? level : 0;
    const int goal = level;
    if (level != st.backlight) {
        /* Progressif (ON_FADE_MS plus haut), sauf l'aperçu d'un réglage, qui suit le doigt, et le premier
         * niveau donné après le démarrage, où celui de la dalle n'est pas connu. */
        /* (et la basse consommation demandée : la carte ne tourne plus qu'un instant toutes les quinze
         * secondes, des paliers y traîneraient des dizaines de secondes) */
        if (st.backlight >= 0 && (st.preview_level < 0 || st.view_dim) && !(st.mode == APP_STANDBY && st.lp_requested && !st.peek)) {
            /* un palier par 50 ms écoulées : la durée ne dépend pas du rythme des tours */
            uint32_t steps = (now_ms - st.backlight_ms) / BACKLIGHT_STEP_MS;
            int at = st.backlight;
            if (!steps)
                return;
            if (steps > 4)
                steps = 4;      /* un tour qui a tardé ne fait pas sauter le fondu */
            for (; steps && at != level; steps--) {
                if (level > at) {
                    int up = at + at / 4 + 2;
                    if (up < BACKLIGHT_FLOOR)
                        up = BACKLIGHT_FLOOR;       /* de l'écran éteint : le premier niveau où il s'allume */
                    at = up < level ? up : level;
                } else {
                    int down = at - at / 5 - 1;
                    /* (sous le plancher, il s'éteindrait de lui-même : on finit d'un pas) */
                    at = down > level && down >= BACKLIGHT_FLOOR ? down : level;
                }
            }
            level = at;
        }
        st.backlight = level;
        st.backlight_ms = now_ms;
        platform_backlight((uint8_t)level);
    } else {
        st.backlight_ms = now_ms;       /* au repos : le prochain changement part de maintenant */
    }
    st.backlight_moving = st.backlight != goal;
}

/* Remise à l'heure par le DAB chaque nuit à 03:30 si la radio reste éteinte (le RTC dérive de
 * quelques secondes par jour). Heure inconnue (le RTC n'a pas de pile : c'est l'état qui suit toute
 * coupure de courant), la demande part dès le démarrage, puis toutes les 10 minutes : sans heure,
 * aucun réveil ne sonne. Le réglage « heure automatique » ne joue pas dans ce cas (radio.c). */
static void tick_time_sync(uint32_t now_ms)
{
    /* (pendant l'extinction en douceur la radio joue encore : la demande l'interromprait sans rien faire) */
    if (st.mode != APP_STANDBY || st.preroll_active || st.off_pending)
        return;
    if (!clock_is_set()) {
        if (!st.unset_sync_ms || now_ms - st.unset_sync_ms >= UNSET_SYNC_PERIOD_MS) {
            st.unset_sync_ms = now_ms ? now_ms : 1;
            if (stations_count())
                radio_sync_time();
        }
        return;
    }
    if (!settings_get()->auto_time)
        return;
    struct tm l;
    clock_now(&l);
    if (l.tm_hour == 3 && l.tm_min == 30 && st.sync_yday != l.tm_yday) {
        st.sync_yday = l.tm_yday;
        radio_sync_time();
    }
}

static void tick_low_power(uint32_t now_ms, int64_t now)
{
    if (st.mode != APP_STANDBY || st.lp_requested || st.preroll_active || st.timer_end_ms || st.timer_ring_ms || st.off_pending)
        return;
    if (st.backlight_moving || st.view_dim)
        return;     /* l'éclairage finit de descendre : endormie au milieu, la carte le garderait à mi-chemin */
    /* 20 s d'horloge avant de dormir ; une seconde seulement quand l'utilisateur vient d'éteindre la
     * radio avec le réglage « l'écran s'éteint » : le temps que l'interface revienne à l'horloge */
    uint32_t idle = st.dark_now ? DARK_NOW_MS : IDLE_LOW_POWER_MS;
    if (now_ms - st.activity_ms < idle || now_ms - st.hold_ms < idle)
        return;
    if (!clock_is_set() && stations_count() && now_ms - st.unset_sync_ms < 100000u)
        return;     /* la recherche de l'heure est en cours : la radio travaille */
    if (st.armed_utc && st.armed_utc - now <= PREROLL_S + 30)
        return;     /* le pré-démarrage est imminent */
    st.lp_requested = true;
    const settings_t *s = settings_get();
    platform_low_power(s->standby_mode != STANDBY_DEEP ? PLATFORM_LP_CLOCK
                       : s->standby_touch ? PLATFORM_LP_DARK_TOUCH : PLATFORM_LP_DARK);
}

void app_init(void)
{
    settings_init();
    duoctl_init();
    stations_init();
    /* Une touche garde une station DAB+ ou une radio en ligne, pas les deux. Les deux mémoires
     * s'écrivent séparément (les réglages, deux secondes après) : une coupure de courant entre les
     * deux peut laisser une touche avec l'une et l'autre. La radio en ligne, écrite la première, est
     * alors ce qui a été mémorisé en dernier : c'est elle qui reste. */
    settings_t *s = settings_get();
    webradio_t w;
    for (int i = 0; i < PRESETS_MAX; i++)
        if (s->presets[i] && webradio_preset_get(i, &w)) {
            s->presets[i] = 0;
            settings_save();
        }
    memset(&st, 0, sizeof(st));
    st.mode = APP_STANDBY;
    st.ring_idx = -1;
    st.backlight = -1;
    st.wakeup_set = -1;
    st.sync_yday = -1;
    st.preview_level = -1;
    note_activity(platform_millis());
    st.hold_ms = st.activity_ms - IDLE_LOW_POWER_MS;
    /* les réveils sont armés au premier app_tick, rattrapage compris (tick_alarms) */
}

/* Un son de l'utilisateur vient d'être supprimé depuis la page de configuration : les réveils et le
 * minuteur qui le faisaient sonner reviennent à la cloche. Sans cela, le prochain fichier déposé au
 * même emplacement sonnerait à sa place sans qu'on l'ait choisi. */
static void tick_sons(void)
{
    uint8_t gone = sons_take_deleted();
    if (!gone)
        return;
    settings_t *s = settings_get();
    bool changed = false;
    for (int i = 0; i <= ALARMS_MAX; i++) {
        uint8_t *tone = i < ALARMS_MAX ? &s->alarms[i].tone : &s->timer_tone;
        if (*tone >= SON_TONE_BASE && *tone < SON_TONE_BASE + SONS_MAX && (gone >> (*tone - SON_TONE_BASE) & 1u)) {
            *tone = TONE_BELL;
            changed = true;
        }
    }
    if (changed)
        settings_save();
}

void app_tick(void)
{
    uint32_t now_ms = platform_millis();
    int64_t now = clock_utc();
    tick_sons();
    settings_poll();
    tick_alarms(now);
    tick_web(now_ms);
    tick_ringing(now_ms);
    tick_kitchen_timer(now_ms);
    tick_off(now_ms);
    tick_heard(now_ms);
    tick_backlight(now_ms);
    tick_time_sync(now_ms);
    tick_low_power(now_ms, now);
}

app_mode_t app_mode(void)
{
    return st.mode;
}

void app_radio_on(void)
{
    settings_t *s = settings_get();
    bool from_standby = st.mode == APP_STANDBY;
    if (st.mode == APP_RINGING)
        stop_ringing();
    if (st.mode != APP_RADIO)
        LOG("app", "radio allumée");
    bool resumed = off_cancel();
    view_to_radio(st.mode);
    st.mode = APP_RADIO;
    st.preroll_active = false;
    st.deep_off = false;
    st.dark_now = false;
    note_activity(platform_millis());
    radio_mute(false);
    radio_set_volume(s->volume);
    st.web_wanted = false;
    uint16_t sid = resolve_sid(0);
    /* (rallumée pendant la descente du son : la station joue encore, pas de nouvel accord) */
    radio_status_t rs;
    radio_get_status(&rs);
    if (sid && !(resumed && rs.sid == sid && rs.state == RADIO_PLAYING))
        radio_play(sid);
    /* On écoutait une radio en ligne en éteignant le poste : elle reprend, par-dessus le DAB+, dès
     * que le module a redémarré. Si elle ne vient pas, le DAB+ est déjà là. */
    webradio_t w;
    if (webradio_last(&w))
        web_want(&w, false);
    /* Allumée par l'utilisateur : le son monte au lieu d'arriver d'un coup. Pas après un réveil, qui a sa
     * propre montée et joue déjà ; pas si le téléphone joue, que rien ne doit interrompre. */
    if (from_standby && !phone_plays())
        radio_soft_start(ON_FADE_MS);
}

void app_standby(void)
{
    bool was_on = st.mode == APP_RADIO;
    if (st.mode == APP_RINGING)
        stop_ringing();
    if (was_on)
        LOG("app", "radio éteinte : veille");
    /* Éteinte par l'utilisateur : le son descend, puis la radio s'arrête (tick_off) */
    bool soft = was_on && heard_to_fade();
    if (soft)
        radio_fade_out(OFF_FADE_MS);
    /* et l'écran descend au noir sur la vue de la radio ; l'heure ne vient qu'après, si elle doit rester */
    if (was_on)
        view_begin(APP_RADIO, APP_STANDBY);
    else
        st.view_dim = false;
    enter_standby_as(soft);
    /* L'utilisateur éteint la radio : avec le réglage « l'écran s'éteint », il s'éteint aussitôt.
     * Les autres retours en veille (réveil arrêté, rappel, démarrage) gardent leurs 20 s d'horloge. */
    st.dark_now = was_on && settings_get()->standby_mode == STANDBY_DEEP;
}

void app_toggle(void)
{
    if (st.timer_ring_ms) {
        app_timer_dismiss();
        return;
    }
    if (st.mode == APP_RINGING)
        app_alarm_stop();
    else if (st.mode == APP_RADIO)
        app_standby();
    else
        app_radio_on();
}

void app_deep_off(void)
{
    app_standby();
    /* Arrêt complet : la carte s'arrête dans la foulée, sans repasser par app_tick ; pas de fondu */
    if (st.off_pending) {
        st.off_pending = false;
        radio_stop();
    }
    st.snooze_utc = 0;
    st.deep_off = true;
    st.dark_now = false;
    st.lp_requested = true;
    st.backlight = 0;
    platform_backlight(0);
    platform_low_power(PLATFORM_LP_OFF);
}

void app_snooze(void)
{
    if (st.mode != APP_RINGING)
        return;
    const alarm_t *a = &settings_get()->alarms[st.ring_idx];
    st.snooze_utc = clock_utc() + a->snooze_min * 60;
    st.snooze_idx = st.ring_idx;
    LOG("app", "réveil %d : rappel dans %d min", st.ring_idx + 1, (int)a->snooze_min);
    view_begin(APP_RINGING, APP_STANDBY);       /* l'écran du réveil descend au noir, l'heure vient ensuite */
    stop_ringing();
    enter_standby();
    rearm(clock_utc());
}

void app_alarm_stop(void)
{
    /* Le réveil ne sonne déjà plus (rappel demandé, ou déjà arrêté) et son écran est en train de s'éteindre :
     * un appui sur « Arrêter » qui tombe encore dessus n'annule pas le rappel. Un réveil doit sonner. */
    if (st.mode != APP_RINGING && st.view_dim && st.view == APP_RINGING)
        return;
    if (st.mode == APP_RINGING) {
        LOG("app", "réveil %d : arrêté", st.ring_idx + 1);
        view_begin(APP_RINGING, APP_STANDBY);
    }
    stop_ringing();
    st.snooze_utc = 0;
    enter_standby();
    rearm(clock_utc());
}

int app_ringing_alarm(void)
{
    return st.mode == APP_RINGING ? st.ring_idx : -1;
}

bool app_ringing_tone(void)
{
    return st.mode == APP_RINGING && st.ring_tone;
}

void app_timer_start(uint32_t seconds)
{
    if (st.timer_ring_ms)
        app_timer_dismiss();
    if (!seconds) {
        st.timer_end_ms = 0;
        return;
    }
    uint32_t end = platform_millis() + seconds * 1000u;
    st.timer_end_ms = end ? end : 1;
    settings_t *s = settings_get();
    if (seconds / 60 && seconds / 60 <= 255 && s->timer_min != seconds / 60) {
        s->timer_min = (uint8_t)(seconds / 60);
        settings_save();
    }
}

void app_timer_add(int32_t seconds)
{
    uint32_t left = app_timer_remaining_s();
    int32_t n = (int32_t)left + seconds;
    app_timer_start(n > 0 ? (uint32_t)n : 0);
}

uint32_t app_timer_remaining_s(void)
{
    if (!st.timer_end_ms)
        return 0;
    int32_t left = (int32_t)(st.timer_end_ms - platform_millis());
    return left > 0 ? (uint32_t)(left + 999) / 1000 : 0;
}

bool app_timer_ringing(void)
{
    return st.timer_ring_ms != 0;
}

void app_timer_dismiss(void)
{
    if (!st.timer_ring_ms)
        return;
    st.timer_ring_ms = 0;
    radio_overlay(0, 0, 0);
    /* Compte comme une activité : sinon, en veille, la basse consommation pouvait démarrer au
     * tick suivant, avant que l'écran ne retire l'alerte (il fallait toucher une seconde fois) */
    note_activity(platform_millis());
    st.lp_requested = false;
}

bool app_next_alarm(int64_t *utc, int *index)
{
    if (!st.armed_utc)
        return false;
    if (utc)
        *utc = st.armed_utc;
    if (index)
        *index = st.armed_idx;
    return true;
}

void app_play_station(uint16_t sid)
{
    settings_t *s = settings_get();
    if (!sid)
        return;
    bool from_standby = st.mode == APP_STANDBY;
    if (st.mode == APP_RINGING)
        stop_ringing();
    if (st.mode != APP_RADIO) {
        off_cancel();
        view_to_radio(st.mode);
        st.mode = APP_RADIO;
        st.preroll_active = false;
        st.deep_off = false;
        st.dark_now = false;
        radio_mute(false);
        radio_set_volume(s->volume);
    }
    note_activity(platform_millis());
    st.web_wanted = false;
    webradio_set_last(NULL);        /* choisir une station DAB+, c'est quitter la radio en ligne */
    /* C'est la station restée accordée sous une radio en ligne ou un replay : il suffit de les
     * arrêter, elle s'entend aussitôt. La redemander referait l'accord, une à deux secondes de silence. */
    radio_status_t rs;
    radio_get_status(&rs);
    if (replay_active() && rs.sid == sid && rs.state == RADIO_PLAYING)
        replay_stop();
    else
        radio_play(sid);
    if (s->last_sid != sid) {
        s->last_sid = sid;
        settings_save();
    }
    /* poste allumé par ce choix (écran des stations en veille, page du module) : le son monte, comme au bouton */
    if (from_standby && !phone_plays())
        radio_soft_start(ON_FADE_MS);
}

void app_play_web(const webradio_t *w)
{
    settings_t *s = settings_get();
    bool from_standby = st.mode == APP_STANDBY;
    if (st.mode == APP_RINGING)
        stop_ringing();
    if (st.mode != APP_RADIO) {
        off_cancel();
        view_to_radio(st.mode);
        st.mode = APP_RADIO;
        st.preroll_active = false;
        st.deep_off = false;
        st.dark_now = false;
        radio_mute(false);
        radio_set_volume(s->volume);
        uint16_t sid = resolve_sid(0);
        if (sid)
            radio_play(sid);        /* le DAB+ dessous, pour y revenir d'un geste */
    }
    note_activity(platform_millis());
    st.web_wanted = false;
    webradio_play(w);
    webradio_set_last(w);
    if (from_standby && !phone_plays())
        radio_soft_start(ON_FADE_MS);
}

/* ---------------------------------------------------------------- présélections */

app_preset_kind_t app_preset_get(int n, char *name, size_t size)
{
    webradio_t w;
    if (name && size)
        name[0] = 0;
    if (n < 0 || n >= PRESETS_MAX)
        return APP_PRESET_EMPTY;
    if (webradio_preset_get(n, &w)) {
        if (name && size) {
            strncpy(name, w.name, size - 1);
            name[size - 1] = 0;
        }
        return APP_PRESET_WEB;
    }
    const station_t *dab = stations_find(settings_get()->presets[n]);
    if (!dab)
        return APP_PRESET_EMPTY;
    if (name && size) {
        strncpy(name, dab->label, size - 1);
        name[size - 1] = 0;
    }
    return APP_PRESET_DAB;
}

void app_preset_store_station(int n, uint16_t sid)
{
    settings_t *s = settings_get();
    if (n < 0 || n >= PRESETS_MAX || !sid)
        return;
    for (int i = 0; i < PRESETS_MAX; i++)
        if (s->presets[i] == sid)
            s->presets[i] = 0;
    s->presets[n] = sid;
    settings_save();
    webradio_preset_set(n, NULL);       /* la touche ne garde plus de radio en ligne */
}

bool app_preset_store_web(int n, const webradio_t *w)
{
    settings_t *s = settings_get();
    if (n < 0 || n >= PRESETS_MAX || !w->url[0] || !w->name[0])
        return false;
    int was = webradio_preset_find(w->url);
    if (was >= 0 && was != n)
        webradio_preset_set(was, NULL);
    if (!webradio_preset_set(n, w))
        return false;
    if (s->presets[n]) {                /* la touche ne garde plus de station DAB+ */
        s->presets[n] = 0;
        settings_save();
    }
    return true;
}

void app_presets_clear(void)
{
    settings_t *s = settings_get();
    memset(s->presets, 0, sizeof(s->presets));
    settings_save();
    webradio_preset_clear_all();
}

void app_play_preset(int n)
{
    webradio_t w;
    if (n < 0 || n >= PRESETS_MAX)
        return;
    if (webradio_preset_get(n, &w))
        app_play_web(&w);
    else if (settings_get()->presets[n])
        app_play_station(settings_get()->presets[n]);
}

void app_preset_step(int dir)
{
    static replay_status_t rp;      /* hors de la pile */
    settings_t *s = settings_get();
    webradio_t w;
    replay_get(&rp);
    /* Où l'on est : la touche de la radio en ligne écoutée, sinon celle de la station DAB+ */
    int pos = -1;
    if (rp.state != REPLAY_OFF && rp.live) {
        pos = webradio_preset_find(rp.web.url);
    } else {
        radio_status_t rs;
        radio_get_status(&rs);
        uint16_t cur = rs.sid ? rs.sid : s->last_sid;
        for (int i = 0; i < PRESETS_MAX; i++)
            if (s->presets[i] && s->presets[i] == cur && !webradio_preset_get(i, &w))
                pos = i;
    }
    /* sans module, ou avec un module qui ne sait pas les écouter, les radios en ligne sont sautées */
    bool web_ok = webradio_supported();
    for (int k = 1; k <= PRESETS_MAX; k++) {
        int i;
        if (pos < 0)
            i = dir > 0 ? k - 1 : PRESETS_MAX - k;
        else
            i = ((pos + (dir > 0 ? k : -k)) % PRESETS_MAX + PRESETS_MAX) % PRESETS_MAX;
        bool web = webradio_preset_get(i, &w);
        if (web ? web_ok : s->presets[i] != 0) {
            if (i != pos)
                app_play_preset(i);
            return;
        }
    }
}

/* Entre zéro et le seuil de coupure de l'ampli, il n'y a pas de volume : on est soit au seuil, soit
 * à zéro, ampli coupé, comme sur un potentiomètre à interrupteur. */
void app_set_volume(uint8_t volume)
{
    settings_t *s = settings_get();
    uint8_t floor = settings_volume_floor(s);
    if (volume > s->volume_max)
        volume = s->volume_max;
    if (volume && volume < floor)
        volume = volume * 2 >= floor ? floor : 0;   /* au plus proche */
    s->volume = volume;
    settings_save();
    /* Un réveil qui sonne a son propre volume : celui de l'écoute, changé pendant ce temps (un doigt
     * resté sur la molette quand le réveil se déclenche), ne doit pas le faire taire */
    if (st.mode == APP_RADIO)
        radio_set_volume(volume);
}

bool app_volume_step(int delta)
{
    const settings_t *s = settings_get();
    int floor = settings_volume_floor(s), v = s->volume + delta;
    /* Le cran de l'interrupteur : en descendant on s'arrête d'abord au seuil, quel que soit le pas
     * (le joystick en fait de cinq), et c'est le pas suivant qui coupe ; en montant, on y arrive */
    if (v < floor)
        v = delta > 0 || s->volume > floor ? floor : 0;
    v = v < 0 ? 0 : v > s->volume_max ? s->volume_max : v;
    bool moved = v != s->volume;
    app_set_volume((uint8_t)v);
    return moved;
}

bool app_volume_cut(void)
{
    const settings_t *s = settings_get();
    return s->volume < settings_volume_floor(s);
}

bool app_speaker_wanted(bool tone_active, bool phone_playing)
{
    /* Un réveil, le minuteur qui sonne, l'essai d'une sonnerie : ils ont leur propre volume et
     * doivent s'entendre, où que soit celui de l'écoute */
    if (st.mode == APP_RINGING || st.timer_ring_ms || tone_active)
        return true;
    if (st.mode != APP_RADIO && !phone_playing && !st.off_pending)
        return false;       /* (pendant la descente du son à l'extinction, l'ampli reste : sinon il la couperait) */
    return !app_volume_cut();
}

uint8_t app_click_volume(void)
{
    return app_volume_cut() ? 0 : settings_get()->volume;
}

void app_user_activity(void)
{
    note_activity(platform_millis());
    st.lp_requested = false;
    st.deep_off = false;
    st.dark_now = false;
    st.peek = false;        /* (la veille n'est plus demandée : les paliers n'ont plus besoin de power.c) */
}

void app_peek(void)
{
    st.dark_now = false;    /* l'éclairage revient, au niveau de la veille ; la veille reste demandée */
    st.peek = true;         /* par paliers : power.c tient la carte éveillée pendant ce temps */
}

bool app_fade_dark(void)
{
    st.dark_now = true;
    st.peek = true;
    /* (le minuteur qui tourne garde l'écran allumé : rien à attendre, power.c fait comme avant) */
    return st.backlight <= 0 || st.timer_end_ms || st.timer_ring_ms;
}

bool app_low_power_wanted(void)
{
    return st.mode == APP_STANDBY && st.lp_requested && !st.preroll_active;
}

void app_hold_low_power(void)
{
    st.hold_ms = platform_millis();
    /* Une veille déjà demandée est annulée ; un arrêt complet demandé au bouton ne l'est pas */
    if (!st.deep_off)
        st.lp_requested = false;
}

void app_backlight_preview(uint8_t percent)
{
    st.preview_level = percent;
    st.preview_ms = platform_millis();
}

void app_display_restored(void)
{
    st.backlight = 0;       /* la dalle sort de son sommeil image éteinte : l'éclairage remonte de zéro */
    st.backlight_ms = platform_millis();
    st.peek = false;
}
