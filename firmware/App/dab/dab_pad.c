/* PAD DAB+ : X-PAD, data groups, DLS, DL Plus et diaporama MOT. */
#include <string.h>

#include "dab_charset.h"
#include "dab_crc.h"
#include "dab_pad.h"

/* Types d'application X-PAD (EN 300 401 §7.4.3) */
#define APP_END        0
#define APP_DGLI       1
#define APP_DLS_START  2
#define APP_DLS_CONT   3
#ifndef DAB_PAD_MOT_APP
#define DAB_PAD_MOT_APP 12          /* MOT, début de data group (13 = suite) */
#endif

#define DLS_CMD_CLEAR   1
#define DLS_CMD_DLPLUS  2

#define DLPLUS_ITEM_TITLE  1
#define DLPLUS_ITEM_ARTIST 4

#define MOT_DG_HEADER 3
#define MOT_DG_BODY   4

/* Longueur des sous-champs du X-PAD variable, selon l'indice du CI */
static const uint8_t xpad_len[8] = {4, 6, 8, 12, 16, 24, 32, 48};

void dab_pad_reset(dab_pad_t *pad)
{
    dab_pad_callbacks_t cb = pad->cb;
    memset(pad, 0, offsetof(dab_pad_t, mot_dg));
    memset(&pad->hdr_asm, 0, offsetof(dab_pad_t, hdr_buf) - offsetof(dab_pad_t, hdr_asm));
    pad->hdr_valid = false;
    pad->name[0] = 0;
    pad->mot_dg_len = pad->mot_dg_need = 0;
    pad->mot_dg_active = false;
    pad->cb = cb;
    pad->last_app = -1;
    pad->seg_toggle = -1;
    pad->seg_last = -1;
    pad->delivered_tid = -1;
    pad->dg_crc_bad = pad->dls_count = pad->slide_count = 0;
}

void dab_pad_init(dab_pad_t *pad, const dab_pad_callbacks_t *cb)
{
    memset(&pad->cb, 0, sizeof(pad->cb));
    if (cb)
        pad->cb = *cb;
    dab_pad_reset(pad);
}

/* ---------- DLS et DL Plus ---------- */

/* Texte DLS → UTF-8 : saut de ligne (0x0A) et fin de titre (0x0B) deviennent des espaces,
 * césure (0x1F) et autres codes de contrôle sont supprimés. */
static void dls_text(uint8_t charset, const uint8_t *raw, size_t len, char *out, size_t size)
{
    uint8_t tmp[DAB_DLS_RAW_MAX];
    size_t n = 0;
    for (size_t i = 0; i < len && n < sizeof(tmp); i++) {
        uint8_t c = raw[i];
        if (c == 0x0A || c == 0x0B)
            tmp[n++] = ' ';
        else if (c >= 0x20)
            tmp[n++] = c;
    }
    dab_label_to_utf8(charset, tmp, n, out, size);
}

/* Recalcule artiste et titre : les étiquettes DL Plus ne valent que pour le label désigné
 * par leur « link bit », et seulement si un morceau est en cours (bit IR). */
static void dlplus_apply(dab_pad_t *pad, char *artist, char *title)
{
    artist[0] = title[0] = 0;
    if (!pad->label_valid || !pad->dlp_valid || !pad->dlp_running ||
        pad->dlp_toggle != pad->label_toggle)
        return;
    for (int i = 0; i < pad->dlp_ntags; i++) {
        const dab_dlplus_tag_t *t = &pad->dlp_tags[i];
        char *dst = t->type == DLPLUS_ITEM_ARTIST ? artist : t->type == DLPLUS_ITEM_TITLE ? title : NULL;
        if (!dst || t->start >= pad->label_len)
            continue;
        size_t n = (size_t)t->len + 1;
        if (t->start + n > pad->label_len)
            n = pad->label_len - t->start;
        dls_text(pad->label_charset, pad->label_raw + t->start, n, dst, DAB_DLS_TEXT_MAX);
    }
}

