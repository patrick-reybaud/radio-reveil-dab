#include "sons.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "FreeRTOS.h"
#include "btlink.h"
#include "btlink_proto.h"
#include "extflash.h"
#include "log.h"
#include "platform.h"
#include "task.h"

#define MINIMP3_ONLY_MP3
#define MINIMP3_NO_SIMD
#include "minimp3.h"            /* déclarations seules : le décodeur est compilé avec replay/rpplayer.c */

_Static_assert(sizeof(mp3dec_t) <= sizeof(((son_player_t *)0)->dec), "son_player_t.dec trop petit pour mp3dec_t");

#define DIR_ADDR 0x00F00000u
#define DATA_ADDR 0x01000000u
#define BLOCK 0x20000u              /* bloc d'effacement de 128 Kio (2 × 64 Kio en mode double) */
#define MAGIC 0x314E4F53u           /* « SON1 » */
#define STALL_MS 20000u             /* réception abandonnée après ce temps sans données */
#define SCAN_MAX (256u * 1024u)     /* le son doit commencer dans cet espace */
#define MUTE_MAX (512u * 1024u)     /* autant d'octets sans en tirer un son : le fichier ne se lit pas */

typedef struct {
    uint32_t magic;
    uint32_t size;
    uint32_t crc;           /* CRC-32 du contenu */
    uint32_t start;         /* premier octet de son : après une étiquette ID3v2, s'il y en a une */
    char name[32];
    uint32_t hdr_crc;       /* CRC-32 de ce qui précède */
} son_hdr_t;

_Static_assert(sizeof(son_hdr_t) == 52, "en-tête d'un son : nombre pair d'octets, écrit tel quel");
_Static_assert(SON_NAME_MAX <= sizeof(((son_hdr_t *)0)->name), "nom trop long pour l'en-tête");
_Static_assert(SON_TONE_BASE >= TONE_ALL && SON_TONE_BASE + SONS_MAX <= 255, "numéros de sonnerie");
/* « SON = n taille nom » doit tenir dans un message de la liaison */
_Static_assert(8 + 8 + SON_NAME_MAX <= BL_MSG_MAX, "ligne de liste trop longue");

/* Catalogue : écrit par la tâche de liaison (et par sons_init avant elle), lu par l'interface */
static struct {
    bool used;
    uint32_t size, start;
    char name[SON_NAME_MAX];
} cat[SONS_MAX];
static bool ready;
static volatile uint32_t generation;
static volatile uint8_t deleted;

/* Réception en cours */
static struct {
    volatile bool active;
    int slot;
    uint32_t size, got, crc, erased;
    uint32_t last_ms;
    char name[SON_NAME_MAX];    /* nom annoncé par « SON NOM », pour le prochain fichier */
} rx;
static int list_next = -1;      /* liste demandée : prochain emplacement à annoncer, -1 sinon */
/* Tampon de relecture d'un fichier reçu. Sur la carte, en SDRAM : la mémoire interne est comptée. */
#ifndef SONS_BIG
#define SONS_BIG
#endif
static uint8_t scan[16384] SONS_BIG __attribute__((aligned(32)));

#define LOCK() taskENTER_CRITICAL()
#define UNLOCK() taskEXIT_CRITICAL()

static uint32_t hdr_addr(int slot)
{
    return DIR_ADDR + (uint32_t)slot * BLOCK;
}

static uint32_t data_addr(int slot)
{
    return DATA_ADDR + (uint32_t)slot * SON_MAX_BYTES;
}

/* ---------------------------------------------------------------- catalogue */

/* Les sons sont rangés au-delà de 16 Mo, où la mise à jour n'est jamais allée. Si les adresses hautes
 * retombaient sur les basses (puces restées en adresses courtes), y écrire détruirait l'en-tête et la
 * sauvegarde du micrologiciel, qui commencent à 0 et à 2 Mo. On regarde donc, avant de s'en servir,
 * si ces deux en-têtes se relisent plus haut : si oui, pas de sons. */
