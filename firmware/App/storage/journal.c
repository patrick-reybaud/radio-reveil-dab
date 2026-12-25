#include "journal.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "btlink_proto.h"   /* bl_crc32 */
#include "clock.h"
#include "extflash.h"
#include "journal_port.h"
#include "platform.h"

/* ---------------------------------------------------------------- tampon en mémoire vive */

/* Une entrée : longueur du texte, drapeaux, instant (platform_millis), somme de contrôle, texte.
 * L'anneau garde un octet libre : tête == queue veut dire vide. */
#define RING_SIZE 12288u
#define RING_MAGIC 0x4A524E32u       /* « JRN2 » */
#define E_HDR 7u
#define META_SRC 0x01u
#define META_LEVEL 0x06u             /* niveau sur deux bits */
#define META_OLD 0x80u               /* ligne retrouvée au démarrage : son instant ne vaut plus rien */

typedef struct {
    uint32_t magic;
    uint16_t head, tail;             /* prochaine écriture, prochaine lecture */
    uint16_t check;                  /* head ^ tail ^ CHECK : écrit en dernier */
    uint16_t dropped;                /* lignes refusées faute de place */
    uint8_t data[RING_SIZE];
} ring_t;
#define CHECK 0xA55Au

/* Mémoire que ni le démarrage ni le chargeur n'effacent, et que le cache ne retarde pas (DTCM) */
static ring_t ring JRN_NOINIT;

static journal_stats_t stats;

static uint32_t ring_used(void)
{
    return (uint32_t)(ring.head + RING_SIZE - ring.tail) % RING_SIZE;
}

static void ring_bytes(uint16_t *at, const void *src, uint32_t n)
{
    const uint8_t *p = src;
    while (n--) {
        ring.data[*at] = *p++;
        *at = (uint16_t)((*at + 1u) % RING_SIZE);
    }
}

static uint8_t ring_at(uint16_t at)
{
    return ring.data[at % RING_SIZE];
}

static uint8_t entry_sum(uint8_t len, uint8_t meta, uint32_t ms, const uint8_t *a, uint32_t na, const uint8_t *b,
                         uint32_t nb)
{
    uint8_t s = (uint8_t)(0x5Au ^ len ^ meta ^ ms ^ (ms >> 8) ^ (ms >> 16) ^ (ms >> 24));
    while (na--)
        s = (uint8_t)(s + *a++);
    while (nb--)
        s = (uint8_t)(s + *b++);
    return s;
}

/* Dépose « a » suivi de « b » (l'un ou l'autre peut être vide) */
static void put(uint8_t meta, uint32_t ms, const char *a, uint32_t na, const char *b, uint32_t nb)
{
    if (na > JRN_TEXT_MAX)
        na = JRN_TEXT_MAX;
    if (na + nb > JRN_TEXT_MAX)
        nb = JRN_TEXT_MAX - na;
    uint8_t len = (uint8_t)(na + nb);
    uint8_t hdr[E_HDR] = {len, meta, (uint8_t)ms, (uint8_t)(ms >> 8), (uint8_t)(ms >> 16), (uint8_t)(ms >> 24),
                          entry_sum(len, meta, ms, (const uint8_t *)a, na, (const uint8_t *)b, nb)};
    uint32_t key = jrn_lock();
    if (ring.magic != RING_MAGIC || E_HDR + len >= RING_SIZE - ring_used()) {
        if (ring.dropped < 0xFFFFu)
            ring.dropped++;
        jrn_unlock(key);
        return;
    }
    uint16_t at = ring.head;
    ring_bytes(&at, hdr, E_HDR);
    ring_bytes(&at, a, na);
    ring_bytes(&at, b, nb);
    ring.head = at;
    ring.check = (uint16_t)(ring.head ^ ring.tail ^ CHECK);
    jrn_unlock(key);
}

