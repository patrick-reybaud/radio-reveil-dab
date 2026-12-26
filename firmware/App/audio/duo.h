/* Haut-parleur du poste et enceinte Bluetooth ensemble (radio 0.17.0).
 *
 * L'enceinte joue en retard sur le poste : le temps de la conversion vers 44,1 kHz, de l'avance
 * gardée chez le module, et le sien, qui dépend de l'enceinte. Pour que les deux s'entendent
 * ensemble, le son du poste est retardé d'autant ; ce retard se règle à l'oreille (Réglages ›
 * Bluetooth). En « stéréo », le poste joue une voie et l'enceinte l'autre.
 *
 * Rien d'ici ne dépend de la carte : essayé sur Mac (tests/duo). */
#ifndef DUO_H
#define DUO_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    DUO_OFF = 0,        /* le poste se tait quand l'enceinte joue (d'origine) */
    DUO_BOTH = 1,       /* les deux jouent tout : le poste en mono, l'enceinte en stéréo */
    DUO_LEFT = 2,       /* stéréo : le poste joue la voie gauche, l'enceinte la droite */
    DUO_RIGHT = 3,      /* stéréo : le poste joue la voie droite, l'enceinte la gauche */
} duo_mode_t;
#define DUO_MODES 4

#define DUO_DELAY_MAX_MS 1000u
#define DUO_DELAY_STEP_MS 5u
/* Valeur de départ, avant tout réglage : 100 ms d'avance gardées par la radio pour la conversion, 90 ms
 * chez le module, un paquet de 20 ms, et l'enceinte elle-même, 100 à 250 ms selon le modèle */
#define DUO_DELAY_DEFAULT_MS 350u

/* Réglage gardé (settings_t.spk_delay) et millisecondes. 0 gardé : jamais réglé, valeur d'origine ;
 * sinon (n - 1) pas de 5 ms. */
uint16_t duo_delay_ms(uint8_t stored);
uint8_t duo_delay_store(uint16_t ms);

typedef struct {
    int16_t *ring;                  /* `cap` trames stéréo */
    uint32_t cap;                   /* puissance de 2 */
    uint32_t wr;                    /* trames écrites */
    uint32_t delay;                 /* retard en cours, en trames */
    uint8_t local, remote;          /* voie en cours : 0 les deux, 1 la gauche seule, 2 la droite seule */
    volatile uint32_t want_delay;   /* demandés par duo_set() : pris au bloc suivant, par un fondu */
    volatile uint8_t want_mode;
} duo_t;

/* `cap` : puissance de 2, plus grande que le plus long retard et le plus long bloc réunis */
void duo_init(duo_t *d, int16_t *ring, uint32_t cap);
/* Depuis une tâche. Le retard est en trames ; il est borné à ce que l'anneau peut tenir. */
void duo_set(duo_t *d, uint32_t delay_frames, duo_mode_t mode);
/* Oublie le son gardé (la sortie audio change de fréquence : il ne se rejouerait pas à la bonne
 * hauteur). À appeler sortie arrêtée. Le réglage reste. */
void duo_flush(duo_t *d);
/* Bloc destiné au haut-parleur du poste, traité sur place : retardé, et réduit à sa voie en stéréo.
 * À appeler pour chaque bloc joué, même sans retard : l'anneau garde ainsi ce qui précède. */
void duo_local(duo_t *d, int16_t *pcm, uint32_t n);
/* Bloc destiné à l'enceinte, traité sur place : réduit à l'autre voie en stéréo */
void duo_remote(duo_t *d, int16_t *pcm, uint32_t n);

#endif