static bool flash_wraps(void)
{
    static const uint32_t low[] = {0x000000u, 0x200000u}, up[] = {0x1000000u, 0x2000000u, 0x4000000u};
    uint8_t a[16], b[16];
    for (unsigned i = 0; i < 2; i++) {
        if (!extflash_read(low[i], a, sizeof a))
            return true;
        bool blank = true;
        for (unsigned k = 0; k < sizeof a; k++)
            blank = blank && a[k] == 0xFF;
        if (blank)
            continue;           /* rien à reconnaître */
        for (unsigned j = 0; j < 3; j++)
            if (!extflash_read(low[i] + up[j], b, sizeof b) || !memcmp(a, b, sizeof a))
                return true;
    }
    return false;
}

static bool hdr_valid(const son_hdr_t *h)
{
    return h->magic == MAGIC && h->size >= SON_MIN_BYTES && h->size <= SON_MAX_BYTES && h->start < h->size &&
           bl_crc32(0, (const uint8_t *)h, offsetof(son_hdr_t, hdr_crc)) == h->hdr_crc;
}

void sons_init(void)
{
    memset(cat, 0, sizeof cat);
    ready = extflash_open() && !flash_wraps();
    if (!ready) {
        LOG("sons", "flash externe inutilisable : pas de sons de l'utilisateur");
        return;
    }
    int n = 0;
    for (int i = 0; i < SONS_MAX; i++) {
        son_hdr_t h;
        if (!extflash_read(hdr_addr(i), &h, sizeof h) || !hdr_valid(&h))
            continue;
        cat[i].used = true;
        cat[i].size = h.size;
        cat[i].start = h.start;
        snprintf(cat[i].name, sizeof cat[i].name, "%.*s", SON_NAME_MAX - 1, h.name);
        n++;
    }
    LOG("sons", "%d son(s) de l'utilisateur", n);
}

bool sons_ready(void)
{
    return ready;
}

int sons_count(void)
{
    int n = 0;
    for (int i = 0; i < SONS_MAX; i++)
        n += cat[i].used;
    return n;
}

bool sons_get(int slot, son_info_t *info)
{
    if (slot < 0 || slot >= SONS_MAX)
        return false;
    LOCK();
    info->used = cat[slot].used;
    info->size = cat[slot].size;
    memcpy(info->name, cat[slot].name, sizeof info->name);
    UNLOCK();
    return info->used;
}

uint32_t sons_generation(void)
{
    return generation;
}

uint8_t sons_take_deleted(void)
{
    LOCK();
    uint8_t d = deleted;
    deleted = 0;
    UNLOCK();
    return d;
}

/* ---------------------------------------------------------------- sonneries proposées */

int ring_count(void)
{
    return TONE_COUNT + sons_count();
}

uint8_t ring_id_at(int index)
{
    if (index < TONE_COUNT)
        return (uint8_t)(index < 0 ? 0 : index);
    index -= TONE_COUNT;
    for (int i = 0; i < SONS_MAX; i++)
        if (cat[i].used && index-- == 0)
            return (uint8_t)(SON_TONE_BASE + i);
    return 0;
}

int ring_index_of(uint8_t id)
{
    if (id < TONE_COUNT)
        return id;
    int slot = id - SON_TONE_BASE, index = TONE_COUNT;
    if (id < SON_TONE_BASE || slot >= SONS_MAX || !cat[slot].used)
        return 0;
    for (int i = 0; i < slot; i++)
        index += cat[i].used;
    return index;
}

const char *ring_name(uint8_t id)
{
    int slot = id - SON_TONE_BASE;
    if (id >= SON_TONE_BASE && slot < SONS_MAX && cat[slot].used)
        return cat[slot].name;
    return tone_name(id);
}

/* ---------------------------------------------------------------- réception */

static void reply(const char *text)
{
    LOG("sons", "%s", text);
    btlink_send(text);
}

