/* Réglages persistants. Partagés carte / simulateur. */
#ifndef SETTINGS_H
#define SETTINGS_H

#include <stdbool.h>
#include <stdint.h>

#define PRESETS_MAX 8
#define ALARMS_MAX 4
#define SETTINGS_BRIGHT_MIN 5     /* rétroéclairage minimal (%), comme DISPLAY_BRIGHTNESS_MIN */
#define SETTINGS_VOLUME_MAX_MIN 10  /* plus petite valeur du « volume maximal » */
/* Ampli du haut-parleur coupé à bas volume (réglage amp_cut) : seuil le plus haut, et « jamais » */
#define SETTINGS_AMP_CUT_MAX 30
#define SETTINGS_AMP_CUT_NEVER 255

/* ALARM_SRC_WEB (radio 0.12.0) : une radio en ligne favorite. Une version antérieure du
 * micrologiciel, remise par un retour en arrière, ne connaît pas cette valeur : elle sonne. */
typedef enum { ALARM_SRC_STATION = 0, ALARM_SRC_TONE = 1, ALARM_SRC_WEB = 2 } alarm_source_t;
/* Ce que fait l'écran quand on éteint la radio : il garde l'heure, ou il s'éteint */
typedef enum { STANDBY_CLOCK = 0, STANDBY_DEEP = 1 } standby_mode_t;

typedef struct {
    bool on;
    uint8_t hh, mm;
    uint8_t days;           /* bit 0 = lundi ... bit 6 = dimanche ; 0 = une seule fois */
    uint8_t source;         /* alarm_source_t */
    uint16_t sid;           /* station si source = STATION ; numéro de la favorite (webradio_fav_find) si source = WEB */
    uint8_t volume;         /* 0..100 */
    uint8_t fade_s;         /* montée progressive 0..120 s */
    uint8_t snooze_min;     /* 1..30 */
    uint8_t tone;           /* sonnerie (tones.h) : source SONNERIE, et secours si la radio se tait */
} alarm_t;

typedef struct {
    uint16_t presets[PRESETS_MAX];  /* SId, 0 = vide */
    alarm_t alarms[ALARMS_MAX];
    uint8_t volume;                 /* volume courant 0..100 */
    uint8_t volume_max;
    uint8_t bright_day, bright_night;   /* SETTINGS_BRIGHT_MIN..100 */
    uint8_t night_from, night_to;       /* heures locales */
    uint8_t standby_mode;               /* standby_mode_t */
    bool auto_time;                     /* heure du DAB */
    uint16_t last_sid;
    uint8_t timer_min;                  /* dernière durée du minuteur de cuisine */
    uint8_t key_click_off;              /* 1 = pas de son au toucher (0 par défaut : son actif) */
    /* --- ajouts de la version 2 (les réglages v1 sont repris tels quels) --- */
    uint8_t timer_tone;                 /* sonnerie du minuteur de cuisine */
    /* --- ajouts de la version 0.6, pris sur la réserve : 0 est partout la valeur par défaut, celle
     * que trouve un poste mis à jour --- */
    uint8_t eq_preset;                  /* égaliseur (eq.h) : 0 = « Normal » */
    int8_t eq_bass, eq_treble;          /* graves et aigus, -6 à +6 dB */
    uint8_t eq_loudness;                /* 1 = graves et aigus relevés à bas volume */
    uint8_t cpu_fast;                   /* 1 = processeur toujours à pleine vitesse (cpuclk.h) */
    /* --- ajout de la version 0.7 --- */
    uint8_t standby_touch;              /* écran éteint en veille (STANDBY_DEEP) : 1 = un toucher montre l'heure */
    /* --- ajouts de la version 0.9 : mise à jour par GitHub (majauto.h) --- */
    uint8_t maj_manual;                 /* 1 = ne pas chercher chaque jour s'il y a une nouvelle version */
    uint16_t maj_tag;                   /* dernière version installée d'office, ou essayée (majauto.c) */
    uint8_t maj_auto;                   /* 1 = l'installer sans demander, en veille et le jour */
    uint8_t maj_tries;                  /* essais de cette version qui n'ont pas abouti */
    /* --- ajout de la version 0.10 --- */
    uint8_t amp_cut;                    /* ampli coupé sous ce volume : 0 = d'origine (à zéro seulement),
                                         * 1 à SETTINGS_AMP_CUT_MAX, ou SETTINGS_AMP_CUT_NEVER */
    /* --- ajouts de la version 0.17 : le haut-parleur du poste pendant qu'une enceinte joue (duo.h) --- */
    uint8_t spk_duo;                    /* duo_mode_t : 0 = le poste se tait (d'origine) */
    uint8_t spk_delay;                  /* retard du poste : 0 = d'origine, sinon (n - 1) pas de 5 ms (duo_delay_ms) */
    /* --- ajout de la version 0.19, pris sur la réserve : mesure du retard par les micros du module (duoctl.h) --- */
    uint8_t spk_mic;                    /* bit 7 : 1 = ne pas la refaire à chaque connexion de l'enceinte ; bits 0 à 6 :
                                         * niveau du bip éclair du poste, 0 = d'origine (duoctl.c) */
} settings_t;

/* Taille de la version 1 du bloc : les champs v1 ne doivent jamais bouger */
#define SETTINGS_V1_SIZE 76
_Static_assert(sizeof(alarm_t) == 12, "alarm_t : taille modifiée");
_Static_assert(__builtin_offsetof(settings_t, timer_tone) == SETTINGS_V1_SIZE, "settings_t : champs v1 déplacés");
/* La version 2 du bloc garde sa taille : une version antérieure du micrologiciel, remise par un
 * retour en arrière, doit pouvoir le relire */
_Static_assert(sizeof(settings_t) == 92, "settings_t : taille du bloc v2 modifiée");
_Static_assert(__builtin_offsetof(settings_t, maj_manual) == 83 && __builtin_offsetof(settings_t, amp_cut) == 88 &&
                   __builtin_offsetof(settings_t, spk_duo) == 89 && __builtin_offsetof(settings_t, spk_delay) == 90,
               "settings_t : les ajouts ont changé de place");

/* Volume le plus bas qui s'entend, d'après le réglage « ampli coupé sous le volume » : en dessous,
 * le volume vaut 0 et l'ampli est éteint. 0 : l'ampli n'est jamais coupé pour cela. */
uint8_t settings_volume_floor(const settings_t *s);

void settings_init(void);           /* charge, ou valeurs par défaut */
settings_t *settings_get(void);     /* modifiable en place, puis settings_save() */
void settings_save(void);           /* écriture différée (regroupe les modifications) */
void settings_poll(void);           /* à appeler régulièrement : écrit si modifié depuis 2 s */
void settings_defaults(settings_t *s);

#endif
