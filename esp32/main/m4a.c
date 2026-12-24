#include "m4a.h"

#include <string.h>

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint64_t be64(const uint8_t *p)
{
    return (uint64_t)be32(p) << 32 | be32(p + 4);
}

bool m4a_box(const uint8_t h[16], uint64_t *size, uint32_t *type)
{
    uint64_t n = be32(h);
    *type = be32(h + 4);
    for (int i = 4; i < 8; i++)
        if (h[i] < 0x20 || h[i] > 0x7E)
            return false;           /* un type de boîte tient en quatre caractères imprimables */
    if (n == 1) {
        n = be64(h + 8);
        if (n < 16)
            return false;
    } else if (n && n < 8) {
        return false;
    }
    *size = n;
    return true;
}

/* Une boîte dans une zone : son type, son contenu (après l'en-tête), et la boîte suivante */
typedef struct {
    const uint8_t *p, *end;
} zone_t;

static bool next_box(zone_t *z, uint32_t *type, zone_t *body)
{
    if (z->end - z->p < 8)
        return false;
    uint64_t size = be32(z->p);
    uint32_t head = 8;
    *type = be32(z->p + 4);
    if (size == 1) {
        if (z->end - z->p < 16)
            return false;
        size = be64(z->p + 8);
        head = 16;
    } else if (size == 0) {
        size = (uint64_t)(z->end - z->p);
    }
    if (size < head || size > (uint64_t)(z->end - z->p))
        return false;
    body->p = z->p + head;
    body->end = z->p + size;
    z->p += size;
    return true;
}

/* Première boîte de ce type dans la zone */
static bool find_box(zone_t z, uint32_t want, zone_t *body)
{
    uint32_t type;
    while (next_box(&z, &type, body))
        if (type == want)
            return true;
    return false;
}

/* Longueur d'un descripteur MPEG-4 : sept bits par octet, le bit fort dit qu'il y en a d'autres */
static bool desc(zone_t *z, uint8_t want_tag, zone_t *body)
{
    if (z->end - z->p < 2 || *z->p++ != want_tag)
        return false;
    uint32_t len = 0;
    for (int i = 0; i < 4; i++) {
        if (z->p >= z->end)
            return false;
        uint8_t b = *z->p++;
        len = len << 7 | (b & 0x7F);
        if (!(b & 0x80))
            break;
    }
    if (len > (uint32_t)(z->end - z->p))
        return false;
    body->p = z->p;
    body->end = z->p + len;
    z->p += len;
    return true;
}

/* Description du son : dans `stsd`, l'entrée `mp4a` porte une boîte `esds` dont le dernier
 * descripteur est la configuration du décodeur (AudioSpecificConfig) */
static const char *read_stsd(zone_t stsd, m4a_t *m)
{
    /* La boîte `esds` est cherchée par son nom : elle est tantôt au bout de l'entrée `mp4a`, tantôt
     * dans une boîte `wave` (fichiers de QuickTime), après un en-tête dont la taille dépend de la version */
    const uint8_t *e = NULL;
    for (const uint8_t *p = stsd.p; p + 8 <= stsd.end; p++)
        if (!memcmp(p + 4, "esds", 4)) {
            e = p;
            break;
        }
    if (!e)
        return "pas de description AAC";
    zone_t z = {e, stsd.end}, box, es, dc, asc;
    uint32_t type;
    if (!next_box(&z, &type, &box) || box.end - box.p < 4)
        return "description AAC illisible";
    box.p += 4;                                 /* version et drapeaux */
    if (!desc(&box, 0x03, &es) || es.end - es.p < 3)
        return "description AAC illisible";
    uint8_t flags = es.p[2];
    es.p += 3;                                  /* numéro du flux, drapeaux */
    if (flags & 0x80)
        es.p += 2;
    if (flags & 0x40) {
        if (es.p >= es.end)
            return "description AAC illisible";
        es.p += 1 + *es.p;
    }
    if (flags & 0x20)
        es.p += 2;
    if (es.p > es.end || !desc(&es, 0x04, &dc) || dc.end - dc.p < 13)
        return "description AAC illisible";
    if (dc.p[0] != 0x40 && dc.p[0] != 0x67)     /* son MPEG-4, ou AAC LC de MPEG-2 */
        return "son qui n'est pas de l'AAC";
    dc.p += 13;                                 /* type, tampon, débits */
    if (!desc(&dc, 0x05, &asc) || asc.end - asc.p < 2)
        return "description AAC illisible";
    unsigned object = asc.p[0] >> 3, freq = (asc.p[0] & 7) << 1 | asc.p[1] >> 7, channels = asc.p[1] >> 3 & 15;
    static const uint32_t rates[13] = {96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350};
    if (object != 2)
        return "AAC d'un profil que le poste ne lit pas";      /* HE-AAC, etc. : aucun vu chez Radio France */
    if (freq >= 13 || channels < 1 || channels > 2)
        return "AAC d'un format que le poste ne lit pas";
    m->freq_index = (uint8_t)freq;
    m->channels = (uint8_t)channels;
    m->rate = rates[freq];
    return NULL;
}