void journal_put(uint8_t source, uint8_t level, const char *tag, const char *text)
{
    char head[20] = "";
    if (tag && tag[0])
        snprintf(head, sizeof head, "%.16s: ", tag);
    put((uint8_t)((source & META_SRC) | (level << 1 & META_LEVEL)), platform_millis(), head, (uint32_t)strlen(head), text,
        (uint32_t)strlen(text));
}

void journal_put_aged(uint8_t source, uint8_t level, const char *text, uint32_t age_ms)
{
    put((uint8_t)((source & META_SRC) | (level << 1 & META_LEVEL)), platform_millis() - age_ms, text,
        (uint32_t)strlen(text), "", 0);
}

/* Lit l'entrée qui commence en `at`. Retourne la position de la suivante, ou -1 si elle est abîmée. */
static int32_t entry_read(uint16_t at, uint16_t head, uint8_t *meta, uint32_t *ms, char *text)
{
    uint32_t avail = (uint32_t)(head + RING_SIZE - at) % RING_SIZE;
    if (avail < E_HDR)
        return -1;
    uint8_t len = ring_at(at);
    if (len > JRN_TEXT_MAX || avail < E_HDR + len)
        return -1;
    *meta = ring_at((uint16_t)(at + 1u));
    *ms = ring_at((uint16_t)(at + 2u)) | (uint32_t)ring_at((uint16_t)(at + 3u)) << 8 |
          (uint32_t)ring_at((uint16_t)(at + 4u)) << 16 | (uint32_t)ring_at((uint16_t)(at + 5u)) << 24;
    for (uint32_t i = 0; i < len; i++)
        text[i] = (char)ring_at((uint16_t)(at + E_HDR + i));
    text[len] = 0;
    if (entry_sum(len, *meta, *ms, (const uint8_t *)text, len, NULL, 0) != ring_at((uint16_t)(at + 6u)))
        return -1;
    return (int32_t)((at + E_HDR + len) % RING_SIZE);
}

void journal_early_init(void)
{
    memset(&stats, 0, sizeof stats);
    bool ok = ring.magic == RING_MAGIC && ring.head < RING_SIZE && ring.tail < RING_SIZE &&
              ring.check == (uint16_t)(ring.head ^ ring.tail ^ CHECK);
    /* Ce qui reste d'avant le redémarrage : chaque ligne est contrôlée, et marquée, car son instant
     * se comptait sur une horloge qui vient de repartir de zéro. À la première ligne abîmée, on
     * s'arrête là. */
    uint16_t at = ring.tail;
    while (ok && at != ring.head) {
        static char text[JRN_TEXT_MAX + 1];
        uint8_t meta;
        uint32_t ms;
        int32_t next = entry_read(at, ring.head, &meta, &ms, text);
        if (next < 0)
            break;
        if (!(meta & META_OLD)) {
            meta |= META_OLD;
            ring.data[(at + 1u) % RING_SIZE] = meta;
            ring.data[(at + 6u) % RING_SIZE] = entry_sum((uint8_t)strlen(text), meta, ms, (const uint8_t *)text,
                                                         (uint32_t)strlen(text), NULL, 0);
        }
        stats.recovered++;
        at = (uint16_t)next;
    }
    if (!ok) {
        ring.tail = 0;
        at = 0;
        stats.recovered = 0;
    }
    ring.magic = RING_MAGIC;
    ring.head = at;
    ring.dropped = 0;
    ring.check = (uint16_t)(ring.head ^ ring.tail ^ CHECK);
}

/* ---------------------------------------------------------------- flash */

#define JRN_MAGIC 0x314E524Au        /* « JRN1 » */

typedef struct {
    uint32_t magic;
    uint32_t seq;
    uint32_t spare;                  /* 0xFFFFFFFF */
    uint32_t crc;                    /* CRC-32 de magic et seq */
} block_hdr_t;

static struct {
    bool ok;                         /* la flash répond et l'anneau est lu */
    bool ahead;                      /* le bloc suivant est effacé, prêt à recevoir la suite */
    bool mend;                       /* le dernier bloc finit sans retour à la ligne (coupure de courant) */
    uint8_t errors;                  /* échecs de suite */
    uint32_t first, last, fill;
} fl;