/* Longueur de la trame MP3 (couche III) dont l'en-tête est en `h`, 0 si ce n'en est pas un */
static uint32_t frame_len(const uint8_t *h, uint32_t *hz)
{
    static const uint16_t kbps_v1[16] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0};
    static const uint16_t kbps_v2[16] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0};
    static const uint16_t rates[4] = {44100, 48000, 32000, 0};
    if (h[0] != 0xFF || (h[1] & 0xE0) != 0xE0)
        return 0;
    unsigned ver = (h[1] >> 3) & 3;     /* 3 : MPEG 1, 2 : MPEG 2, 0 : MPEG 2.5 */
    unsigned layer = (h[1] >> 1) & 3;   /* 1 : couche III */
    unsigned br = h[2] >> 4, sr = (h[2] >> 2) & 3, pad = (h[2] >> 1) & 1;
    if (ver == 1 || layer != 1 || br == 0 || br == 15 || sr == 3)
        return 0;
    uint32_t rate = (uint32_t)rates[sr] >> (ver == 3 ? 0 : ver == 2 ? 1 : 2);
    *hz = rate;
    return (ver == 3 ? 144000u : 72000u) * (ver == 3 ? kbps_v1[br] : kbps_v2[br]) / rate + pad;
}

/* Trois trames MP3 de même fréquence qui se suivent, à partir de `p` ? */
static bool three_frames(const uint8_t *p, uint32_t n)
{
    uint32_t hz0 = 0, at = 0;
    for (int k = 0; k < 3; k++) {
        uint32_t hz = 0, len = at + 4 <= n ? frame_len(p + at, &hz) : 0;
        if (!len || (k && hz != hz0))
            return false;
        hz0 = hz;
        at += len;
    }
    return true;
}

/* Cherche le début du son dans le fichier reçu : après l'étiquette ID3v2 s'il y en a une, la
 * première suite de trois trames MP3. Retourne false s'il n'y en a pas : ce n'est pas un MP3. */
static bool find_start(int slot, uint32_t size, uint32_t *start)
{
    uint32_t from = 0;
    if (!extflash_read(data_addr(slot), scan, 16))
        return false;
    if (!memcmp(scan, "ID3", 3) && !((scan[6] | scan[7] | scan[8] | scan[9]) & 0x80)) {
        from = 10u + ((uint32_t)scan[6] << 21 | (uint32_t)scan[7] << 14 | (uint32_t)scan[8] << 7 | scan[9]);
        if (scan[5] & 0x10)
            from += 10;         /* pied d'étiquette */
    }
    /* Fenêtres de 16 Kio qui se recouvrent de 6 Kio : trois trames en font au plus 4,4 */
    for (uint32_t base = from & ~1u; base + 8 < size && base < from + SCAN_MAX; base += sizeof scan - 6144u) {
        uint32_t n = size - base < sizeof scan ? size - base : sizeof scan;
        if (!extflash_read(data_addr(slot) + base, scan, (n + 1u) & ~1u))
            return false;
        uint32_t skip = base < from ? from - base : 0;
        for (uint32_t at = skip; at + 4 <= n && at < sizeof scan - 6144u + skip; at++) {
            if (scan[at] == 0xFF && three_frames(scan + at, n - at)) {
                *start = base + at;
                return true;
            }
        }
    }
    return false;
}

static void rx_begin(uint32_t size)
{
    rx.active = false;
    if (!ready) {
        reply("FILE ERR flash externe");
        return;
    }
    if (size < SON_MIN_BYTES || size > SON_MAX_BYTES) {
        reply("FILE ERR taille");
        return;
    }
    int slot = -1;
    for (int i = SONS_MAX - 1; i >= 0; i--) {
        if (!cat[i].used)
            slot = i;
        else if (rx.name[0] && !strcmp(cat[i].name, rx.name)) {
            reply("FILE ERR nom deja pris");
            return;
        }
    }
    if (slot < 0) {
        reply("FILE ERR plein");
        return;
    }
    if (!rx.name[0])
        snprintf(rx.name, sizeof rx.name, "Son %d", slot + 1);
    rx.slot = slot;
    rx.size = size;
    rx.got = rx.crc = rx.erased = 0;
    rx.last_ms = platform_millis();
    rx.active = true;
    LOG("sons", "réception de « %s », %lu octets, emplacement %d", rx.name, (unsigned long)size, slot + 1);
    reply("FILE GO");
}

