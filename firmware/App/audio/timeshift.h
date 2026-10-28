/* Écoute différée : file circulaire d'AU DAB+ compressées (avec leur PAD) en SDRAM.
 * Un écrivain (tâche radio) et un lecteur (tâche audio). Quand la file est pleine, les AU les
 * plus anciennes sont écrasées ; si le lecteur était dessus, il avance avec elles. */
#ifndef TIMESHIFT_H
#define TIMESHIFT_H

#include <stdbool.h>
#include <stdint.h>

#define TS_AU_MAX 1024

typedef struct {
    uint8_t fmt;        /* format compact (dac, sbr, ps, stereo), cf. radio.c */
    uint16_t len;
} ts_au_info_t;

void ts_init(void);
/* Vide la file (changement de station) */
void ts_reset(void);
void ts_write(const uint8_t *au, uint16_t len, uint8_t fmt);
/* Lit l'AU suivante. Retourne sa longueur, 0 si le lecteur a rattrapé l'écrivain. */
uint16_t ts_read(uint8_t *au, uint8_t *fmt);

/* Position du lecteur, en AU de retard sur l'écrivain */
uint32_t ts_delay_aus(void);
/* AU disponibles en arrière depuis le direct */
uint32_t ts_buffered_aus(void);
/* Place le lecteur à `aus` AU du direct (borné). */
void ts_seek_back(uint32_t aus);

#endif
