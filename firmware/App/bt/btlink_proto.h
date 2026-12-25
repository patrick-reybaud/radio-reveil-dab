/* Liaison radio-réveil ↔ modem Bluetooth : format des paquets.
 *
 * Fichier commun aux deux micrologiciels : le STM32 (maître SPI, firmware/App/bt) et
 * l'ESP32 (esclave SPI, esp32/main). Voir docs/BLUETOOTH_ESP32.md, §5.
 *
 * Chaque échange transporte un paquet de taille fixe dans chaque sens :
 *
 *   octets 0..15      en-tête (bl_header_t)
 *   octets 16..975    son PCM, jusqu'à 240 trames stéréo de 16 bits (gauche, droite)
 *   octets 976..1023  un message texte (commande ou événement), msg_len octets
 *
 * Les deux processeurs sont petit-boutistes : l'en-tête est lu tel quel.
 */
#ifndef BTLINK_PROTO_H
#define BTLINK_PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BL_PACKET_SIZE 1024   /* multiple de 4 octets, exigé par le DMA de l'ESP32 */
#define BL_HEADER_SIZE 16
#define BL_PCM_OFFSET BL_HEADER_SIZE
#define BL_PCM_MAX_FRAMES 240 /* 5 ms à 48 kHz */
#define BL_PCM_BYTES (BL_PCM_MAX_FRAMES * 4)
#define BL_MSG_OFFSET (BL_PCM_OFFSET + BL_PCM_BYTES)
#define BL_MSG_MAX (BL_PACKET_SIZE - BL_MSG_OFFSET) /* 48 */

#define BL_MAGIC 0x4C42 /* « BL » */

/* Fréquence d'échantillonnage du son du paquet */
enum { BL_RATE_NONE = 0, BL_RATE_44100 = 1, BL_RATE_48000 = 2 };

/* Drapeaux */
#define BL_FLAG_TEST 0x01 /* la zone PCM porte un motif d'essai : le pair répond de même */
#define BL_FLAG_FILE 0x02 /* transfert de fichier (mise à jour de la radio), voir plus bas */
#define BL_FLAG_SPK 0x04  /* modem → radio : le modem envoie le son de la radio à une enceinte ;
                           * `space` est la place libre chez lui pour ce son (trames à 44,1 kHz),
                           * dans un tampon de BL_SPK_RING_FRAMES. Le reste du paquet est inchangé :
                           * le son du téléphone y circule en même temps (zone PCM, `fill`).
                           * Radio → modem : la zone PCM porte le son pour l'enceinte. */

#define BL_FLAG_DATA 0x08 /* canaux de données (replay : listes et MP3), voir plus bas */
#define BL_FLAG_LOG 0x10  /* journal : traces du modem pour la radio, journal de la radio pour la page du
                           * modem. La zone PCM porte un bl_log_t puis des octets (`frames` = 0) :
                           * btlink_flux.h. Un pair qui ne connaît pas ce drapeau ignore le paquet. */

#define BL_SPK_RING_FRAMES 8192u /* tampon du modem pour le son de l'enceinte (186 ms) */

typedef struct __attribute__((packed)) {
    uint16_t magic;  /* BL_MAGIC */
    uint8_t seq;     /* numéro du paquet émis */
    uint8_t ack;     /* numéro du dernier paquet reçu sans erreur */
    uint8_t frames;  /* trames PCM stéréo dans ce paquet, 0..240 */
    uint8_t msg_len; /* octets de message, 0..48 */
    uint8_t rate;    /* BL_RATE_* */
    uint8_t flags;   /* BL_FLAG_* */
    uint16_t fill;   /* son en attente chez l'émetteur, en trames */
    uint16_t space;  /* place libre chez l'émetteur pour le son qu'il reçoit, en trames */
    uint16_t rx_bad; /* paquets reçus en erreur par l'émetteur, compteur modulo 65536 */
    uint16_t crc;    /* CRC-16/CCITT du paquet entier, ce champ à zéro */
} bl_header_t;

_Static_assert(sizeof(bl_header_t) == BL_HEADER_SIZE, "en-tête de 16 octets");

/* CRC-16/CCITT-FALSE (polynôme 0x1021, valeur initiale 0xFFFF), par demi-octets */
static inline uint16_t bl_crc16(const uint8_t *p, size_t n)
{
    static const uint16_t t[16] = {0x0000, 0x1021, 0x2042, 0x3063, 0x4084, 0x50A5, 0x60C6, 0x70E7,
                                   0x8108, 0x9129, 0xA14A, 0xB16B, 0xC18C, 0xD1AD, 0xE1CE, 0xF1EF};
    uint16_t c = 0xFFFF;
    while (n--) {
        uint8_t b = *p++;
        c = (uint16_t)((c << 4) ^ t[(c >> 12) ^ (b >> 4)]);
        c = (uint16_t)((c << 4) ^ t[(c >> 12) ^ (b & 0x0F)]);
    }
    return c;
}