static void dls_update(dab_pad_t *pad)
{
    char text[DAB_DLS_TEXT_MAX], artist[DAB_DLS_TEXT_MAX], title[DAB_DLS_TEXT_MAX];
    if (pad->label_valid)
        dls_text(pad->label_charset, pad->label_raw, pad->label_len, text, sizeof(text));
    else
        text[0] = 0;
    dlplus_apply(pad, artist, title);
    if (!strcmp(text, pad->text) && !strcmp(artist, pad->artist) && !strcmp(title, pad->title))
        return;
    strcpy(pad->text, text);
    strcpy(pad->artist, artist);
    strcpy(pad->title, title);
    pad->dls_count++;
    if (pad->cb.on_dls)
        pad->cb.on_dls(pad->cb.ctx, pad->text, pad->artist, pad->title);
}

static void dls_segment(dab_pad_t *pad, const uint8_t *dg, size_t n)
{
    uint8_t b0 = dg[0], b1 = dg[1];
    uint8_t toggle = b0 >> 7, first = (b0 >> 6) & 1, last = (b0 >> 5) & 1;
    size_t len = (size_t)(b0 & 0x0F) + 1;
    int seg = first ? 0 : (b1 >> 4) & 7;
    if (len + 4 > n)
        return;
    if (pad->seg_toggle != toggle) {
        pad->seg_toggle = (int8_t)toggle;
        pad->seg_mask = 0;
        pad->seg_last = -1;
    }
    if (first)
        pad->seg_charset = b1 >> 4;
    memcpy(pad->seg_data[seg], dg + 2, len);
    pad->seg_len[seg] = (uint8_t)len;
    pad->seg_mask |= (uint8_t)(1 << seg);
    if (last)
        pad->seg_last = (int8_t)seg;
    if (pad->seg_last < 0)
        return;
    uint8_t need = (uint8_t)((2 << pad->seg_last) - 1);
    if ((pad->seg_mask & need) != need)
        return;

    uint8_t raw[DAB_DLS_RAW_MAX];
    size_t total = 0;
    for (int i = 0; i <= pad->seg_last; i++) {
        memcpy(raw + total, pad->seg_data[i], pad->seg_len[i]);
        total += pad->seg_len[i];
    }
    if (pad->label_valid && pad->label_toggle == toggle && pad->label_charset == pad->seg_charset &&
        pad->label_len == total && !memcmp(pad->label_raw, raw, total))
        return;     /* répétition du même label */
    pad->label_valid = true;
    pad->label_toggle = toggle;
    pad->label_charset = pad->seg_charset;
    pad->label_len = (uint8_t)total;
    memcpy(pad->label_raw, raw, total);
    dls_update(pad);
}

static void dls_dlplus(dab_pad_t *pad, const uint8_t *dg, size_t n)
{
    size_t len = (size_t)(dg[1] & 0x0F) + 1;
    const uint8_t *d = dg + 2;
    if (len + 4 > n || (d[0] >> 4) != 0)   /* CId 0 : étiquettes DL Plus */
        return;
    int ntags = (d[0] & 3) + 1;
    if ((size_t)(1 + 3 * ntags) > len)
        return;
    pad->dlp_valid = true;
    /* « Link bit » (TS 102 980 §5.1) : bit de bascule du label DLS auquel se rapportent les
     * étiquettes ; le bit de bascule du préfixe, lui, change à chaque nouvelle commande. */
    pad->dlp_toggle = dg[1] >> 7;
    pad->dlp_running = (d[0] >> 2) & 1;
    pad->dlp_ntags = (uint8_t)ntags;
    for (int i = 0; i < ntags; i++) {
        pad->dlp_tags[i].type = d[1 + 3 * i] & 0x7F;
        pad->dlp_tags[i].start = d[2 + 3 * i] & 0x7F;
        pad->dlp_tags[i].len = d[3 + 3 * i] & 0x7F;
    }
    dls_update(pad);
}

static void dls_data_group(dab_pad_t *pad, const uint8_t *dg, size_t n)
{
    if (!dab_crc_ccitt_ok(dg, n)) {
        pad->dg_crc_bad++;
        return;
    }
    if (dg[0] & 0x10) {
        int cmd = dg[0] & 0x0F;
        if (cmd == DLS_CMD_CLEAR) {
            pad->label_valid = true;
            pad->label_toggle = dg[0] >> 7;
            pad->label_len = 0;
            pad->seg_toggle = -1;
            dls_update(pad);
        } else if (cmd == DLS_CMD_DLPLUS) {
            dls_dlplus(pad, dg, n);
        }
    } else {
        dls_segment(pad, dg, n);
    }
}

