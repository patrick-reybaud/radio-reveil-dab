/* Son de la radio vers une enceinte Bluetooth.
 *
 * La sortie audio (audio_out.c) recopie ce qu'elle joue, à 48 kHz, volume et sons superposés
 * compris ; la tâche de liaison le convertit à 44,1 kHz (la fréquence que la pile Bluetooth de
 * l'ESP32 attend) et le met dans ses paquets. Le rapport de conversion s'ajuste finement pour
 * suivre l'horloge de l'ESP32, qui consomme le son à son propre rythme.
 */
#ifndef BTSPK_H
#define BTSPK_H

#include <stdbool.h>
#include <stdint.h>

/* Démarre ou arrête la recopie (enceinte connectée ou non) */
void btspk_enable(bool on);

/* Tâche de liaison : produit au plus `max` trames stéréo à 44,1 kHz dans `dst` ; retourne leur
 * nombre (moins si la radio n'a pas encore joué assez de son) */
uint32_t btspk_produce(int16_t *dst, uint32_t max);

typedef struct {
    bool on;
    uint32_t level;       /* trames à 48 kHz en attente de conversion */
    int32_t ppm;          /* correction du rapport de conversion */
    uint32_t out_frames;  /* trames envoyées */
    uint32_t in_frames;   /* trames recopiées depuis la sortie audio (compteur libre) */
    uint32_t overruns;    /* trames à 48 kHz perdues, tampon plein */
} btspk_stats_t;
void btspk_stats(btspk_stats_t *st);

#endif
