#include "jrncat.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------- traces du module */

#define RING_MAGIC 0x4A524D31u      /* « JRM1 » */
#define FILL_EVERY_MS 20u           /* un morceau toutes les 20 ms au plus : la radio a le temps de ranger */

static uint32_t ring_check(const jrncat_ring_t *r)
{
    return r->start ^ (r->end * 2654435761u) ^ (r->acked * 40503u) ^ 0x5A5AA5A5u;
}

static void ring_seal(jrncat_ring_t *r)
{
    r->check = ring_check(r);
}

static void ring_add(jrncat_ring_t *r, const char *p, size_t n)
{
    for (size_t i = 0; i < n; i++)
        r->data[(r->end + i) % JRNCAT_RING] = p[i];
    r->end += (uint32_t)n;
}

void jrncat_init(jrncat_t *t, jrncat_ring_t *ring, uint16_t session)
{
    memset(t, 0, sizeof *t);
    t->ring = ring;
    bool ok = ring->magic == RING_MAGIC && ring->check == ring_check(ring) && ring->end - ring->start <= JRNCAT_RING &&
              ring->acked - ring->start <= ring->end - ring->start;
    if (!ok) {
        ring->magic = RING_MAGIC;
        ring->start = ring->end = ring->acked = 0;
    } else if (ring->end != ring->start && ring->data[(ring->end - 1u) % JRNCAT_RING] != '\n') {
        ring_add(ring, "\n", 1);    /* l'arrêt est tombé au milieu d'une ligne */
    }
    t->recovered = ring->end - ring->acked;
    ring_seal(ring);
    bl_flux_tx_start(&t->tx, session, ring->acked);
    if (t->recovered) {
        static const char note[] = "W (0) journal: les lignes du module qui précèdent datent d'avant son redémarrage";
        jrncat_put(t, note, sizeof note - 1);
    }
}

/* (Tampon hors de la pile : la fonction s'appelle sous verrou, depuis des tâches à petite pile.) */
void jrncat_put(jrncat_t *t, const char *line, size_t n)
{
    static char clean[JRNCAT_LINE + 2];
    size_t k = 0;
    /* Couleurs d'écran d'ESP-IDF (ESC [ … m) et retours chariot retirés ; une seule ligne */
    for (size_t i = 0; i < n && line[i] && line[i] != '\n' && k < JRNCAT_LINE; i++) {
        unsigned char c = (unsigned char)line[i];
        if (c == 0x1B) {
            while (i + 1 < n && line[i + 1] && line[i + 1] != 'm' && line[i + 1] != '\n')
                i++;
            if (i + 1 < n && line[i + 1] == 'm')
                i++;
            continue;
        }
        if (c >= 0x20)
            clean[k++] = (char)c;
        else if (c == '\t')
            clean[k++] = ' ';
    }
    if (!k)
        return;
    /* Ligne coupée : pas de caractère UTF-8 en deux morceaux à la fin */
    if (k == JRNCAT_LINE) {
        while (k && ((unsigned char)clean[k - 1] & 0xC0) == 0x80)
            k--;
        if (k && (unsigned char)clean[k - 1] >= 0xC0)
            k--;
    }
    clean[k++] = '\n';
    jrncat_ring_t *r = t->ring;
    /* Place : les plus anciennes lignes s'en vont, par lignes entières */
    if (r->end - r->start + k > JRNCAT_RING) {
        uint32_t s = r->end + (uint32_t)k - JRNCAT_RING;
        while (s != r->end && r->data[(s - 1u) % JRNCAT_RING] != '\n')
            s++;
        r->start = s;
        if ((int32_t)(r->acked - s) < 0) {
            r->acked = s;           /* jamais remises à la radio : elle saura combien il en manque */
            bl_flux_tx_skip(&t->tx, s);
        }
    }
    ring_add(r, clean, k);
    ring_seal(r);
}

bool jrncat_fill(jrncat_t *t, uint8_t *zone, uint8_t seq, uint32_t clock)
{
    const jrncat_ring_t *r = t->ring;
    uint32_t n = r->end - t->tx.next;
    if (!n || n > JRNCAT_RING || clock - t->last_fill < FILL_EVERY_MS)
        return false;
    if (n > (uint32_t)BL_LOG_MAX)
        n = BL_LOG_MAX;
    for (uint32_t i = 0; i < n; i++)
        zone[sizeof(bl_log_t) + i] = (uint8_t)r->data[(t->tx.next + i) % JRNCAT_RING];
    bl_flux_tx_send(&t->tx, zone, seq, (uint16_t)n, clock);
    t->last_fill = clock;
    return true;
}

void jrncat_fate(jrncat_t *t, uint8_t seq, bool arrived)
{
    bl_flux_tx_fate(&t->tx, seq, arrived);
    if (t->ring->acked != t->tx.base) {
        t->ring->acked = t->tx.base;
        ring_seal(t->ring);
    }
}

void jrncat_lost(jrncat_t *t)
{
    bl_flux_tx_lost(&t->tx);
}

size_t jrncat_read(const jrncat_t *t, uint32_t *pos, char *buf, size_t n)
{
    const jrncat_ring_t *r = t->ring;
    if (*pos - r->start > r->end - r->start)
        *pos = r->start;            /* déjà remplacé par plus récent : on reprend à ce qui reste */
    size_t k = r->end - *pos;
    if (k > n)
        k = n;
    for (size_t i = 0; i < k; i++)
        buf[i] = r->data[(*pos + i) % JRNCAT_RING];
    *pos += (uint32_t)k;
    return k;
}