/* Relit le fichier, le vérifie, et écrit l'en-tête qui le fait exister */
static void rx_end(uint32_t crc_sent)
{
    if (!rx.active)
        return;
    rx.active = false;
    const char *err = NULL;
    uint32_t crc = 0, start = 0;
    if (rx.got != rx.size) {
        err = "FILE ERR incomplet";
    } else {
        for (uint32_t off = 0; !err && off < rx.size; off += sizeof scan) {
            uint32_t n = rx.size - off < sizeof scan ? rx.size - off : sizeof scan;
            if (!extflash_read(data_addr(rx.slot) + off, scan, (n + 1u) & ~1u))
                err = "FILE ERR flash externe";
            crc = bl_crc32(crc, scan, n);
            if (off % (16u * sizeof scan) == 0)
                vTaskDelay(1);      /* l'interface tourne pendant ce temps */
        }
    }
    if (!err && crc != crc_sent) {
        LOG("sons", "CRC annoncé %08lx, reçu %08lx, relu %08lx", (unsigned long)crc_sent, (unsigned long)rx.crc,
            (unsigned long)crc);
        err = rx.crc == crc_sent ? "FILE ERR flash externe" : "FILE ERR crc";
    }
    if (!err && !find_start(rx.slot, rx.size, &start))
        err = "FILE ERR pas un MP3";
    if (!err) {
        son_hdr_t h = {.magic = MAGIC, .size = rx.size, .crc = crc, .start = start};
        snprintf(h.name, sizeof h.name, "%s", rx.name);
        h.hdr_crc = bl_crc32(0, (const uint8_t *)&h, offsetof(son_hdr_t, hdr_crc));
        son_hdr_t back;
        if (!extflash_erase(hdr_addr(rx.slot), EXTFLASH_ERASE_8K) || !extflash_write(hdr_addr(rx.slot), &h, sizeof h) ||
            !extflash_read(hdr_addr(rx.slot), &back, sizeof back) || memcmp(&h, &back, sizeof h))
            err = "FILE ERR flash externe";
    }
    if (!err) {
        LOCK();
        cat[rx.slot].size = rx.size;
        cat[rx.slot].start = start;
        memcpy(cat[rx.slot].name, rx.name, sizeof cat[rx.slot].name);
        cat[rx.slot].used = true;
        generation++;
        UNLOCK();
    }
    rx.name[0] = 0;
    reply(err ? err : "FILE OK");
}

static void delete_slot(int slot)
{
    char m[BL_MSG_MAX];
    bool ok = ready && slot >= 0 && slot < SONS_MAX && !(rx.active && rx.slot == slot);
    if (ok && cat[slot].used)
        ok = extflash_erase(hdr_addr(slot), EXTFLASH_ERASE_8K);
    if (ok) {
        LOCK();
        if (cat[slot].used) {
            cat[slot].used = false;
            deleted |= (uint8_t)(1u << slot);
            generation++;
        }
        UNLOCK();
    }
    snprintf(m, sizeof m, "SON DEL %s %d", ok ? "OK" : "ERR", slot);
    reply(m);
}

bool sons_message(const char *msg)
{
    if (!strncmp(msg, "FILE SON ", 9)) {
        rx_begin((uint32_t)strtoul(msg + 9, NULL, 10));
        return true;
    }
    if (!strncmp(msg, "FILE BEGIN ", 11)) {
        rx.active = false;          /* un micrologiciel arrive : il passe devant */
        return false;
    }
    if (!strncmp(msg, "FILE ", 5)) {
        /* fin ou abandon : pour nous seulement si c'est un son qui arrive */
        if (!rx.active)
            return false;
        if (!strncmp(msg, "FILE END ", 9)) {
            rx_end((uint32_t)strtoul(msg + 9, NULL, 16));
        } else {
            LOGW("sons", "réception abandonnée par le module à %lu octets", (unsigned long)rx.got);
            rx.active = false;
            rx.name[0] = 0;
        }
        return true;
    }
    if (strncmp(msg, "SON ", 4))
        return false;
    if (!strncmp(msg, "SON NOM ", 8)) {
        /* ni caractère de commande, ni espace au bout */
        size_t n = 0;
        for (const char *p = msg + 8; *p && n < sizeof rx.name - 1; p++)
            rx.name[n++] = (unsigned char)*p < 0x20 ? ' ' : *p;
        while (n && rx.name[n - 1] == ' ')
            n--;
        rx.name[n] = 0;
    } else if (!strcmp(msg, "SON ?")) {
        list_next = 0;
    } else if (!strncmp(msg, "SON DEL ", 8)) {
        delete_slot(atoi(msg + 8));
    }
    return true;
}

