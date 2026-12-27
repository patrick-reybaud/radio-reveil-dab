/* Sonneries synthétisées en temps réel (portable : carte, simulateur, outil de rendu WAV).
 *
 * Chaque sonnerie est une boucle sans fin : le générateur produit des trames stéréo 16 bits
 * à la fréquence demandée. Aucune allocation ; la structure (≈ 60 Ko, ligne à retard de
 * l'écho comprise) est à placer en statique.
 */
#ifndef TONES_H
#define TONES_H

#include <stdint.h>

typedef enum {
    TONE_BELL = 0,      /* réveil mécanique à double cloche */
    TONE_DIGITAL,       /* réveil à quartz des années 80 : « bi-bi-bi-bip » */
    TONE_SYNTH,         /* nappes et arpège de synthétiseur analogique, écho stéréo */
    TONE_CHIME,         /* carillon doux à trois notes */
    TONE_BEEP,          /* bip simple */
    TONE_COUNT
} tone_id_t;

/* Signaux du poste, hors de la liste des sonneries que l'on choisit pour un réveil : trois notes de cloche,
 * jouées une fois, puis le silence. Montantes quand l'écoute passe au téléphone ou au replay, descendantes
 * quand elle revient à la radio (app.c). */
#define TONE_SWITCH_UP TONE_COUNT
#define TONE_SWITCH_DOWN (TONE_COUNT + 1)
#define TONE_ALL (TONE_COUNT + 2)       /* tous les numéros que tone_init() connaît */
#define TONE_SWITCH_MS 1900             /* passé ce temps il n'en reste rien à entendre : on peut couper */

const char *tone_name(uint8_t id);

#define TONE_DELAY_MAX 19200   /* 400 ms à 48 kHz */
#define TONE_RES_MAX 12

typedef struct {
    float y1, y2, a1, a2, in_gain;
    uint8_t ch;             /* 0 gauche, 1 droite, 2 les deux */
} tone_res_t;

typedef struct {
    float lp, bp;
} tone_svf_t;

typedef struct {
    uint8_t id;
    uint32_t rate;
    uint32_t n;             /* trames produites depuis le début */
    uint32_t rnd;

    /* résonateurs (cloches, carillon) */
    tone_res_t res[TONE_RES_MAX];
    int nres;
    float click_env;

    /* synthétiseur */
    float pad_ph[8], arp_ph, arp_env, lfo_ph;
    float pad_inc[8], arp_inc, arp_decay, k_pad;   /* précalculés (pas de powf par échantillon) */
    uint32_t last_step;
    tone_svf_t pad_f[2], arp_f;
    int16_t delay[2][TONE_DELAY_MAX];
    uint32_t dpos;
    float osc_ph;           /* bip, digital */
} tone_gen_t;

void tone_init(tone_gen_t *g, uint8_t id, uint32_t rate);
/* Ajoute (mixe) frames trames stéréo dans out, multipliées par gain (0..1) */
void tone_render(tone_gen_t *g, int16_t *out, uint32_t frames, float gain);

#endif
