/* Réglages persistants : écriture différée de 2 s pour regrouper les modifications
 * (un curseur déplacé au doigt ne doit pas écrire la flash à chaque pas). */
#include "settings.h"

#include "duo.h"

#include <string.h>

#include "blob.h"
#include "eq.h"
#include "platform.h"
#include "sons.h"
#include "tones.h"

#define SETTINGS_VER 2
#define SAVE_DELAY_MS 2000

static settings_t settings;
static bool dirty;
static uint32_t dirty_since;

void settings_defaults(settings_t *s)
{
    memset(s, 0, sizeof(*s));
    static const alarm_t def[ALARMS_MAX] = {
        { false, 6, 45, 0x1F, ALARM_SRC_STATION, 0, 35, 30, 9, TONE_BELL },   /* lundi à vendredi */
        { false, 8, 30, 0x60, ALARM_SRC_STATION, 0, 30, 60, 9, TONE_SYNTH },  /* samedi et dimanche */
        { false, 7, 0, 0, ALARM_SRC_STATION, 0, 35, 30, 9, TONE_BELL },
        { false, 7, 0, 0, ALARM_SRC_TONE, 0, 40, 0, 5, TONE_DIGITAL },
    };
    memcpy(s->alarms, def, sizeof(def));
    s->volume = 30;
    s->volume_max = 90;
    s->bright_day = 80;
    s->bright_night = 15;
    s->night_from = 22;
    s->night_to = 7;
    s->standby_mode = STANDBY_CLOCK;
    s->auto_time = true;
    s->timer_min = 5;
    s->timer_tone = TONE_CHIME;
}

uint8_t settings_volume_floor(const settings_t *s)
{
    if (s->amp_cut == SETTINGS_AMP_CUT_NEVER)
        return 0;
    uint8_t f = s->amp_cut ? s->amp_cut : 1;
    return f > s->volume_max ? s->volume_max : f;   /* le volume maximal reste toujours audible */
}

/* Un numéro de sonnerie qui se choisit : une sonnerie du poste, ou un son déposé par l'utilisateur. Jusqu'à la
 * radio 0.18.2 seules les premières passaient : un son de l'utilisateur choisi pour un réveil ou le minuteur
 * redevenait la cloche ou le carillon à l'écriture suivante des réglages, deux secondes après. */
static bool ring_id_ok(uint8_t id)
{
    return id < TONE_COUNT || (id >= SON_TONE_BASE && id < SON_TONE_BASE + SONS_MAX);
}

static void sanitize(settings_t *s)
{
    if (s->volume_max < SETTINGS_VOLUME_MAX_MIN || s->volume_max > 100)
        s->volume_max = 100;
    if (s->volume > s->volume_max)
        s->volume = s->volume_max;
    if (s->amp_cut > SETTINGS_AMP_CUT_MAX && s->amp_cut != SETTINGS_AMP_CUT_NEVER)
        s->amp_cut = 0;
    if (s->spk_duo >= DUO_MODES)
        s->spk_duo = DUO_OFF;
    if (s->spk_delay > duo_delay_store(DUO_DELAY_MAX_MS))
        s->spk_delay = 0;
    /* entre zéro et le seuil, il n'y a pas de volume : l'ampli y serait coupé */
    if (s->volume && s->volume < settings_volume_floor(s))
        s->volume = settings_volume_floor(s);
    if (s->night_from > 23) s->night_from = 22;
    if (s->night_to > 23) s->night_to = 7;
    if (s->bright_day > 100) s->bright_day = 100;
    if (s->bright_night > 100) s->bright_night = 100;
    if (s->bright_day < SETTINGS_BRIGHT_MIN) s->bright_day = SETTINGS_BRIGHT_MIN;
    if (s->bright_night < SETTINGS_BRIGHT_MIN) s->bright_night = SETTINGS_BRIGHT_MIN;
    if (!ring_id_ok(s->timer_tone)) s->timer_tone = TONE_CHIME;
    if (s->eq_preset >= eq_preset_count()) s->eq_preset = 0;
    if (s->eq_bass > EQ_TONE_MAX || s->eq_bass < -EQ_TONE_MAX) s->eq_bass = 0;
    if (s->eq_treble > EQ_TONE_MAX || s->eq_treble < -EQ_TONE_MAX) s->eq_treble = 0;
    if (s->eq_loudness > 1) s->eq_loudness = 0;
    if (s->cpu_fast > 1) s->cpu_fast = 0;
    if (s->standby_mode > STANDBY_DEEP) s->standby_mode = STANDBY_CLOCK;
    if (s->standby_touch > 1) s->standby_touch = 0;
    if (s->maj_manual > 1) s->maj_manual = 0;
    if (s->maj_auto > 1) s->maj_auto = 0;
    for (int i = 0; i < ALARMS_MAX; i++) {
        alarm_t *a = &s->alarms[i];
        if (a->hh > 23) a->hh = 7;
        if (a->mm > 59) a->mm = 0;
        a->days &= 0x7F;
        if (a->volume > 100) a->volume = 100;
        if (a->fade_s > 120) a->fade_s = 120;
        if (a->snooze_min < 1 || a->snooze_min > 30) a->snooze_min = 9;
        if (!ring_id_ok(a->tone)) a->tone = TONE_BELL;
    }
}

void settings_init(void)
{
    if (!blob_load(STORE_SETTINGS, SETTINGS_VER, &settings, sizeof(settings))) {
        settings_defaults(&settings);
        /* Migration : un bloc v1 remplit le début de la structure, les ajouts gardent
         * leur valeur par défaut */
        settings_t v1 = settings;
        if (blob_load(STORE_SETTINGS, 1, &v1, SETTINGS_V1_SIZE)) {
            settings = v1;
            dirty = true;
            dirty_since = platform_millis();
        }
    }
    sanitize(&settings);
}

settings_t *settings_get(void)
{
    return &settings;
}

void settings_save(void)
{
    dirty = true;
    dirty_since = platform_millis();
}

void settings_poll(void)
{
    if (dirty && platform_millis() - dirty_since >= SAVE_DELAY_MS) {
        /* avant d'écrire : un réglage changé par une autre tâche pendant l'écriture sera écrit à son tour */
        dirty = false;
        sanitize(&settings);
        blob_save(STORE_SETTINGS, SETTINGS_VER, &settings, sizeof(settings));
    }
}