static uint32_t block_addr(uint32_t seq)
{
    return JRN_BASE + (seq % JRN_BLOCKS) * JRN_BLOCK;
}

static bool hdr_valid(uint32_t seq)
{
    block_hdr_t h;
    return seq && extflash_read(block_addr(seq), &h, sizeof h) && h.magic == JRN_MAGIC && h.seq == seq &&
           h.crc == bl_crc32(0, (const uint8_t *)&h, 8);
}

static uint8_t page[4096];           /* tâche du journal seulement */

/* Fin du texte du bloc `seq` : après le dernier octet écrit, arrondie à une position paire */
static uint32_t find_end(uint32_t seq, bool *mend)
{
    *mend = false;
    for (uint32_t top = JRN_CAP; top;) {
        uint32_t n = top % sizeof page ? top % sizeof page : sizeof page;
        if (n > top)
            n = top;
        if (!extflash_read(block_addr(seq) + JRN_HDR + top - n, page, n))
            return JRN_CAP;          /* illisible : on n'y écrit plus, le bloc suivant prendra la suite */
        for (uint32_t i = n; i; i--)
            if (page[i - 1] != 0xFF) {
                *mend = page[i - 1] != '\n';
                return (top - n + i + 1u) & ~1u;
            }
        top -= n;
    }
    return 0;
}

static void scan(void)
{
    memset(&fl, 0, sizeof fl);
    if (!extflash_open())
        return;
    uint32_t last = 0;
    for (uint32_t i = 0; i < JRN_BLOCKS; i++) {
        block_hdr_t h;
        if (!extflash_read(JRN_BASE + i * JRN_BLOCK, &h, sizeof h))
            return;
        if (h.magic == JRN_MAGIC && h.seq && h.seq % JRN_BLOCKS == i && h.crc == bl_crc32(0, (const uint8_t *)&h, 8) &&
            h.seq > last)
            last = h.seq;
    }
    uint32_t first = last;
    while (first > 1 && last - (first - 1) < JRN_BLOCKS && hdr_valid(first - 1))
        first--;
    bool mend = false;
    uint32_t fill = last ? find_end(last, &mend) : 0;
    uint32_t key = jrn_lock();
    fl.first = first;
    fl.last = last;
    fl.fill = fill;
    fl.mend = mend && fill < JRN_CAP;
    fl.ok = true;
    jrn_unlock(key);
    stats.flash = true;
}

static void flash_failed(void)
{
    stats.flash_errors++;
    if (++fl.errors >= 3) {
        /* Trois échecs de suite : on arrête d'y écrire, le reste du poste continue sans journal */
        uint32_t key = jrn_lock();
        fl.ok = false;
        jrn_unlock(key);
        stats.flash = false;
    }
}

/* Prépare le bloc qui suivra le plus récent : effacé s'il ne l'est pas. Quand l'anneau est plein,
 * c'est le plus ancien qui disparaît. */
static bool make_ahead(void)
{
    if (fl.ahead)
        return true;
    uint32_t next = fl.last + 1;
    bool blank = true;
    for (uint32_t off = 0; off < JRN_BLOCK && blank; off += sizeof page) {
        if (!extflash_read(block_addr(next) + off, page, sizeof page))
            return false;
        for (uint32_t i = 0; i < sizeof page && blank; i++)
            blank = page[i] == 0xFF;
    }
    if (!blank) {
        uint32_t key = jrn_lock();
        if (fl.last && next - fl.first >= JRN_BLOCKS)
            fl.first = next - JRN_BLOCKS + 1;
        jrn_unlock(key);
        if (!extflash_erase(block_addr(next), EXTFLASH_ERASE_128K))
            return false;
    }
    fl.ahead = true;
    return true;
}

