/* Sortie audio : SAI1 → WM8994 (prise casque), PCM 16 bits stéréo.
 *
 * Un tampon circulaire PCM (SDRAM) découple le décodeur de la DMA. Le volume est appliqué
 * numériquement dans l'interruption DMA (pas d'accès I2C hors de l'initialisation : le bus
 * I2C4 est partagé avec le tactile). La dérive entre l'horloge de l'émetteur et celle du codec
 * est compensée en ajustant la PLL2 (mode fractionnaire) selon le remplissage du tampon.
 */
#ifndef AUDIO_OUT_H
#define AUDIO_OUT_H

#include <stdbool.h>
#include <stdint.h>

#include "duo.h"
#include "eq.h"

bool audio_out_init(void);
/* Change la fréquence d'échantillonnage (32000 ou 48000) ; vide le tampon. */
void audio_out_set_rate(uint32_t rate);
uint32_t audio_out_rate(void);

/* Ajoute des trames stéréo entrelacées. Retourne le nombre de trames acceptées. */
uint32_t audio_out_write(const int16_t *frames, uint32_t n);
/* Trames en attente dans le tampon */
uint32_t audio_out_level(void);
uint32_t audio_out_free(void);
void audio_out_flush(void);
/* Retire du tampon les trames les plus récentes pour n'en garder que `keep` en attente ; retourne
 * le nombre de trames retirées (elles ne seront pas jouées). Depuis la tâche qui écrit seulement. */
uint32_t audio_out_trim(uint32_t keep);

/* Volume 0..100 (courbe logarithmique), appliqué progressivement */
void audio_out_volume(uint8_t volume);
/* Régulation de dérive, appelée ~toutes les 100 ms en direct : `level` est le retard total
 * mesuré (trames PCM + AU en attente), `target` le retard visé. target = 0 la désactive. */
void audio_out_regulate(uint32_t level, uint32_t target);

/* Voie superposée (minuteur, essai de sonnerie) : mixée par-dessus la sortie principale,
 * qui est alors baissée de 12 dB. Volume propre 0..100. */
uint32_t audio_out_overlay_write(const int16_t *frames, uint32_t n);
uint32_t audio_out_overlay_level(void);
void audio_out_overlay_flush(void);
void audio_out_overlay_volume(uint8_t volume);

/* Son de touche, mixé par-dessus le son en cours, au niveau du volume d'écoute donné (0..100, même
 * courbe que audio_out_volume ; 0 : pas de son) */
void audio_out_click(uint8_t volume);

/* Recopie de ce qui est joué (enceinte Bluetooth) : `fn` reçoit, dans l'interruption DMA, chaque
 * bloc de trames stéréo à 48 kHz, sons superposés compris, sans le son des touches, avec un gain
 * plus doux que celui du haut-parleur (l'enceinte a son propre volume). NULL arrête la recopie. */
void audio_out_tap(void (*fn)(const int16_t *frames, uint32_t n));
/* L'enceinte est-elle réglée à son propre maximum (le module le demande, elle peut refuser) ? Alors le
 * volume du poste descend plus bas pour elle, qui n'a plus que lui. Sans effet au-dessus de 50. */
void audio_out_tap_full(bool full);
/* Coupe le haut-parleur du poste (le son continue vers la recopie) */
void audio_out_mute_internal(bool mute);
/* Poste et enceinte ensemble (duo.h) : le son du haut-parleur du poste est retardé de `delay_ms`,
 * pour tomber avec celui de l'enceinte, et en stéréo chacun ne joue que sa voie. Les sonneries
 * suivent ; le son des touches n'est pas retardé. DUO_OFF et 0 : comme sans enceinte. */
void audio_out_duo(duo_mode_t mode, uint16_t delay_ms);
/* Équilibre des deux quand une enceinte joue avec le poste : de combien le poste doit rester en dessous
 * d'elle, ou elle en dessous de lui, en dixièmes de dB (0 à AUDIO_DUO_MAX).
 *
 * Une petite enceinte est bien moins forte que le poste pour le même signal. Retirer simplement ces
 * décibels au poste la laisserait aussi faible qu'avant, et baisserait tout le reste : c'est donc elle qui
 * monte aux volumes bas, et le poste qui baisse aux volumes hauts. À 100, elle joue à son maximum ; de l'un
 * à l'autre bout de la molette, l'écart entre les deux reste le même.
 * `ringing` : un réveil sonne, le poste joue à son volume entier. 0 et 0 : comme sans enceinte. */