/* Taille totale d'un data group DLS d'après son préfixe, 0 si inconnue */
static uint8_t dls_dg_size(const uint8_t *prefix)
{
    if (prefix[0] & 0x10) {
        switch (prefix[0] & 0x0F) {
        case DLS_CMD_CLEAR:
            return 4;
        case DLS_CMD_DLPLUS:
            return (uint8_t)(2 + (prefix[1] & 0x0F) + 1 + 2);
        default:
            return 0;
        }
    }
    return (uint8_t)(2 + (prefix[0] & 0x0F) + 1 + 2);
}

static void dls_feed(dab_pad_t *pad, bool start, const uint8_t *d, size_t n)
{
    if (start) {
        pad->dls_dg_active = true;
        pad->dls_dg_len = 0;
        pad->dls_dg_need = 0;
    }
    if (!pad->dls_dg_active)
        return;
    for (size_t i = 0; i < n; i++) {
        pad->dls_dg[pad->dls_dg_len++] = d[i];
        if (pad->dls_dg_len == 2) {
            pad->dls_dg_need = dls_dg_size(pad->dls_dg);
            if (pad->dls_dg_need == 0) {
                pad->dls_dg_active = false;
                return;
            }
        }
        if (pad->dls_dg_need && pad->dls_dg_len == pad->dls_dg_need) {
            pad->dls_dg_active = false;
            dls_data_group(pad, pad->dls_dg, pad->dls_dg_len);
            return;
        }
    }
}

/* ---------- MOT ---------- */

static void asm_reset(dab_mot_asm_t *a, uint16_t tid)
{
    memset(a, 0, sizeof(*a));
    a->active = true;
    a->tid = tid;
    a->last_seg = -1;
}

/* Range un segment ; retourne true quand l'objet est complet (taille dans a->total). */
static bool asm_add(dab_mot_asm_t *a, uint8_t *buf, size_t cap, uint16_t tid, int seg, bool last,
                    const uint8_t *d, size_t len)
{
    if (!a->active || a->tid != tid)
        asm_reset(a, tid);
    if (seg >= DAB_MOT_MAX_SEGMENTS || len == 0)
        return false;
    if (!last) {
        if (a->seg_size == 0) {
            a->seg_size = (uint16_t)len;
        } else if (a->seg_size != len) {    /* incohérent : on repart de ce segment */
            asm_reset(a, tid);
            a->seg_size = (uint16_t)len;
        }
    } else {
        if (seg > 0 && a->seg_size == 0)
            return false;   /* position inconnue : on attendra la répétition du carrousel */
        a->last_seg = (int16_t)seg;
        a->last_len = (uint16_t)len;
    }
    size_t off = (size_t)seg * a->seg_size;
    if (off + len > cap) {
        a->active = false;
        return false;
    }
    memcpy(buf + off, d, len);
    a->got[seg >> 3] |= (uint8_t)(1 << (seg & 7));
    if (a->last_seg < 0)
        return false;
    for (int i = 0; i <= a->last_seg; i++)
        if (!(a->got[i >> 3] & (1 << (i & 7))))
            return false;
    a->total = (uint32_t)a->last_seg * a->seg_size + a->last_len;
    return true;
}

static void mot_header(dab_pad_t *pad, const uint8_t *h, size_t n)
{
    if (n < 7)
        return;
    uint32_t body_size = (uint32_t)h[0] << 20 | (uint32_t)h[1] << 12 | (uint32_t)h[2] << 4 | h[3] >> 4;
    size_t header_size = (size_t)(h[3] & 0x0F) << 9 | (size_t)h[4] << 1 | h[5] >> 7;
    if (header_size < 7 || header_size > n)
        return;
    pad->hdr_valid = true;
    pad->hdr_tid = pad->hdr_asm.tid;
    pad->body_size = body_size;
    pad->content_type = (h[5] >> 1) & 0x3F;
    pad->content_subtype = (uint16_t)((h[5] & 1) << 8 | h[6]);
    pad->name[0] = 0;
    size_t p = 7;
    while (p < header_size) {
        int pli = h[p] >> 6, pid = h[p] & 0x3F;
        size_t dlen = 0;
        p++;
        if (pli == 1) {
            dlen = 1;
        } else if (pli == 2) {
            dlen = 4;
        } else if (pli == 3) {
            if (p >= header_size)
                break;
            if (h[p] & 0x80) {
                if (p + 1 >= header_size)
                    break;
                dlen = (size_t)(h[p] & 0x7F) << 8 | h[p + 1];
                p += 2;
            } else {
                dlen = h[p] & 0x7F;
                p++;
            }
        }
        if (p + dlen > header_size)
            break;
        if (pid == 0x0C && dlen >= 1)    /* ContentName : jeu de caractères puis nom */
            dab_to_utf8(h[p] >> 4, h + p + 1, dlen - 1, pad->name, sizeof(pad->name));
        p += dlen;
    }
}

