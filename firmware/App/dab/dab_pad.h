/* PAD DAB+ : DLS (texte), DL Plus (artiste, titre) et diaporama MOT
 * (ETSI EN 300 401 §7.4, TS 102 563 §5.4, TS 102 980, EN 301 234, TS 101 499). */
#ifndef DAB_PAD_H
#define DAB_PAD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifndef DAB_PAD_DG_MAX
#define DAB_PAD_DG_MAX 16384        /* data group MOT (longueur DGLI sur 14 bits) */
#endif
#ifndef DAB_MOT_BODY_MAX
#define DAB_MOT_BODY_MAX 65536      /* image du diaporama */
#endif
#ifndef DAB_MOT_HEADER_MAX
#define DAB_MOT_HEADER_MAX 1024
#endif
#ifndef DAB_MOT_MAX_SEGMENTS
#define DAB_MOT_MAX_SEGMENTS 2048
#endif
#define DAB_DLS_RAW_MAX 128         /* 8 segments de 16 caractères */
#define DAB_DLS_TEXT_MAX (DAB_DLS_RAW_MAX * 3 + 1)
#define DAB_MOT_NAME_MAX 128

typedef enum {
    DAB_SLIDE_UNKNOWN = 0,
    DAB_SLIDE_JPEG,
    DAB_SLIDE_PNG,
} dab_slide_type_t;

typedef struct {
    /* Nouveau texte complet (UTF-8), ou changement d'artiste / titre (DL Plus).
     * artist et title sont vides si absents ou si aucun morceau n'est en cours. */
    void (*on_dls)(void *ctx, const char *text, const char *artist, const char *title);
    /* Nouvelle image complète ; data n'est valide que pendant l'appel. */
    void (*on_slide)(void *ctx, dab_slide_type_t type, const uint8_t *data, size_t len,
                     const char *name);
    void *ctx;
} dab_pad_callbacks_t;

typedef struct {
    bool active;
    uint16_t tid;
    uint16_t seg_size;              /* taille des segments sauf le dernier, 0 = inconnue */
    int16_t last_seg;               /* -1 = dernier segment pas encore reçu */
    uint16_t last_len;
    uint32_t total;                 /* taille de l'objet une fois complet, 0 sinon */
    uint8_t got[DAB_MOT_MAX_SEGMENTS / 8];
} dab_mot_asm_t;

typedef struct {
    uint8_t type, start, len;
} dab_dlplus_tag_t;

typedef struct {
    dab_pad_callbacks_t cb;

    /* X-PAD */
    int8_t last_app;                /* type d'application du dernier sous-champ, -1 = aucun */
    uint8_t xpad[512];

    /* Indicateur de longueur de data group (DGLI) */
    uint8_t dgli[4];
    uint8_t dgli_len;
    uint16_t mot_next_len;          /* longueur annoncée du prochain data group MOT, 0 = aucune */

    /* Data group DLS en cours */
    uint8_t dls_dg[2 + 16 + 2];
    uint8_t dls_dg_len, dls_dg_need;
    bool dls_dg_active;

    /* Segments du label en cours de réception */
    int8_t seg_toggle;              /* -1 = aucun */
    uint8_t seg_charset;
    uint8_t seg_data[8][16];
    uint8_t seg_len[8];
    uint8_t seg_mask;
    int8_t seg_last;

    /* Label complet */
    bool label_valid;
    uint8_t label_toggle, label_charset, label_len;
    uint8_t label_raw[DAB_DLS_RAW_MAX];

    /* DL Plus */
    bool dlp_valid, dlp_running;
    uint8_t dlp_toggle, dlp_ntags;
    dab_dlplus_tag_t dlp_tags[4];

    char text[DAB_DLS_TEXT_MAX];
    char artist[DAB_DLS_TEXT_MAX];
    char title[DAB_DLS_TEXT_MAX];

    /* MOT */
    uint8_t mot_dg[DAB_PAD_DG_MAX];
    uint16_t mot_dg_len, mot_dg_need;
    bool mot_dg_active;

    dab_mot_asm_t hdr_asm, body_asm;
    uint8_t hdr_buf[DAB_MOT_HEADER_MAX];
    uint8_t body[DAB_MOT_BODY_MAX];
    bool hdr_valid;
    uint16_t hdr_tid;
    uint32_t body_size;
    uint8_t content_type;
    uint16_t content_subtype;
    char name[DAB_MOT_NAME_MAX];
    int32_t delivered_tid;          /* dernière image signalée, -1 = aucune */

    /* Statistiques */
    uint32_t dg_crc_bad;
    uint32_t dls_count;
    uint32_t slide_count;
} dab_pad_t;

/* Initialise (tous les tampons sont dans la structure : ~85 Kio avec les tailles par défaut). */
void dab_pad_init(dab_pad_t *pad, const dab_pad_callbacks_t *cb);
/* Oublie tout l'état (changement de station), garde les callbacks. */
void dab_pad_reset(dab_pad_t *pad);

/* AU DAB+ sans CRC : extrait le PAD de l'élément DSE de tête, s'il y en a un. */
void dab_pad_feed_au(dab_pad_t *pad, const uint8_t *au, size_t len);

/* PAD brut : X-PAD (octets dans l'ordre inversé, comme en DAB) puis les 2 octets du F-PAD. */
void dab_pad_feed(dab_pad_t *pad, const uint8_t *data, size_t len);

#endif
