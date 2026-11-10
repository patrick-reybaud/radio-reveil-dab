/* Superframes DAB+ (ETSI TS 102 563) → access units HE-AAC. Port de dab_test/dabplus.py.
 *
 * Une superframe = 5 CIF de 24 ms = 120 * s octets (s = débit / 8), protégée par
 * s mots RS(120,110) entrelacés. Elle contient 2, 3, 4 ou 6 access units (AU),
 * chacune terminée par un CRC-16.
 */
#ifndef DAB_SUPERFRAME_H
#define DAB_SUPERFRAME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifndef DAB_SF_MAX_BITRATE
#define DAB_SF_MAX_BITRATE 192      /* kbit/s */
#endif
#define DAB_SF_MAX_LEN (120 * (DAB_SF_MAX_BITRATE / 8))

typedef struct {
    uint8_t dac;            /* 1 = 48 kHz, 0 = 32 kHz (fréquence de sortie) */
    uint8_t sbr;            /* HE-AAC (SBR) */
    uint8_t ps;             /* HE-AAC v2 (stéréo paramétrique) */
    uint8_t stereo;         /* cœur AAC stéréo */
    uint8_t channels;       /* canaux du cœur AAC : 1 ou 2 */
    uint8_t num_aus;        /* AU par superframe (2, 3, 4 ou 6) */
    uint8_t core_index;     /* index de fréquence MPEG-4 du cœur AAC (ADTS) */
    uint8_t out_index;      /* index de fréquence de sortie (après SBR) */
    uint32_t core_rate;     /* Hz */
    uint32_t out_rate;      /* Hz */
} dab_sf_format_t;

typedef struct {
    uint32_t superframes;
    uint32_t rs_fixed;      /* octets corrigés par Reed-Solomon */
    uint32_t rs_failed;     /* mots RS non corrigeables */
    uint32_t au_ok;
    uint32_t au_bad;
    uint32_t sync_lost;
    char format[32];        /* "HE-AAC 48 kHz stéréo" (UTF-8), vide avant la 1re superframe */
} dab_sf_stats_t;

/* Appelée pour chaque AU au CRC valide : au = données AAC brutes sans le CRC
 * (raw_data_block, commence par l'élément DSE du PAD s'il y en a un). */
typedef void (*dab_sf_au_cb)(void *ctx, const uint8_t *au, size_t len, const dab_sf_format_t *fmt);

typedef struct {
    uint16_t s;             /* débit / 8 */
    uint16_t sf_len;        /* 120 * s */
    bool synced;
    size_t len;             /* octets en attente dans buf */
    dab_sf_stats_t stats;
    dab_sf_format_t fmt;    /* format de la dernière superframe */
    dab_sf_au_cb cb;
    void *ctx;
    uint8_t buf[2 * DAB_SF_MAX_LEN];
} dab_sf_t;

/* bitrate : débit du sous-canal en kbit/s (multiple de 8, <= DAB_SF_MAX_BITRATE).
 * Retourne false si le débit n'est pas pris en charge. */
bool dab_sf_init(dab_sf_t *sf, uint16_t bitrate, dab_sf_au_cb cb, void *ctx);

/* Ajoute des octets MSC (taille quelconque, typiquement un CIF = débit * 3 octets). */
void dab_sf_feed(dab_sf_t *sf, const uint8_t *data, size_t len);

/* En-tête ADTS de 7 octets (profil AAC LC, SBR/PS implicites), comme dabplus.py.
 * Suffisant pour un lecteur PC (ffplay) ; pour FAAD2, préférer dab_sf_asc(). */
void dab_sf_adts_header(const dab_sf_format_t *fmt, size_t payload_len, uint8_t out[7]);

/* AudioSpecificConfig MPEG-4 (ISO 14496-3 §1.6.2.1) pour NeAACDecInit2() de FAAD2.
 * Signalisation hiérarchique explicite : AOT 5 (SBR) ou 29 (PS), fréquence de sortie,
 * puis AOT 2 ; GASpecificConfig avec frameLengthFlag = 1 (trames de 960 échantillons,
 * propres au DAB+). Retourne la longueur (2 ou 4 octets). */
size_t dab_sf_asc(const dab_sf_format_t *fmt, uint8_t out[4]);

#endif