static void mot_check_complete(dab_pad_t *pad)
{
    dab_mot_asm_t *b = &pad->body_asm;
    if (!pad->hdr_valid || !b->active || b->total == 0 || b->tid != pad->hdr_tid ||
        b->total != pad->body_size || (int32_t)b->tid == pad->delivered_tid)
        return;
    dab_slide_type_t type = DAB_SLIDE_UNKNOWN;
    if (pad->content_type == 2 && pad->content_subtype == 1)
        type = DAB_SLIDE_JPEG;
    else if (pad->content_type == 2 && pad->content_subtype == 3)
        type = DAB_SLIDE_PNG;
    else if (b->total >= 2 && pad->body[0] == 0xFF && pad->body[1] == 0xD8)
        type = DAB_SLIDE_JPEG;
    else if (b->total >= 4 && !memcmp(pad->body, "\x89PNG", 4))
        type = DAB_SLIDE_PNG;
    pad->delivered_tid = b->tid;
    pad->slide_count++;
    if (pad->cb.on_slide)
        pad->cb.on_slide(pad->cb.ctx, type, pad->body, b->total, pad->name);
}

/* Data group MSC (EN 300 401 §5.3.3) transportant un segment MOT */
static void mot_data_group(dab_pad_t *pad, const uint8_t *dg, size_t n)
{
    if (n < 2)
        return;
    bool ext = dg[0] & 0x80, crc = dg[0] & 0x40, segf = dg[0] & 0x20, ua = dg[0] & 0x10;
    int type = dg[0] & 0x0F;
    if (crc) {
        if (n < 4 || !dab_crc_ccitt_ok(dg, n)) {
            pad->dg_crc_bad++;
            return;
        }
        n -= 2;
    }
    if ((type != MOT_DG_HEADER && type != MOT_DG_BODY) || !segf || !ua)
        return;
    size_t p = 2 + (ext ? 2 : 0);
    if (p + 3 > n)
        return;
    bool last = dg[p] & 0x80;
    int seg = (dg[p] & 0x7F) << 8 | dg[p + 1];
    p += 2;
    int li = dg[p] & 0x0F;
    bool tid_flag = dg[p] & 0x10;
    p++;
    if (!tid_flag || li < 2 || p + (size_t)li > n)
        return;
    uint16_t tid = (uint16_t)(dg[p] << 8 | dg[p + 1]);
    p += (size_t)li;
    if (p + 2 > n)
        return;
    size_t seg_size = (size_t)(dg[p] & 0x1F) << 8 | dg[p + 1];
    p += 2;
    if (p + seg_size > n)
        return;
    const uint8_t *data = dg + p;

    if (type == MOT_DG_HEADER) {
        if (asm_add(&pad->hdr_asm, pad->hdr_buf, sizeof(pad->hdr_buf), tid, seg, last, data, seg_size)) {
            mot_header(pad, pad->hdr_buf, pad->hdr_asm.total);
            mot_check_complete(pad);
        }
    } else {
        if (asm_add(&pad->body_asm, pad->body, sizeof(pad->body), tid, seg, last, data, seg_size))
            mot_check_complete(pad);
    }
}

static void mot_feed(dab_pad_t *pad, bool start, const uint8_t *d, size_t n)
{
    if (start) {
        pad->mot_dg_active = pad->mot_next_len > 0 && pad->mot_next_len <= sizeof(pad->mot_dg);
        pad->mot_dg_need = pad->mot_next_len;
        pad->mot_dg_len = 0;
        pad->mot_next_len = 0;
    }
    if (!pad->mot_dg_active)
        return;
    size_t take = pad->mot_dg_need - pad->mot_dg_len;
    if (take > n)
        take = n;
    memcpy(pad->mot_dg + pad->mot_dg_len, d, take);
    pad->mot_dg_len = (uint16_t)(pad->mot_dg_len + take);
    if (pad->mot_dg_len == pad->mot_dg_need) {
        pad->mot_dg_active = false;
        mot_data_group(pad, pad->mot_dg, pad->mot_dg_len);
    }
}