bool sons_rx_active(void)
{
    return rx.active;
}

uint32_t sons_rx_offset(void)
{
    return rx.got;
}

void sons_rx_data(uint32_t offset, const uint8_t *data, uint32_t n)
{
    if (!rx.active || offset != rx.got)
        return;
    if (n > rx.size - rx.got)
        n = rx.size - rx.got;       /* le dernier paquet est complété jusqu'à un multiple de 4 octets */
    if (!n)
        return;
    bool ok = true;
    /* Effacement au fil de l'eau, bloc par bloc : tout effacer d'avance arrêterait la liaison dix
     * secondes ou plus pour un grand fichier */
    while (ok && rx.erased < rx.got + n) {
        ok = extflash_erase(data_addr(rx.slot) + rx.erased, EXTFLASH_ERASE_128K);
        rx.erased += BLOCK;
    }
    if (ok && (n & 1u)) {
        /* fin de fichier de taille impaire : la flash ne s'écrit que par nombres pairs d'octets */
        uint8_t last[2] = {data[n - 1], 0xFF};
        ok = (n == 1 || extflash_write(data_addr(rx.slot) + rx.got, data, n - 1)) &&
             extflash_write(data_addr(rx.slot) + rx.got + n - 1, last, 2);
    } else if (ok) {
        ok = extflash_write(data_addr(rx.slot) + rx.got, data, n);
    }
    if (!ok) {
        rx.active = false;
        rx.name[0] = 0;
        reply("FILE ERR flash externe");
        return;
    }
    rx.crc = bl_crc32(rx.crc, data, n);
    rx.got += n;
    rx.last_ms = platform_millis();
}

void sons_poll(void)
{
    if (rx.active && platform_millis() - rx.last_ms > STALL_MS) {
        LOGW("sons", "réception abandonnée : plus rien reçu depuis %u s, à %lu octets", (unsigned)(STALL_MS / 1000u),
            (unsigned long)rx.got);
        rx.active = false;
        rx.name[0] = 0;
    }
    /* La liste part au rythme de la file d'envoi de la liaison : ce qui n'y entre pas attend */
    while (list_next >= 0) {
        char m[BL_MSG_MAX];
        if (list_next < SONS_MAX) {
            if (cat[list_next].used) {
                snprintf(m, sizeof m, "SON = %d %lu %s", list_next, (unsigned long)cat[list_next].size,
                         cat[list_next].name);
                if (!btlink_send(m))
                    return;
            }
            list_next++;
        } else {
            snprintf(m, sizeof m, "SON FIN %d %d %lu", ready ? sons_count() : 0, ready ? SONS_MAX : 0,
                     (unsigned long)SON_MAX_BYTES);
            if (!btlink_send(m))
                return;
            list_next = -1;
        }
    }
}

bool sons_rx_progress(char *name, uint32_t name_size, uint8_t *percent)
{
    if (!rx.active)
        return false;
    LOCK();
    snprintf(name, name_size, "%s", rx.name);
    *percent = rx.size ? (uint8_t)((uint64_t)rx.got * 100u / rx.size) : 0;
    UNLOCK();
    return true;
}

/* ---------------------------------------------------------------- lecture */

bool son_open(son_player_t *p, uint8_t slot, uint32_t rate_out)
{
    p->open = false;
    if (!ready || slot >= SONS_MAX || !rate_out)
        return false;
    LOCK();
    bool used = cat[slot].used;
    uint32_t size = cat[slot].size, start = cat[slot].start;
    UNLOCK();
    if (!used)
        return false;
    p->slot = slot;
    p->size = size;
    p->start = start;
    p->rate_out = rate_out;
    p->pos = start & ~1u;
    p->in_len = p->in_at = 0;
    p->skip = start & 1u;           /* lecture depuis une adresse paire : l'octet d'avant est à passer */
    p->pcm_n = p->pcm_at = p->pcm_hz = 0;
    p->conv_n = p->conv_at = 0;
    p->mute = p->starved = 0;
    p->read_errors = 0;
    memset(&p->any, 0, sizeof p->any);
    rs441_init(&p->rs);
    mp3dec_init((mp3dec_t *)p->dec);
    p->open = true;
    return true;
}

