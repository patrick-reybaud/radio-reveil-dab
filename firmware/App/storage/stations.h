/* Base des stations (résultat du scan), persistante. Partagée carte / simulateur. */
#ifndef STATIONS_H
#define STATIONS_H

#include <stdbool.h>
#include <stdint.h>

#define STATIONS_MAX 160

typedef struct {
    uint16_t sid;
    uint16_t eid;
    uint32_t khz;
    uint8_t subch;
    uint8_t ascty;          /* 63 = DAB+, 0 = DAB (MP2, non pris en charge) */
    uint16_t bitrate;       /* kbit/s */
    uint8_t pty;
    uint8_t signal;         /* qualité au moment du scan, 0..100 */
    char label[49];         /* UTF-8 : 16 caractères EBU Latin peuvent faire 48 octets */
    char short_label[25];
    char ensemble[49];
} station_t;

void stations_init(void);                       /* charge depuis le stockage */
int stations_count(void);
const station_t *stations_get(int index);       /* trié par nom */
const station_t *stations_find(uint16_t sid);
/* Remplace toutes les stations du multiplex eid par la liste donnée (fusion de scan). */
void stations_merge_ensemble(uint16_t eid, const station_t *list, int n);
void stations_clear(void);
void stations_save(void);
/* Nom du canal (ex. "8C") d'une fréquence en kHz, ou "?" */
const char *dab_channel_name(uint32_t khz);

#endif