const char *m4a_parse(uint8_t *moov, uint32_t len, uint64_t file_size, m4a_t *m, void *(*alloc)(size_t))
{
    memset(m, 0, sizeof *m);
    zone_t top = {moov, moov + len}, body, trak, stbl = {0}, b;
    uint32_t type;
    if (!next_box(&top, &type, &body) || type != M4A_TYPE('m', 'o', 'o', 'v'))
        return "table du fichier absente";
    /* La piste du son : la première dont le type est « soun » */
    bool found = false;
    while (!found && next_box(&body, &type, &trak)) {
        zone_t mdia, minf, hdlr, mdhd;
        if (type != M4A_TYPE('t', 'r', 'a', 'k') || !find_box(trak, M4A_TYPE('m', 'd', 'i', 'a'), &mdia))
            continue;
        if (!find_box(mdia, M4A_TYPE('h', 'd', 'l', 'r'), &hdlr) || hdlr.end - hdlr.p < 12 || memcmp(hdlr.p + 8, "soun", 4))
            continue;
        if (!find_box(mdia, M4A_TYPE('m', 'd', 'h', 'd'), &mdhd) || mdhd.end - mdhd.p < 20)
            return "piste sans durée";
        m->timescale = mdhd.p[0] == 1 ? (mdhd.end - mdhd.p >= 32 ? be32(mdhd.p + 20) : 0) : be32(mdhd.p + 12);
        if (!find_box(mdia, M4A_TYPE('m', 'i', 'n', 'f'), &minf) || !find_box(minf, M4A_TYPE('s', 't', 'b', 'l'), &stbl))
            return "piste sans table";
        found = true;
    }
    if (!found)
        return "pas de piste de son";

    const char *err;
    if (!find_box(stbl, M4A_TYPE('s', 't', 's', 'd'), &b))
        return "pas de description du son";
    if ((err = read_stsd(b, m)) != NULL)
        return err;
    /* Durée d'une trame : la même pour toutes (la dernière peut être plus courte) */
    if (!find_box(stbl, M4A_TYPE('s', 't', 't', 's'), &b) || b.end - b.p < 16 || !be32(b.p + 4))
        return "durée des trames inconnue";
    m->delta = be32(b.p + 12);
    if (!m->timescale || !m->delta || m->delta > m->timescale)
        return "durée des trames inconnue";

    /* Taille des trames */
    zone_t stsz, stsc, stco;
    if (!find_box(stbl, M4A_TYPE('s', 't', 's', 'z'), &stsz) || stsz.end - stsz.p < 12)
        return "taille des trames absente";
    if (be32(stsz.p + 4))
        return "trames de taille fixe : ce n'est pas de l'AAC";
    m->frames = be32(stsz.p + 8);
    const uint8_t *sz = stsz.p + 12;
    if (!m->frames || m->frames > (uint32_t)(stsz.end - sz) / 4)
        return "table des tailles incomplète";

    /* Groupes de trames (chunks) : `stsc` dit combien de trames par groupe, par séries de groupes ;
     * `stco` (ou `co64`) dit où commence chaque groupe dans le fichier */
    bool wide = false;
    if (!find_box(stbl, M4A_TYPE('s', 't', 's', 'c'), &stsc) || stsc.end - stsc.p < 8)
        return "groupes de trames absents";
    if (!find_box(stbl, M4A_TYPE('s', 't', 'c', 'o'), &stco)) {
        wide = true;
        if (!find_box(stbl, M4A_TYPE('c', 'o', '6', '4'), &stco))
            return "place des trames absente";
    }
    if (stco.end - stco.p < 8)
        return "place des trames absente";
    uint32_t runs = be32(stsc.p + 4), n_chunks = be32(stco.p + 4);
    if (!runs || runs > (uint32_t)(stsc.end - stsc.p - 8) / 12 || !n_chunks ||
        n_chunks > (uint32_t)(stco.end - stco.p - 8) / (wide ? 8u : 4u))
        return "groupes de trames incomplets";
    if (n_chunks > 65536)
        return "fichier trop morcelé";
    m->chunks = alloc((size_t)n_chunks * sizeof *m->chunks);
    if (!m->chunks)
        return "mémoire insuffisante";
    uint32_t frame = 0, run = 0, per = 0, used = 0;
    uint64_t total = 0;
    for (uint32_t c = 0; c < n_chunks && frame < m->frames; c++) {
        /* série en vigueur pour le groupe c + 1 (les groupes se comptent à partir de 1) */
        while (run < runs && be32(stsc.p + 8 + 12 * run) <= c + 1)
            per = be32(stsc.p + 8 + 12 * run++ + 4);
        if (!per)
            return "groupes de trames incohérents";
        uint64_t off = wide ? be64(stco.p + 8 + 8 * (size_t)c) : be32(stco.p + 8 + 4 * (size_t)c);
        uint64_t bytes = 0;
        /* jamais plus de trames qu'il n'en reste : une table fabriquée qui en annonce des milliards
         * par groupe ferait sinon reboucler le compte, et refaire cette somme pour chaque groupe */
        uint32_t n = per < m->frames - frame ? per : m->frames - frame;
        for (uint32_t i = 0; i < n; i++)
            bytes += be32(sz + 4 * (size_t)(frame + i));
        if (off > 0xFFFFFFFFu - bytes || (file_size && off + bytes > file_size))
            return "trames hors du fichier";
        m->chunks[used].first = frame;
        m->chunks[used++].offset = (uint32_t)off;
        frame += n;
        total += bytes;
    }
    if (frame < m->frames)
        return "groupes de trames incomplets";      /* des trames sans place dans le fichier */
    m->n_chunks = used;
    if (total > 0xF0000000u)
        return "fichier trop long";
    m->audio_bytes = (uint32_t)total;

    /* Les tailles, de quatre octets chacune au milieu du tampon, sont tassées sur deux octets à son
     * début : l'écriture n'atteint jamais ce qui reste à lire (2 i < place de la table + 4 i) */
    m->sizes = (uint16_t *)(void *)moov;
    for (uint32_t i = 0; i < m->frames; i++) {
        uint32_t s = be32(sz + 4 * (size_t)i);
        if (!s || s > M4A_FRAME_MAX) {
            m->sizes = NULL;
            return "trame de taille impossible";
        }
        uint16_t v = (uint16_t)s;
        memcpy(moov + 2 * (size_t)i, &v, 2);
    }
    return NULL;
}

