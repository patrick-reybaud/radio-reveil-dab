/* Fichier M4A (MP4 portant une piste AAC) lu à distance, pour le replay.
 *
 * Radio France ne publie la plupart de ses émissions qu'ainsi. La radio, elle, attend un flux
 * d'octets où elle peut se resynchroniser : le modem lui envoie donc chaque trame AAC précédée de
 * l'en-tête ADTS de sept octets que le conteneur MP4 n'a pas, et que son décodeur (FAAD2, celui du
 * DAB+) sait lire.
 *
 * Le conteneur range toutes les trames dans une boîte (`mdat`) et leur table dans une autre
 * (`moov`) : taille de chaque trame, et place dans le fichier de chaque groupe de trames. Le modem
 * télécharge le `moov` en entier (quelques centaines de kilo-octets par heure d'émission), en tire
 * ces tables, puis demande les trames par plages d'octets, d'où que l'écoute commence.
 *
 * Code portable, essayé sur le poste : tests/replay (test_m4a).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define M4A_FRAME_MAX 8184u         /* une trame ADTS ne dépasse pas 8191 octets, en-tête compris */
#define M4A_ADTS_HEADER 7

typedef struct {
    uint32_t first;                 /* première trame du groupe */
    uint32_t offset;                /* sa place dans le fichier */
} m4a_chunk_t;

typedef struct {
    uint32_t frames;                /* nombre de trames AAC */
    uint32_t timescale;             /* unités de temps par seconde */
    uint32_t delta;                 /* durée d'une trame dans ces unités (1024 échantillons) */
    uint32_t rate;                  /* fréquence d'échantillonnage, Hz */
    uint8_t freq_index, channels;   /* pour l'en-tête ADTS */
    uint32_t audio_bytes;           /* somme des trames, sans en-tête */
    uint16_t *sizes;                /* taille de chaque trame : début du tampon donné à m4a_parse */
    m4a_chunk_t *chunks;            /* groupes de trames qui se suivent dans le fichier */
    uint32_t n_chunks;
} m4a_t;

/* En-tête d'une boîte de premier niveau, d'après ses 16 premiers octets. `*size` : taille totale de
 * la boîte, 0 si elle va jusqu'à la fin du fichier. false si ce n'est pas un en-tête plausible. */
bool m4a_box(const uint8_t h[16], uint64_t *size, uint32_t *type);
#define M4A_TYPE(a, b, c, d) ((uint32_t)(a) << 24 | (uint32_t)(b) << 16 | (uint32_t)(c) << 8 | (uint32_t)(d))

/* Lit la boîte `moov` entière (en-tête compris), `len` octets dans `moov`. Retourne NULL si tout va
 * bien, sinon la raison. Le tampon est réutilisé : à la sortie, ses `2 × frames` premiers octets
 * sont la table `sizes` (le reste peut être rendu au système). `chunks` est obtenu par `alloc`, à
 * libérer par l'appelant. Seul l'AAC LC est accepté, d'au plus `file_size` octets (0 : inconnue). */
const char *m4a_parse(uint8_t *moov, uint32_t len, uint64_t file_size, m4a_t *m, void *(*alloc)(size_t));

/* Place d'une trame dans le fichier */
uint32_t m4a_offset(const m4a_t *m, uint32_t frame);
/* La trame suit-elle la précédente dans le fichier, sans rien entre elles ? */
bool m4a_contiguous(const m4a_t *m, uint32_t frame);
/* Première trame à envoyer pour commencer l'écoute à cette seconde */
uint32_t m4a_frame_at(const m4a_t *m, uint32_t second);
/* Durée, en secondes */
uint32_t m4a_duration(const m4a_t *m);
/* Flux envoyé à la radio (trames et leurs en-têtes) : taille totale, et octets par seconde en moyenne */
uint32_t m4a_stream_bytes(const m4a_t *m);
uint32_t m4a_stream_rate(const m4a_t *m);
/* Octets du flux qui précèdent cette trame */
uint32_t m4a_stream_pos(const m4a_t *m, uint32_t frame);

/* En-tête ADTS d'une trame de `size` octets */
void m4a_adts(const m4a_t *m, uint32_t size, uint8_t h[M4A_ADTS_HEADER]);
