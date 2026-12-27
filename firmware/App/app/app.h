/* Logique applicative : modes (radio, veille, sonnerie), réveils, snooze, minuterie.
 * Portable : appelée périodiquement par la tâche UI (carte) ou la boucle du simulateur.
 */
#ifndef APP_H
#define APP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "settings.h"
#include "webradio.h"

typedef enum {
    APP_RADIO,      /* radio allumée */
    APP_STANDBY,    /* veille : heure affichée, radio coupée */
    APP_RINGING,    /* réveil en cours */
} app_mode_t;

void app_init(void);
/* À appeler au moins toutes les 200 ms. */
void app_tick(void);

app_mode_t app_mode(void);
void app_radio_on(void);            /* allume et joue la dernière station */
void app_standby(void);
void app_toggle(void);              /* bouton Wakeup appui court */
void app_deep_off(void);            /* bouton Wakeup appui long */

void app_snooze(void);
void app_alarm_stop(void);
int app_ringing_alarm(void);        /* index du réveil qui sonne, -1 sinon */
/* Le réveil qui sonne joue sa sonnerie : c'est sa source, ou la radio n'est pas venue à temps */
bool app_ringing_tone(void);

/* Minuteur de cuisine : compte à rebours qui sonne à la fin, radio allumée ou non.
 * app_timer_start(0) l'arrête ; app_timer_add ajoute ou retire du temps. */
void app_timer_start(uint32_t seconds);
void app_timer_add(int32_t seconds);
uint32_t app_timer_remaining_s(void);     /* 0 = arrêté */
bool app_timer_ringing(void);
void app_timer_dismiss(void);

/* Prochain réveil : retourne false si aucun, sinon l'instant UTC et l'index. */
bool app_next_alarm(int64_t *utc, int *index);

/* Présélections : une touche garde une station DAB+ (son SId, dans les réglages) ou une radio en
 * ligne (webradio_preset_*), jamais les deux. `n` de 0 à PRESETS_MAX - 1. */
typedef enum { APP_PRESET_EMPTY, APP_PRESET_DAB, APP_PRESET_WEB } app_preset_kind_t;
/* Ce que garde la touche. `name`, s'il n'est pas NULL, reçoit le nom de sa station (vide si la
 * touche est libre, ou si sa station DAB+ n'est plus dans la liste : elle compte alors pour libre). */
app_preset_kind_t app_preset_get(int n, char *name, size_t size);
/* Mémorise une station sur la touche. Une station n'occupe qu'une touche : elle quitte celle où
 * elle était. false : radio en ligne sans nom ou sans adresse. */
void app_preset_store_station(int n, uint16_t sid);
bool app_preset_store_web(int n, const webradio_t *st);
void app_presets_clear(void);
void app_play_preset(int n);
void app_preset_step(int dir);      /* joystick gauche/droite : touche occupée suivante ou précédente */
void app_play_station(uint16_t sid);    /* allume la radio si besoin et mémorise last_sid */
/* Radio en ligne (webradio.h) : allume la radio si besoin, écoute la station, et s'en souvient : elle
 * reprendra d'elle-même quand on rallumera le poste. Le DAB+ reste accordé dessous ; on y revient en
 * choisissant une station DAB+ (app_play_station), ce qui arrête la radio en ligne et l'oublie. */
void app_play_web(const webradio_t *st);

/* Volume d'écoute (borné par volume_max, mémorisé). Sous le seuil du réglage « ampli coupé sous le
 * volume » (settings_volume_floor), il n'y a que zéro : l'ampli est alors éteint. */
void app_set_volume(uint8_t volume);
/* Molette de l'écran, joystick haut/bas. Retourne false si le volume était déjà en butée. */
bool app_volume_step(int delta);
/* Le volume d'écoute est sous le seuil : rien à entendre, l'ampli peut être coupé */
bool app_volume_cut(void);
/* Le haut-parleur a-t-il quelque chose à jouer ? C'est ce qui allume son ampli. `tone_active` : une
 * sonnerie joue (réveil, minuteur, essai) ; `phone_playing` : le téléphone envoie du son. */
bool app_speaker_wanted(bool tone_active, bool phone_playing);
/* Volume des sons de touche : celui de l'écoute, 0 quand elle est coupée */
uint8_t app_click_volume(void);

/* Déclenche immédiatement le réveil index (essais, simulateur). */
void app_ring_now(int index);

/* Prochain déclenchement d'un réveil strictement après l'instant UTC after, 0 si aucun
 * (réveil désactivé). Fonction pure, sans état. */
int64_t app_alarm_next_utc(const alarm_t *alarm, int64_t after);

/* Activité utilisateur (toucher, joystick) : réveille l'éclairage en veille. */
void app_user_activity(void);

/* Heures où le poste n'entreprend rien de lui-même : la nuit des réglages de l'affichage, ou de 20 h à
 * 9 h si aucune nuit n'y est réglée */
bool app_quiet_hours(int64_t utc);
/* Temps écoulé depuis le dernier geste de l'utilisateur, veille comprise */
uint32_t app_idle_ms(void);
/* Un réveil ou le minuteur sonne, le minuteur tourne, ou un réveil (rappel compris) tombe dans moins de
 * `margin_s` secondes */
bool app_alarm_near(int margin_s);
/* Redémarrer maintenant ferait perdre une sonnerie, un rappel ou le minuteur, gardés en mémoire vive */
bool app_restart_unwelcome(void);
/* La basse consommation demandée (platform_low_power) est-elle toujours voulue ? Non dès qu'on
 * touche l'écran ou qu'un réveil se prépare. */
bool app_low_power_wanted(void);
/* L'interface montre autre chose que l'horloge (menu, fenêtre) : pas de basse consommation tant
 * qu'elle le répète, sans relever l'éclairage comme le fait une activité. */
void app_hold_low_power(void);
/* Aperçu d'un réglage de luminosité : appliqué 2 s après le dernier appel, puis l'éclairage normal */
void app_backlight_preview(uint8_t percent);
/* L'écran vient d'être rallumé hors de app (sortie d'un arrêt complet) : réappliquer l'éclairage */
void app_display_restored(void);
/* Veille écran éteint : un toucher vient de réveiller le poste pour montrer l'heure. L'éclairage
 * revient au niveau de la veille ; la basse consommation reste demandée (power.c y retourne seul). */
void app_peek(void);
/* power.c, avant d'endormir la dalle (fin de l'heure montrée un instant, veille écran éteint) : l'éclairage
 * descend par paliers. true : il est à zéro, la dalle peut dormir. */
bool app_fade_dark(void);
/* Ce que l'écran doit montrer. C'est le mode, sauf quand on allume ou qu'on éteint le poste : l'éclairage
 * descend d'abord au noir sur la vue en cours, la vue change dans le noir, puis il remonte. */
app_mode_t app_view_mode(void);

#endif