static bool open_next(void)
{
    if (!make_ahead())
        return false;
    uint32_t seq = fl.last + 1;
    block_hdr_t h = {.magic = JRN_MAGIC, .seq = seq, .spare = 0xFFFFFFFFu};
    h.crc = bl_crc32(0, (const uint8_t *)&h, 8);
    if (!extflash_write(block_addr(seq), &h, sizeof h) || !hdr_valid(seq)) {
        fl.ahead = false;            /* à refaire : effacement compris */
        return false;
    }
    uint32_t key = jrn_lock();
    fl.last = seq;
    fl.fill = 0;
    if (!fl.first || seq - fl.first >= JRN_BLOCKS)
        fl.first = fl.first ? seq - JRN_BLOCKS + 1 : seq;
    jrn_unlock(key);
    fl.ahead = false;
    fl.mend = false;
    return true;
}

/* Ajoute `n` octets (pair) à la suite du journal */
static bool append(const uint8_t *buf, uint32_t n)
{
    while (n) {
        if (!fl.last || fl.fill >= JRN_CAP) {
            if (!open_next())
                return false;
        }
        uint32_t k = JRN_CAP - fl.fill;
        if (k > n)
            k = n;
        if (!extflash_write(block_addr(fl.last) + JRN_HDR + fl.fill, buf, k))
            return false;
        uint32_t key = jrn_lock();
        fl.fill += k;
        jrn_unlock(key);
        buf += k;
        n -= k;
    }
    return true;
}

bool journal_state(journal_state_t *s)
{
    uint32_t key = jrn_lock();
    bool ok = fl.ok;
    s->first = fl.first;
    s->last = fl.last;
    s->fill = fl.fill;
    jrn_unlock(key);
    return ok;
}

int journal_read(uint32_t seq, uint32_t off, uint8_t *buf, uint32_t max, uint32_t *len)
{
    journal_state_t s;
    *len = 0;
    if (!journal_state(&s) || !s.last || seq < s.first || seq > s.last)
        return JRN_ABSENT;
    *len = seq == s.last ? s.fill : JRN_CAP;
    off &= ~1u;
    if (off >= *len || !max)
        return 0;
    uint32_t n = *len - off < max ? *len - off : max;
    int r = extflash_read_try(block_addr(seq) + JRN_HDR + off, buf, (n + 1u) & ~1u, 0);
    return r < 0 ? JRN_BUSY : r ? (int)n : JRN_ABSENT;
}

void journal_stats(journal_stats_t *s)
{
    *s = stats;
    s->dropped += ring.dropped;
}

/* ---------------------------------------------------------------- mise en forme */

/* Écart entre l'horloge (UTC, en millisecondes) et platform_millis(). Gardé d'un rangement à l'autre
 * tant qu'il ne bouge pas de plus d'une seconde et demie : l'horloge ne donne que des secondes
 * entières, et le recalculer à chaque fois ferait reculer l'heure entre deux lignes. Il change quand
 * l'heure est réglée, et après chaque veille, où platform_millis() s'arrête. */
static int64_t clock_gap;
static bool clock_known;

static void clock_sample(void)
{
    clock_known = clock_is_set();
    if (!clock_known)
        return;
    int64_t gap = clock_utc() * 1000 - (int64_t)platform_millis();
    int64_t d = gap - clock_gap;
    if (d > 1500 || d < -1500)
        clock_gap = gap;
}

static const char LEVELS[] = "EWI?";