/* Complète la fenêtre du décodeur. Retourne 1, 0 si la flash est occupée (réessayer), -1 si elle ne
 * se lit pas. */
static int refill(son_player_t *p)
{
    uint32_t have = p->in_len - p->in_at;
    if (have >= SON_IN / 2 || p->pos >= p->size)
        return 1;
    memmove(p->in, p->in + p->in_at, have);
    p->in_at = 0;
    p->in_len = have;
    /* adresses et longueurs paires : deux puces en parallèle. Le dernier octet d'un fichier de
     * taille impaire est lu avec son voisin, qui n'est pas donné au décodeur. */
    uint32_t left = p->size - p->pos, n = (SON_IN - have) & ~1u;
    if (n > left)
        n = left;
    int r = extflash_read_try(data_addr(p->slot) + p->pos, p->in + have, (n + 1u) & ~1u, 20);
    if (r <= 0)
        return r ? 0 : -1;
    p->pos += n;
    p->in_len = have + n;
    if (p->skip && n) {
        p->in_at += p->skip;
        p->skip = 0;
    }
    return 1;
}

/* Reprend le fichier au début */
static void rewind_file(son_player_t *p)
{
    p->pos = p->start & ~1u;
    p->in_len = p->in_at = 0;
    p->skip = p->start & 1u;
    mp3dec_init((mp3dec_t *)p->dec);
}

/* Décode la trame suivante dans `pcm`. Retourne 1 (du son), 0 (rien encore), -1 (illisible). */
static int decode(son_player_t *p)
{
    for (int tries = 0; tries < 8; tries++) {
        int r = refill(p);
        if (r < 0)
            return ++p->read_errors >= 3 ? -1 : 0;
        if (r == 0)
            return 0;
        p->read_errors = 0;
        if (p->in_at >= p->in_len) {     /* fin du fichier : il reprend */
            if (p->mute >= p->size - p->start)
                return -1;              /* un tour complet sans un son */
            rewind_file(p);
            continue;
        }
        uint32_t avail = p->in_len - p->in_at;
        mp3dec_frame_info_t info;
        int samples = mp3dec_decode_frame((mp3dec_t *)p->dec, p->in + p->in_at, (int)avail, p->pcm, &info);
        uint32_t moved = info.frame_bytes > 0 ? (uint32_t)info.frame_bytes : avail;
        /* rien de reconnu dans une fenêtre pleine : la suite du fichier peut encore contenir une trame
         * à cheval sur la fin de la fenêtre */
        if (info.frame_bytes <= 0 && p->pos < p->size && avail > 2048u)
            moved = avail - 2048u;
        p->in_at += moved;
        if (samples > 0 && info.hz > 0 && (info.channels == 1 || info.channels == 2)) {
            if (info.channels == 1)
                for (int i = samples - 1; i >= 0; i--)
                    p->pcm[2 * i] = p->pcm[2 * i + 1] = p->pcm[i];
            p->pcm_n = (uint32_t)samples;
            p->pcm_at = 0;
            p->pcm_hz = (uint32_t)info.hz;
            p->mute = 0;
            return 1;
        }
        p->mute += moved;
        if (p->mute > MUTE_MAX)
            return -1;
    }
    return 0;
}