/* Calcule et inscrit le CRC d'un paquet prêt à partir */
static inline void bl_seal(uint8_t *pkt)
{
    bl_header_t *h = (bl_header_t *)pkt;
    h->magic = BL_MAGIC;
    h->crc = 0;
    h->crc = bl_crc16(pkt, BL_PACKET_SIZE);
}

/* Vérifie un paquet reçu. Le paquet est modifié (champ crc remis à zéro). */
static inline bool bl_check(uint8_t *pkt)
{
    bl_header_t *h = (bl_header_t *)pkt;
    if (h->magic != BL_MAGIC || h->frames > BL_PCM_MAX_FRAMES || h->msg_len > BL_MSG_MAX)
        return false;
    uint16_t crc = h->crc;
    h->crc = 0;
    return bl_crc16(pkt, BL_PACKET_SIZE) == crc;
}

/* Transfert de fichier, de l'ESP32 vers la radio (BL_FLAG_FILE dans les deux sens).
 *
 *   ESP32 → radio : la zone PCM porte `frames` mots de 4 octets du fichier, pris à la position
 *                   bl_get_offset() ;
 *   radio → ESP32 : bl_get_offset() est la position du prochain octet attendu.
 *
 * La radio n'accepte un paquet que s'il commence exactement là où elle en est ; l'ESP32 renvoie
 * donc de lui-même ce qui s'est perdu. Le transfert est encadré par des messages texte :
 * « FILE BEGIN <taille> », « FILE GO », « FILE END <crc32 en hexadécimal> », « FILE OK »,
 * « FILE ERR <cause> ». La position occupe les champs fill (poids faible) et space. */
static inline void bl_set_offset(bl_header_t *h, uint32_t off)
{
    h->fill = (uint16_t)off;
    h->space = (uint16_t)(off >> 16);
}

static inline uint32_t bl_get_offset(const bl_header_t *h)
{
    return h->fill | ((uint32_t)h->space << 16);
}

/* Canaux de données, de l'ESP32 vers la radio (BL_FLAG_DATA dans les deux sens).
 *
 * Deux flux d'octets sans perte, indépendants : le MP3 d'une émission et le texte des listes. Ils
 * cohabitent avec le son de l'enceinte, qui occupe la zone PCM dans l'autre sens :
 *
 *   ESP32 → radio : la zone PCM porte un bl_data_t, puis `len` octets du flux (`frames` = 0) ;
 *   radio → ESP32 : les champs fill et space portent bl_grant() : « pour ce canal et ce flux, envoie
 *                   un paquet ; j'attends l'octet numéro n ». Sans cette demande, rien ne part : la
 *                   radio règle ainsi le débit.
 *
 * `stream` réunit le canal (bit 7) et le numéro du flux (1 à 127), que la radio change à chaque
 * demande : un paquet de l'ancien flux encore en route est reconnu et ignoré. */
enum { BL_CH_AUDIO = 0, BL_CH_LIST = 1, BL_CH_COUNT = 2 };
#define BL_DATA_EOF 0x01          /* dernier morceau du flux */

typedef struct __attribute__((packed)) {
    uint8_t stream;
    uint8_t flags;
    uint16_t len;
    uint32_t offset;              /* position du premier octet dans le flux */
} bl_data_t;

#define BL_DATA_MAX (BL_PCM_BYTES - (int)sizeof(bl_data_t)) /* 952 */

static inline uint8_t bl_stream(int ch, uint8_t gen)
{
    return (uint8_t)(ch << 7 | (gen & 0x7F));
}

/* Position sur 24 bits : le modem la complète, il sait à peu près où en est la radio */
static inline uint32_t bl_grant(uint8_t stream, uint32_t offset)
{
    return (uint32_t)stream << 24 | (offset & 0xFFFFFFu);
}

/* CRC-32 usuel (IEEE 802.3, celui de zlib), par demi-octets. Partir de crc = 0. */
static inline uint32_t bl_crc32(uint32_t crc, const uint8_t *p, size_t n)
{
    static const uint32_t t[16] = {0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4,
                                   0x4DB26158, 0x5005713C, 0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C,
                                   0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C};
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        crc = (crc >> 4) ^ t[crc & 0x0F];
        crc = (crc >> 4) ^ t[crc & 0x0F];
    }
    return ~crc;
}

/* Motif d'essai : remplit la zone PCM d'une suite pseudo-aléatoire qui dépend du numéro de paquet */
static inline void bl_test_pattern(uint8_t *pkt, uint8_t seq)
{
    uint32_t x = ((uint32_t)seq + 1u) * 2654435761u;
    uint8_t *p = pkt + BL_PCM_OFFSET;
    for (int i = 0; i < BL_PCM_BYTES; i += 4) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        p[i] = (uint8_t)x;
        p[i + 1] = (uint8_t)(x >> 8);
        p[i + 2] = (uint8_t)(x >> 16);
        p[i + 3] = (uint8_t)(x >> 24);
    }
}

#endif