#define AUDIO_DUO_MAX 250
void audio_out_duo_volumes(uint8_t local_tenths, uint8_t remote_tenths, bool ringing);
/* Bips de mesure (bips.h) : `cycles` cycles de 4 s, après une seconde de silence qui laisse l'ampli du
 * poste démarrer ; 0 les arrête. Pendant ce temps le programme se tait des deux côtés, et le poste joue
 * les siens même coupé (audio_out_mute_internal) ou sous le seuil de l'ampli. Chaque côté a son niveau, en
 * dixièmes de dB sous le plein niveau (0 à -900), où que soit le volume de l'écoute. `ear` : bips d'essai à
 * l'oreille, que le poste joue avec son retard, comme le programme ; sinon bips de mesure, sans ce retard.
 * false : refusé, la sortie n'est pas à 48 kHz. */
bool audio_out_bips(uint8_t cycles, int16_t local_tenths, int16_t remote_tenths, bool ear);
void audio_out_bips_level(int16_t local_tenths, int16_t remote_tenths);     /* change ceux qui jouent */
uint8_t audio_out_bips_left(void);      /* cycles encore à jouer, celui en cours compris */

/* Mesure du retard de l'enceinte par les micros du module (bt/duoctl.h) : un silence, et dedans un bip
 * éclair par essai.
 *
 * audio_out_flash_mute(true) : le programme se tait des deux côtés, en fondu de 10 ms, et le haut-parleur du
 * poste est coupé à sa sortie (son retard garde encore du programme : il ne le joue pas) ; un son que l'on
 * n'entend pas (bips_hold) tient l'enceinte éveillée. L'enceinte, elle, joue encore ce qui était parti vers
 * elle : c'est à l'appelant d'attendre son retard avant de lancer un bip. false : refusé (sortie arrêtée ou
 * pas à 48 kHz, bips de mesure en cours). Oublié, le silence se lève de lui-même au bout de trente secondes.
 *
 * audio_out_flash_fire() : un balayage de 20 ms (bips_flash) part au bloc suivant, au même échantillon dans
 * le poste, sans son retard, et vers l'enceinte, chacun à son niveau, en dixièmes de dB sous le plein niveau
 * (0 : l'enceinte à fond). false : refusé (pas de silence en cours).
 *
 * audio_out_flash_mute(false) : le programme reprend, et la sortie du poste est rouverte. Chacun ne rejoue le
 * programme qu'après son retard : le poste rend d'abord ce que le sien garde du silence. */
bool audio_out_flash_mute(bool on);
bool audio_out_flash_fire(int16_t local_tenths, int16_t remote_tenths);
bool audio_out_flash_muted(void);       /* le silence est en place (demandé, pas levé d'office) */
/* L'enceinte attend sa mesure : elle ne reçoit ni le programme, ni les sonneries, ni les signaux du poste,
 * seulement les bips de mesure et le son qui la tient éveillée. Le poste, lui, joue comme d'habitude. Le
 * niveau rendu par audio_out_tap_level() reste celui qu'elle aurait. */
void audio_out_tap_hold(bool on);
/* Le son qui tient l'enceinte éveillée pendant les silences : d'origine 30 Hz, que l'on n'entend pas ;
 * `loud` : 120 Hz, qui s'entend, pour l'essai qui suit un bip de l'enceinte pas entendu (elle dort peut-être) */
void audio_out_hold_loud(bool loud);
bool audio_out_flash_busy(void);        /* silence ou bip en cours */
/* Niveau du programme envoyé en ce moment à l'enceinte, et au haut-parleur du poste : gain appliqué, en
 * dixièmes de dB sous le plein niveau (-900 : rien) */
int16_t audio_out_tap_level(void);
int16_t audio_out_local_level(void);
/* Ampli du poste demandé pendant `ms`, quel que soit le volume ; et : est-il allumé, son passant ? */
void audio_out_amp_need(uint32_t ms);
bool audio_out_amp_ready(void);

/* Égaliseur du haut-parleur du poste (eq.h) : préréglage, graves, aigus, compensation à bas volume.
 * Les deux voies y sont aussi additionnées, l'ampli étant mono. */
void audio_out_eq(const eq_user_t *u);

/* Recherche du bruit de fond : le haut-parleur ne reçoit plus que du silence, sans que rien d'autre
 * ne change (l'ampli reste commandé par audio_out_amp_poll) */
void audio_out_silence(bool on);

/* Coupe le codec (veille) / le rallume */
void audio_out_power(bool on);
/* Ampli du haut-parleur, alimenté à travers le shield (amp.h). À appeler toutes les 50 ms : `want`
 * dit si le poste doit se faire entendre. Il reste éteint codec coupé ou haut-parleur coupé. */
void audio_out_amp_poll(bool want);
bool audio_out_amp_on(void);

typedef struct {
    uint32_t underruns;
    int32_t ppm;            /* correction appliquée */
    float limiter_db;       /* réduction du limiteur de l'égaliseur en ce moment (0 = aucune) */
    uint32_t eq_resets;     /* remises à zéro des filtres : doit rester à 0 */
} audio_out_stats_t;
void audio_out_stats(audio_out_stats_t *st);

#endif