/* Rééchantillonnage par interpolation cubique, pour les fréquences autres que 44,1 kHz */
static uint32_t any_process(son_player_t *p, const int16_t *in, uint32_t n, int16_t *out)
{
    uint32_t o = 0;
    for (uint32_t i = 0; i < n; i++) {
        memmove(p->any.y[0], p->any.y[1], 3 * sizeof p->any.y[0]);
        p->any.y[3][0] = in[2 * i];
        p->any.y[3][1] = in[2 * i + 1];
        for (; p->any.frac < 65536u && o < SON_CONV; p->any.frac += p->any.step) {
            float t = (float)p->any.frac * (1.0f / 65536.0f);
            for (int c = 0; c < 2; c++) {
                float a = p->any.y[0][c], b = p->any.y[1][c], d = p->any.y[2][c], e = p->any.y[3][c];
                float v = b + 0.5f * t * (d - a + t * (2.0f * a - 5.0f * b + 4.0f * d - e + t * (3.0f * (b - d) + e - a)));
                out[2 * o + c] = v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : (int16_t)v;
            }
            o++;
        }
        if (p->any.frac >= 65536u)
            p->any.frac -= 65536u;
    }
    return o;
}

/* Met dans `conv` la suite du son, à la fréquence de la sortie. Retourne comme decode(). */
static int convert(son_player_t *p)
{
    if (p->pcm_at >= p->pcm_n) {
        int r = decode(p);
        if (r <= 0)
            return r;
    }
    uint32_t n = p->pcm_n - p->pcm_at;
    if (n > SON_PART)
        n = SON_PART;
    const int16_t *in = p->pcm + 2 * p->pcm_at;
    if (p->pcm_hz == p->rate_out) {
        memcpy(p->conv, in, n * 4u);
        p->conv_n = n;
    } else if (p->pcm_hz == 44100 && p->rate_out == 48000) {
        p->conv_n = rs441_process(&p->rs, in, n, p->conv);
    } else {
        if (p->any.hz != p->pcm_hz) {
            memset(&p->any, 0, sizeof p->any);
            p->any.hz = p->pcm_hz;
            p->any.step = (uint32_t)(((uint64_t)p->pcm_hz << 16) / p->rate_out);
            if (p->any.step < 65536u / 6u)
                p->any.step = 65536u / 6u;      /* jamais plus de six trames de sortie pour une d'entrée */
        }
        p->conv_n = any_process(p, in, n, p->conv);
    }
    p->pcm_at += n;
    p->conv_at = 0;
    return 1;
}

bool son_render(son_player_t *p, int16_t *out, uint32_t frames, float gain)
{
    if (!p->open)
        return false;
    while (frames) {
        if (p->conv_at >= p->conv_n) {
            int r = convert(p);
            if (r < 0) {
                p->open = false;
                return false;
            }
            if (r == 0) {
                /* Rien pour l'instant (flash occupée par un fichier qui arrive) : le reste du bloc
                 * reste en silence. Deux secondes ainsi, et le fichier est tenu pour illisible. */
                p->starved += frames;
                if (p->starved > 2u * p->rate_out) {
                    p->open = false;
                    return false;
                }
                return true;
            }
            continue;
        }
        uint32_t n = p->conv_n - p->conv_at;
        if (n > frames)
            n = frames;
        const int16_t *in = p->conv + 2 * p->conv_at;
        for (uint32_t i = 0; i < 2 * n; i++) {
            float v = (float)out[i] + (float)in[i] * gain;
            out[i] = v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : (int16_t)v;
        }
        out += 2 * n;
        frames -= n;
        p->conv_at += n;
        p->starved = 0;
    }
    return true;
}

/* ---------------------------------------------------------------- voix de sonnerie */

void ring_voice_init(ring_voice_t *v, uint8_t id, uint32_t rate)
{
    v->rate = rate;
    v->file = id >= SON_TONE_BASE && son_open(&v->son, (uint8_t)(id - SON_TONE_BASE), rate);
    if (!v->file)
        tone_init(&v->gen, id < TONE_ALL ? id : TONE_BELL, rate);     /* sonneries, et signaux du poste (tones.h) */
}

void ring_voice_render(ring_voice_t *v, int16_t *out, uint32_t frames, float gain)
{
    if (v->file && !son_render(&v->son, out, frames, gain)) {
        /* le fichier ne se lit pas : la cloche prend sa place, un réveil sonne toujours */
        LOGE("sons", "son de l'emplacement %u illisible : la cloche le remplace", v->son.slot + 1u);
        v->file = false;
        tone_init(&v->gen, TONE_BELL, v->rate);
    }
    if (!v->file)
        tone_render(&v->gen, out, frames, gain);
}