/* Met une ligne en forme dans `out` (JRN_LINE_MAX octets) ; retourne sa longueur, toujours paire */
#define JRN_LINE_MAX (JRN_TEXT_MAX + 64u)
static uint32_t format(char *out, uint8_t meta, uint32_t ms, const char *text)
{
    int n;
    uint32_t now = platform_millis();
    if (meta & META_OLD)
        ms = now;                    /* son instant est perdu : celui où elle est retrouvée */
    if (clock_known) {
        int64_t t = clock_gap + (int64_t)now - (int64_t)(uint32_t)(now - ms);
        struct tm tm;
        clock_local(t / 1000, &tm);
        n = snprintf(out, JRN_LINE_MAX, "%04d-%02d-%02d %02d:%02d:%02d.%03d", tm.tm_year + 1900, tm.tm_mon + 1,
                     tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, (int)(t % 1000));
    } else {
        n = snprintf(out, JRN_LINE_MAX, "---------- +%07lu.%03u", (unsigned long)(ms / 1000u), (unsigned)(ms % 1000u));
    }
    n += snprintf(out + n, JRN_LINE_MAX - (size_t)n, " %c %c %s", meta & META_SRC ? 'M' : 'R',
                  LEVELS[(meta & META_LEVEL) >> 1], meta & META_OLD ? "[avant le redémarrage] " : "");
    for (const char *p = text; *p && n < (int)JRN_LINE_MAX - 3; p++) {
        unsigned char c = (unsigned char)*p;
        out[n++] = c < 0x20 ? ' ' : c >= 0xF8 ? '?' : (char)c;   /* ni commande, ni octet d'une flash effacée */
    }
    if (!(n & 1))
        out[n++] = ' ';
    out[n++] = '\n';
    return (uint32_t)n;
}

/* ---------------------------------------------------------------- tâche */

/* Trop de traces à la fois : chaque source a droit à une rafale, puis à une ligne par seconde. Une
 * boucle qui s'emballe ne doit pas effacer en une heure des semaines de journal. */
#define BURST 300u
#define REFILL_MS 1000u
static struct {
    uint32_t tokens, stamp, cut;     /* jetons, instant du dernier, lignes écartées */
    char last[JRN_TEXT_MAX + 1];     /* dernière ligne écrite, pour ne pas la répéter */
    uint8_t last_meta;
    uint32_t repeats, repeat_since;
} src[2];

static uint8_t out[1024];
static uint32_t out_len;
static bool started;
static volatile bool sync_asked, working;
static void *task_handle;

static bool out_flush(void)
{
    if (!out_len)
        return true;
    bool ok = !fl.ok || append(out, out_len);
    if (fl.ok && !ok)
        flash_failed();
    else
        fl.errors = 0;
    out_len = 0;
    return ok;
}

static void out_line(uint8_t meta, uint32_t ms, const char *text)
{
    char line[JRN_LINE_MAX];
    uint32_t n = format(line, meta, ms, text);
    if (out_len + n > sizeof out)
        out_flush();
    memcpy(out + out_len, line, n);
    out_len += n;
    stats.lines++;
}

static void note(uint8_t source, uint32_t ms, const char *fmt, unsigned long v)
{
    char text[96];
    snprintf(text, sizeof text, fmt, v);
    out_line((uint8_t)(source | JRN_WARN << 1), ms, text);
}

/* Une ligne sortie du tampon : limitée, dédoublonnée, puis mise en forme */
static void take(uint8_t meta, uint32_t ms, const char *text)
{
    unsigned s = meta & META_SRC;
    uint32_t now = platform_millis();
    uint32_t gain = (now - src[s].stamp) / REFILL_MS;
    if (gain) {
        src[s].tokens = src[s].tokens + gain > BURST ? BURST : src[s].tokens + gain;
        src[s].stamp += gain * REFILL_MS;
    }
    if (!src[s].tokens) {
        src[s].cut++;
        stats.limited++;
        return;
    }
    if (src[s].cut) {
        note((uint8_t)s, ms, "journal: %lu lignes écartées (trop de traces à la fois)", src[s].cut);
        src[s].cut = 0;
    }
    if (!(meta & META_OLD) && meta == src[s].last_meta && !strcmp(text, src[s].last)) {
        if (!src[s].repeats++)
            src[s].repeat_since = now;
        return;
    }
    if (src[s].repeats) {
        note((uint8_t)s, ms, "journal: ligne précédente répétée %lu fois", src[s].repeats);
        src[s].repeats = 0;
    }
    src[s].tokens--;
    snprintf(src[s].last, sizeof src[s].last, "%s", text);
    src[s].last_meta = meta;
    out_line(meta, ms, text);
}