/* Groupe qui contient la trame */
static uint32_t chunk_of(const m4a_t *m, uint32_t frame)
{
    uint32_t lo = 0, hi = m->n_chunks - 1;
    while (lo < hi) {
        uint32_t mid = (lo + hi + 1) / 2;
        if (m->chunks[mid].first <= frame)
            lo = mid;
        else
            hi = mid - 1;
    }
    return lo;
}

uint32_t m4a_offset(const m4a_t *m, uint32_t frame)
{
    const m4a_chunk_t *c = &m->chunks[chunk_of(m, frame)];
    uint32_t off = c->offset;
    for (uint32_t i = c->first; i < frame; i++)
        off += m->sizes[i];
    return off;
}

bool m4a_contiguous(const m4a_t *m, uint32_t frame)
{
    if (!frame)
        return false;
    const m4a_chunk_t *c = &m->chunks[chunk_of(m, frame)];
    if (c->first != frame)
        return true;                /* au milieu d'un groupe */
    return m4a_offset(m, frame - 1) + m->sizes[frame - 1] == c->offset;
}

uint32_t m4a_frame_at(const m4a_t *m, uint32_t second)
{
    uint64_t f = (uint64_t)second * m->timescale / m->delta;
    return f < m->frames ? (uint32_t)f : m->frames;
}

uint32_t m4a_duration(const m4a_t *m)
{
    return (uint32_t)((uint64_t)m->frames * m->delta / m->timescale);
}

uint32_t m4a_stream_bytes(const m4a_t *m)
{
    return m->audio_bytes + M4A_ADTS_HEADER * m->frames;
}

uint32_t m4a_stream_rate(const m4a_t *m)
{
    uint64_t r = (uint64_t)m4a_stream_bytes(m) * m->timescale / ((uint64_t)m->frames * m->delta);
    return r ? (uint32_t)r : 1;
}

uint32_t m4a_stream_pos(const m4a_t *m, uint32_t frame)
{
    /* la somme exacte demanderait de parcourir la table : la moyenne suffit, la radio s'en sert
     * pour dire où l'on en est, pas pour trouver les trames */
    return (uint32_t)((uint64_t)m4a_stream_bytes(m) * frame / m->frames);
}

void m4a_adts(const m4a_t *m, uint32_t size, uint8_t h[M4A_ADTS_HEADER])
{
    uint32_t len = size + M4A_ADTS_HEADER;
    h[0] = 0xFF;
    h[1] = 0xF1;                                            /* MPEG-4, sans contrôle CRC */
    h[2] = (uint8_t)(1u << 6 | m->freq_index << 2 | m->channels >> 2);    /* profil LC */
    h[3] = (uint8_t)((m->channels & 3u) << 6 | len >> 11);
    h[4] = (uint8_t)(len >> 3);
    h[5] = (uint8_t)((len & 7u) << 5 | 0x1F);
    h[6] = 0xFC;
}