uint32_t jrncat_tail(const jrncat_t *t, size_t max)
{
    const jrncat_ring_t *r = t->ring;
    uint32_t pos = r->end - r->start > max ? r->end - (uint32_t)max : r->start;
    while (pos != r->start && pos != r->end && r->data[(pos - 1u) % JRNCAT_RING] != '\n')
        pos++;
    return pos;
}

/* ---------------------------------------------------------------- réponses de la radio */

/* Lit `count` entiers séparés par des espaces ; false s'il en manque */
static bool numbers(const char *s, uint32_t *out, int count)
{
    for (int i = 0; i < count; i++) {
        char *end;
        while (*s == ' ')
            s++;
        if (*s < '0' || *s > '9')
            return false;
        out[i] = (uint32_t)strtoul(s, &end, 10);
        s = end;
    }
    return true;
}

bool jrncat_state_msg(const char *msg, jrncat_state_t *s)
{
    if (strncmp(msg, "JRN = ", 6))
        return false;
    uint32_t v[4];
    memset(s, 0, sizeof *s);
    if (numbers(msg + 6, v, 4)) {
        s->ok = true;
        s->first = v[0];
        s->last = v[1];
        s->fill = v[2];
        s->cap = v[3];
    }
    return true;
}

void jrncat_piece_begin(jrncat_piece_t *p, uint16_t id, uint8_t *buf, uint32_t cap)
{
    memset(p, 0, sizeof *p);
    p->id = id;
    p->buf = buf;
    p->cap = cap;
    p->rx.have = true;
    p->rx.session = id;
}

void jrncat_piece_rx(jrncat_piece_t *p, const uint8_t *zone)
{
    bl_log_t h;
    bl_flux_in_t in;
    memcpy(&h, zone, sizeof h);
    if (!p->buf || h.session != p->id)
        return;                     /* reste d'une demande précédente */
    if (!bl_flux_rx(&p->rx, zone, &in))
        return;
    if (in.lost || in.fresh)
        p->broken = true;           /* la radio a sauté des octets : ce morceau n'est pas entier */
    if (!in.len)
        return;
    uint32_t k = p->cap - p->got < in.len ? p->cap - p->got : in.len;
    memcpy(p->buf + p->got, in.data, k);
    p->got += k;
}

bool jrncat_piece_msg(jrncat_piece_t *p, const char *msg)
{
    uint32_t v[5];
    if (!strncmp(msg, "JRN GO ", 7) && numbers(msg + 7, v, 5) && v[0] == p->id) {
        p->go = true;
        p->n = v[1];
        p->len = v[2];
        p->first = v[3];
        p->last = v[4];
        return true;
    }
    if (!strncmp(msg, "JRN ERR ", 8) && numbers(msg + 8, v, 1) && v[0] == p->id) {
        const char *q = strstr(msg + 8, "absent");
        p->err = true;
        if (q && numbers(q + 6, v, 2)) {
            p->first = v[0];
            p->last = v[1];
        }
        return true;
    }
    return false;
}

bool jrncat_piece_done(const jrncat_piece_t *p)
{
    return p->err || p->broken || (p->go && p->got >= (p->n < p->cap ? p->n : p->cap));
}

size_t jrncat_json_str(char *dst, size_t size, const char *src)
{
    size_t n = 0;
    if (size < 3)
        return 0;
    dst[n++] = '"';
    for (; *src; src++) {
        unsigned char c = (unsigned char)*src;
        if (n + 3 >= size)
            return 0;
        if (c == '"' || c == '\\')
            dst[n++] = '\\';
        dst[n++] = c < 0x20 ? ' ' : (char)c;
    }
    dst[n++] = '"';
    dst[n] = 0;
    return n;
}

void jrncat_etat_begin(jrncat_etat_t *e)
{
    e->len = 0;
    e->n = 0;
    e->done = false;
    e->json[e->len++] = '{';
    e->json[e->len] = 0;
}

bool jrncat_etat_msg(jrncat_etat_t *e, const char *msg)
{
    if (!strncmp(msg, "ETAT FIN", 8)) {
        if (!e->done && e->len + 2 <= sizeof e->json) {
            e->json[e->len++] = '}';
            e->json[e->len] = 0;
            e->done = true;
        }
        return true;
    }
    if (strncmp(msg, "ETAT = ", 7))
        return false;
    const char *key = msg + 7, *sp = strchr(key, ' ');
    if (e->done || !sp || sp == key || sp - key > 15)
        return true;
    char k[16];
    snprintf(k, sizeof k, "%.*s", (int)(sp - key), key);
    char item[200];
    size_t n = 0;
    if (e->n)
        item[n++] = ',';
    size_t a = jrncat_json_str(item + n, sizeof item - n, k);
    if (!a)
        return true;
    n += a;
    item[n++] = ':';
    size_t b = jrncat_json_str(item + n, sizeof item - n, sp + 1);
    if (!b)
        return true;
    n += b;
    if (e->len + n + 2 > sizeof e->json)
        return true;                /* ne tient plus : le reste de l'état est laissé de côté */
    memcpy(e->json + e->len, item, n + 1);
    e->len += n;
    e->n++;
    return true;
}
