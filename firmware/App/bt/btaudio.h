/* Son reçu du téléphone par le modem Bluetooth (A2DP).
 *
 * La tâche de liaison (btlink) dépose le PCM de chaque paquet ; il est ramené à 48 kHz et mis
 * dans un tampon. La tâche audio de la radio (radio.c), seule à écrire dans la sortie audio,
 * vient y puiser dès que le flux est établi : la source passe alors de la radio au Bluetooth,
 * et y revient une seconde après la fin du flux. L'horloge du codec suit celle du téléphone par
 * le mécanisme qui suit déjà celle du DAB (audio_out_regulate).
 */
#ifndef BTAUDIO_H
#define BTAUDIO_H

#include <stdbool.h>
#include <stdint.h>

void btaudio_init(void);

/* Tâche de liaison : dépose `frames` trames stéréo 16 bits à `rate` Hz (44 100 ou 48 000) */
void btaudio_feed(const int16_t *pcm, uint32_t frames, uint32_t rate);

/* Tâche de liaison : son en attente chez le modem, en trames (diagnostic) */
void btaudio_peer_fill(uint32_t frames);

/* Le téléphone annonce (AVRCP) qu'il est en pause ou qu'il reprend. En pause, ce qu'il envoie
 * encore (certains envoient du silence) est ignoré et la radio reprend. */
void btaudio_phone_paused(bool paused);

/* Tâche audio : le flux Bluetooth est-il la source à jouer ? */
bool btaudio_active(void);
/* Tâche audio : verse le son en attente dans la sortie et règle la dérive d'horloge */
void btaudio_pump(void);

typedef struct {
    bool active;
    uint32_t rate;        /* fréquence du flux reçu */
    uint32_t in_frames;   /* trames reçues du modem */
    uint32_t level;       /* trames en attente dans le tampon (48 kHz) */
    uint32_t dropped;     /* trames jetées, tampon plein */
    uint32_t underruns;   /* coupures : tampon vide alors que le flux continue */
    uint32_t min_level;   /* plus bas niveau du tampon (sortie comprise) depuis le début du flux */
    uint32_t max_gap_ms;  /* plus long intervalle entre deux arrivées de son, depuis le début du flux */
    uint32_t peer_max;    /* plus haut niveau du tampon du modem, depuis le début du flux */
    uint32_t target_ms;   /* retard visé en ce moment : il s'allonge à chaque coupure (btaudio.c) */
    uint32_t trimmed;     /* trames sautées pour y revenir après une rafale */
} btaudio_stats_t;
void btaudio_stats(btaudio_stats_t *st);

#endif