static void dgli_feed(dab_pad_t *pad, bool start, const uint8_t *d, size_t n)
{
    if (start)
        pad->dgli_len = 0;
    for (size_t i = 0; i < n && pad->dgli_len < 4; i++) {
        pad->dgli[pad->dgli_len++] = d[i];
        if (pad->dgli_len == 4) {
            if (dab_crc_ccitt_ok(pad->dgli, 4))
                pad->mot_next_len = (uint16_t)((pad->dgli[0] & 0x3F) << 8 | pad->dgli[1]);
            else
                pad->dg_crc_bad++;
        }
    }
}

/* ---------- X-PAD ---------- */

/* Sous-champ d'application app ; cont = suite sans CI (le type est celui du sous-champ précédent) */
static void deliver(dab_pad_t *pad, int app, bool cont, const uint8_t *d, size_t n)
{
    if (app == APP_DGLI)
        dgli_feed(pad, !cont, d, n);
    else if (app == APP_DLS_START || app == APP_DLS_CONT)
        dls_feed(pad, app == APP_DLS_START && !cont, d, n);
    else if (app == DAB_PAD_MOT_APP || app == DAB_PAD_MOT_APP + 1)
        mot_feed(pad, app == DAB_PAD_MOT_APP && !cont, d, n);
}

void dab_pad_feed(dab_pad_t *pad, const uint8_t *data, size_t len)
{
    if (len < 2)
        return;
    uint8_t fpad0 = data[len - 2], fpad1 = data[len - 1];
    if ((fpad0 >> 6) != 0)      /* F-PAD type 0 seulement */
        return;
    int xpad_ind = (fpad0 >> 4) & 3;
    bool ci_flag = fpad1 & 0x02;
    size_t xlen = len - 2;
    if (xpad_ind == 0 || xlen == 0)
        return;
    if (xlen > sizeof(pad->xpad))
        xlen = sizeof(pad->xpad);
    /* Le X-PAD est transmis à l'envers : on rétablit l'ordre */
    uint8_t *xp = pad->xpad;
    for (size_t i = 0; i < xlen; i++)
        xp[i] = data[len - 3 - i];

    if (!ci_flag) {
        /* Suite du dernier sous-champ du X-PAD précédent */
        if (pad->last_app > 0) {
            size_t n = xpad_ind == 1 ? (xlen < 4 ? xlen : 4) : xlen;
            deliver(pad, pad->last_app, true, xp, n);
        }
        return;
    }
    if (xpad_ind == 1) {        /* X-PAD court : CI + 3 octets */
        if (xlen < 4)
            return;
        int app = xp[0] & 0x1F;
        if (app == APP_END)
            return;
        deliver(pad, app, false, xp + 1, 3);
        pad->last_app = (int8_t)app;
        return;
    }
    if (xpad_ind != 2)
        return;
    /* X-PAD variable : liste de 1 à 4 CI, puis les sous-champs */
    uint8_t apps[4], lens[4];
    int nci = 0;
    size_t p = 0;
    while (nci < 4 && p < xlen) {
        uint8_t ci = xp[p++];
        if ((ci & 0x1F) == APP_END)
            break;
        apps[nci] = ci & 0x1F;
        lens[nci] = xpad_len[ci >> 5];
        nci++;
    }
    for (int i = 0; i < nci && p < xlen; i++) {
        size_t n = lens[i];
        if (n > xlen - p)
            n = xlen - p;
        deliver(pad, apps[i], false, xp + p, n);
        pad->last_app = (int8_t)apps[i];
        p += n;
    }
}

void dab_pad_feed_au(dab_pad_t *pad, const uint8_t *au, size_t len)
{
    /* Élément DSE (id_syn_ele = 4) en tête : id(3) tag(4) align(1), count(8) [esc_count(8)] */
    if (len < 2 || (au[0] >> 5) != 4)
        return;
    size_t count = au[1], start = 2;
    if (count == 255) {
        if (len < 3)
            return;
        count += au[2];
        start = 3;
    }
    if (start + count > len)
        return;
    dab_pad_feed(pad, au + start, count);
}