/* Range en flash tout ce que le tampon contient */
static void drain(void)
{
    uint32_t key = jrn_lock();
    uint16_t at = ring.tail, head = ring.head;
    uint16_t dropped = ring.dropped;
    ring.dropped = 0;
    jrn_unlock(key);
    clock_sample();
    if (fl.ok && fl.mend && fl.fill + 2 <= JRN_CAP) {
        /* le journal finissait au milieu d'une ligne : la suite commence à la ligne */
        memcpy(out, " \n", 2);
        out_len = 2;
    }
    fl.mend = false;
    bool broken = false;
    while (at != head) {
        static char text[JRN_TEXT_MAX + 1];
        uint8_t meta;
        uint32_t ms;
        int32_t next = entry_read(at, head, &meta, &ms, text);
        if (next < 0) {
            broken = true;           /* tampon abîmé : ce qui suit ne se lit plus */
            at = head;
            break;
        }
        take(meta, ms, text);
        at = (uint16_t)next;
    }
    uint32_t now = platform_millis();
    for (unsigned s = 0; s < 2; s++)
        if (src[s].repeats && now - src[s].repeat_since > 60000u) {
            note((uint8_t)s, now, "journal: ligne précédente répétée %lu fois", src[s].repeats);
            src[s].repeats = 0;
            src[s].last[0] = 0;
        }
    if (dropped) {
        stats.dropped += dropped;
        note(JRN_RADIO, now, "journal: %lu lignes perdues (mémoire du journal pleine)", dropped);
    }
    if (broken)
        out_line(JRN_RADIO | JRN_WARN << 1, now, "journal: tampon abîmé, des lignes sont perdues");
    out_flush();
    key = jrn_lock();
    ring.tail = at;
    ring.check = (uint16_t)(ring.head ^ ring.tail ^ CHECK);
    jrn_unlock(key);
}

/* Un tour de la tâche : retourne true s'il reste à faire tout de suite. (Appelé tel quel par le banc
 * tests/journal, qui n'a pas de tâches.) */
bool journal_step(void);
bool journal_step(void)
{
    if (!started) {
        started = true;
        for (unsigned s = 0; s < 2; s++) {
            src[s].tokens = BURST;
            src[s].stamp = platform_millis();
        }
        scan();
    }
    working = true;
    if (ring.head != ring.tail || ring.dropped)
        drain();
    /* Entre deux rangements : le bloc suivant est préparé d'avance, pour que le changement de bloc
     * n'attende pas un effacement. (Toujours « au travail » : la veille n'arrête pas le processeur au
     * milieu d'un effacement, journal_sync l'attend.) */
    if (fl.ok && fl.last && !fl.ahead && fl.fill > JRN_CAP / 2)
        if (!make_ahead())
            flash_failed();
    sync_asked = false;
    working = false;
    return ring.head != ring.tail;
}

static void journal_task(void *arg)
{
    (void)arg;
    for (;;) {
        if (!journal_step())
            jrn_task_wait(sync_asked ? 0 : ring_used() > RING_SIZE / 4 ? 20 : 1000);
    }
}

void journal_start(void)
{
    task_handle = jrn_task_create(journal_task);
}

void journal_sync(uint32_t ms)
{
    if (!task_handle || !jrn_in_task())
        return;
    sync_asked = true;
    jrn_task_wake(task_handle);
    for (uint32_t t = 0; t < ms && (sync_asked || working || ring.head != ring.tail); t += 5)
        jrn_sleep(5);
}

#ifdef JOURNAL_BANC
/* Pour le banc tests/journal : un redémarrage du programme (la mémoire vive garde ou non son
 * contenu, au choix du banc, qui a accès au tampon) */
void journal_banc_reboot(void)
{
    memset(&fl, 0, sizeof fl);
    memset(src, 0, sizeof src);
    memset(&stats, 0, sizeof stats);
    out_len = 0;
    started = false;
    sync_asked = working = false;
    clock_gap = 0;
    clock_known = false;
}

void *journal_banc_ring(size_t *size)
{
    *size = sizeof ring;
    return &ring;
}
#endif
