/* Tampon du son qui traverse le modem, 16 bits stéréo. Un seul écrivain, un seul lecteur :
 * pas de verrou.
 *
 *   récepteur : la pile Bluetooth y dépose le son du téléphone, la liaison le reprend pour la
 *               radio, 240 trames au plus par paquet ;
 *   émetteur  : la liaison y dépose le son de la radio, la pile le reprend pour l'enceinte.
 */
#pragma once

#include <stdint.h>

void audio_init(void);

/* Fréquence d'échantillonnage du flux en cours, annoncée par le téléphone */
void audio_set_rate(uint32_t hz);
uint8_t audio_rate_code(void);   /* BL_RATE_* */

/* Pile Bluetooth : dépose `bytes` octets de PCM. Ce qui ne tient pas est jeté et compté. */
void audio_write(const uint8_t *pcm, uint32_t bytes);

/* Tâche de liaison : copie au plus `max_frames` trames dans `dst`, retourne leur nombre */
uint32_t audio_read(uint8_t *dst, uint32_t max_frames);
uint32_t audio_level(void);
uint32_t audio_room(void);   /* place libre, en trames */

typedef struct {
    uint32_t rate, in_frames, dropped, level;
} audio_stats_t;
void audio_stats(audio_stats_t *st);
