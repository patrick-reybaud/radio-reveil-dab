/* Tampons du son qui traverse le modem, 16 bits stéréo (4 octets par trame). Chacun a un seul
 * écrivain et un seul lecteur : pas de verrou.
 *
 *   audio_phone : la pile Bluetooth y dépose le son du téléphone ; la liaison le reprend pour
 *                 la radio, 240 trames au plus par paquet ;
 *   audio_spk   : la liaison y dépose le son de la radio (44,1 kHz) ; la pile le reprend pour
 *                 l'enceinte. Sa taille est BL_SPK_RING_FRAMES : la radio en déduit ce qui
 *                 attend chez nous.
 */
#pragma once

#include <stdint.h>

typedef struct audio_ring audio_ring_t;
extern audio_ring_t *const audio_phone, *const audio_spk;

void audio_init(void);

/* Fréquence d'échantillonnage du son du téléphone, annoncée par lui */
void audio_set_rate(uint32_t hz);
uint32_t audio_rate(void);
uint8_t audio_rate_code(void);   /* BL_RATE_* */

/* Écrivain : dépose `bytes` octets de PCM. Ce qui ne tient pas est jeté et compté. */
void audio_write(audio_ring_t *r, const uint8_t *pcm, uint32_t bytes);

/* Lecteur : copie au plus `max_frames` trames dans `dst`, retourne leur nombre */
uint32_t audio_read(audio_ring_t *r, uint8_t *dst, uint32_t max_frames);
/* Lecteur : jette tout ce qui attend */
void audio_flush(audio_ring_t *r);

uint32_t audio_level(const audio_ring_t *r);   /* trames en attente */
uint32_t audio_room(const audio_ring_t *r);    /* place libre, en trames */

typedef struct {
    uint32_t in_frames, dropped, level;
} audio_stats_t;
void audio_stats(const audio_ring_t *r, audio_stats_t *st);
