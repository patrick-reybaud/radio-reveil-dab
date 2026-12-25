/* Journal du poste, essayé sur Mac.
 *
 * D'un côté le vrai code de la radio (storage/journal.c : tampon en mémoire vive, rangement en flash
 * externe, relecture ; bt/jrnlink.c : traces du module reçues, journal rendu à la page), de l'autre
 * la vraie logique du module (esp32/main/jrncat.c : ses traces, la demande d'un morceau, l'état).
 * Entre les deux, une liaison qui a les règles de la vraie : un paquet dans chaque sens par échange,
 * 47 caractères par message, des files de 8 et de 16, un acquittement qui ne dit le sort d'un paquet
 * qu'un échange plus tard — et qui perd des paquets quand on le lui demande. Dessous, une flash
 * externe simulée (effacement par blocs, écriture qui ne fait que baisser des bits) que l'on peut
 * mettre en panne ou couper au milieu d'une écriture.
 *
 * Ce qui est vérifié : aucune ligne ne se perd ni ne se double, quel que soit le taux de perte de la
 * liaison ; le journal survit aux redémarrages et aux coupures de courant, et dit ce qu'il a perdu
 * quand il perd ; les lignes d'avant un arrêt sur erreur sont retrouvées ; un poste sans flash, ou
 * dont la flash lâche, continue de marcher.
 */
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "btlink.h"
#include "btlink_flux.h"
#include "clock.h"
#include "extflash.h"
#include "journal.h"
#include "jrncat.h"
#include "jrnlink.h"
#include "platform.h"

bool journal_step(void);
void journal_banc_reboot(void);
void *journal_banc_ring(size_t *size);

static int verbose, fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); fails++; } } while (0)

/* ---------------------------------------------------------------- temps et horloge */

static uint32_t now_ms = 5000;
static bool clock_set_ = true;
static int64_t utc0 = 1798203600;      /* 2026-12-25 13:00:00 UTC, soit 14 h à Paris */

uint32_t platform_millis(void) { return now_ms; }
uint32_t platform_uptime_ms(void) { return now_ms; }
bool clock_is_set(void) { return clock_set_; }
int64_t clock_utc(void) { return utc0 + now_ms / 1000; }
void clock_local(int64_t utc, struct tm *out)
{
    time_t t = (time_t)(utc + 3600);    /* hiver : UTC + 1 */
    gmtime_r(&t, out);
}

/* ---------------------------------------------------------------- flash externe simulée */

#define FLASH_SIZE (128u * 1024u * 1024u)
#define BLK 0x20000u
static uint8_t *blocks[FLASH_SIZE / BLK];
static bool flash_dead;
static int fail_write_in = -1;      /* la n-ième écriture à venir échoue ; -1 : aucune */
static int fail_all_writes;         /* toutes échouent */
static long cut_in = -1;            /* coupure de courant après ce nombre d'octets écrits ; -1 : aucune */
static bool cut_on_erase;           /* coupure au milieu du prochain effacement */
static int busy_reads;
static unsigned erases, writes, outside;

static uint8_t *blk(uint32_t addr)
{
    uint8_t **b = &blocks[addr / BLK];
    if (!*b) {
        *b = malloc(BLK);
        memset(*b, 0xFF, BLK);
    }
    return *b;
}

static void touch(uint32_t addr, uint32_t n)
{
    if (addr < JRN_BASE || addr + n > JRN_BASE + JRN_BLOCKS * JRN_BLOCK)
        outside++;                  /* le journal ne doit jamais sortir de sa zone */
}

bool extflash_open(void) { return !flash_dead; }

bool extflash_read(uint32_t addr, void *buf, uint32_t n)
{
    if (flash_dead || addr > FLASH_SIZE || n > FLASH_SIZE - addr)
        return false;
    for (uint32_t i = 0; i < n; i++)
        ((uint8_t *)buf)[i] = blocks[(addr + i) / BLK] ? blocks[(addr + i) / BLK][(addr + i) % BLK] : 0xFF;
    return true;
}

int extflash_read_try(uint32_t addr, void *buf, uint32_t n, uint32_t wait_ms)
{
    (void)wait_ms;
    CHECK(!(n & 1u) && !(addr & 1u));
    if (busy_reads > 0) {
        busy_reads--;
        return -1;
    }
    return extflash_read(addr, buf, n) ? 1 : 0;
}

bool extflash_write(uint32_t addr, const void *buf, uint32_t n)
{
    CHECK(!(n & 1u) && !(addr & 1u));       /* deux puces en parallèle : adresses et longueurs paires */
    writes++;
    touch(addr, n);
    if (flash_dead || addr > FLASH_SIZE || n > FLASH_SIZE - addr)
        return false;
    if (fail_all_writes || (fail_write_in >= 0 && fail_write_in-- == 0))
        return false;
    for (uint32_t i = 0; i < n; i++) {
        if (cut_in == 0) {
            flash_dead = true;      /* plus de courant : le reste n'est pas écrit */
            cut_in = -1;
            return false;
        }
        if (cut_in > 0)
            cut_in--;
        blk(addr + i)[(addr + i) % BLK] &= ((const uint8_t *)buf)[i];
    }
    return true;
}

bool extflash_erase(uint32_t addr, extflash_erase_t size)
{
    uint32_t n = size == EXTFLASH_ERASE_8K ? 0x2000u : BLK;
    erases++;
    touch(addr & ~(n - 1u), n);
    if (flash_dead || addr > FLASH_SIZE - n)
        return false;
    addr &= ~(n - 1u);
    if (cut_on_erase) {
        /* Effacement interrompu : une partie du bloc est effacée, le reste est dans un état quelconque */
        cut_on_erase = false;
        memset(blk(addr) + addr % BLK, 0xFF, n / 3);
        for (uint32_t i = n / 3; i < n / 2; i++)
            blk(addr)[addr % BLK + i] |= 0x5A;
        flash_dead = true;
        return false;
    }
    memset(blk(addr) + addr % BLK, 0xFF, n);
    return true;
}

void extflash_read_id(uint8_t id[6]) { memset(id, 0, 6); }

static void flash_wipe(void)
{
    for (unsigned i = 0; i < FLASH_SIZE / BLK; i++) {
        free(blocks[i]);
        blocks[i] = NULL;
    }
    flash_dead = false;
    fail_write_in = -1;
    fail_all_writes = 0;
    cut_in = -1;
    cut_on_erase = false;
    busy_reads = 0;
}

/* ---------------------------------------------------------------- démarrages */

/* Redémarrage du programme ; `ram` : la mémoire vive a-t-elle gardé son contenu ? (non après une
 * coupure de courant) */
static void reboot(bool ram)
{
    size_t size;
    void *ring = journal_banc_ring(&size);
    if (!ram)
        for (size_t i = 0; i < size; i++)
            ((uint8_t *)ring)[i] = (uint8_t)rand();
    flash_dead = false;
    journal_banc_reboot();
    journal_early_init();
}

static void fresh(void)
{
    flash_wipe();
    now_ms = 5000;
    clock_set_ = true;
    reboot(false);
}

static void settle(void)
{
    for (int i = 0; i < 50 && journal_step(); i++) {
    }
}

/* ---------------------------------------------------------------- lecture du journal entier */

static char *all;                   /* tout le texte du journal, du plus ancien bloc au plus récent */
static size_t all_len;

static void read_all(void)
{
    journal_state_t s;
    free(all);
    all = NULL;
    all_len = 0;
    if (!journal_state(&s) || !s.last)
        return;
    all = malloc((size_t)(s.last - s.first + 1) * JRN_CAP + 2);
    for (uint32_t seq = s.first; seq <= s.last; seq++) {
        uint32_t off = 0, len = 0;
        for (;;) {
            uint8_t buf[4098];
            int n = journal_read(seq, off, buf, 4096, &len);
            if (n <= 0)
                break;
            for (int i = 0; i < n; i++)
                if (buf[i] != 0xFF)
                    all[all_len++] = (char)buf[i];
            off += (uint32_t)n;
        }
    }
    all[all_len] = 0;
}

static int count(const char *needle)
{
    int n = 0;
    for (const char *p = all; p && (p = strstr(p, needle)); p += strlen(needle))
        n++;
    return n;
}

/* Les lignes « <prefix><n> » pour n de `from` à `to` sont-elles toutes là, une fois chacune, dans
 * l'ordre ? Retourne le nombre de numéros manquants ; `dups`, `order` : doublons, inversions. */
static int sequence(const char *prefix, int from, int to, int *dups, int *order)
{
    int span = to - from + 1, missing = 0, last = from - 1;
    uint8_t *seen = calloc((size_t)span, 1);
    *dups = *order = 0;
    for (const char *p = all; p && (p = strstr(p, prefix)); p += strlen(prefix)) {
        const char *d = p + strlen(prefix);
        int n = atoi(d);
        while (*d >= '0' && *d <= '9')
            d++;
        if (*d != ';' || n < from || n > to)    /* un numéro coupé (ligne interrompue) ne compte pas */
            continue;
        if (seen[n - from]++)
            (*dups)++;
        if (n < last)
            (*order)++;
        last = n;
    }
    for (int i = 0; i < span; i++)
        missing += !seen[i];
    free(seen);
    return missing;
}

/* Chaque ligne du journal a-t-elle la forme attendue ? Retourne le nombre de lignes mal formées. */
static int malformed(void)
{
    int bad = 0;
    for (const char *p = all; p && *p;) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        bool ok = n >= 29 && p[23] == ' ' && (p[24] == 'R' || p[24] == 'M') && p[25] == ' ' && strchr("EWI", p[26]) &&
                  p[27] == ' ' && (p[4] == '-' || p[0] == '-') && e;
        if (n && !ok) {
            if (verbose)
                printf("    ligne mal formée : %.*s\n", (int)(n > 100 ? 100 : n), p);
            bad++;
        }
        p = e ? e + 1 : p + n;
    }
    return bad;
}

/* ---------------------------------------------------------------- liaison simulée */

#define RADIO_Q 8
#define MODULE_Q 16
static char radio_q[RADIO_Q][BL_MSG_MAX], module_q[MODULE_Q][BL_MSG_MAX];
static int radio_qn, module_qn;
static unsigned too_long;

bool btlink_send(const char *text)
{
    if (strlen(text) > BL_MSG_MAX - 1)
        too_long++;
    if (radio_qn >= RADIO_Q)
        return false;
    snprintf(radio_q[radio_qn++], BL_MSG_MAX, "%s", text);
    return true;
}

static void link_event(const char *fmt, ...)
{
    va_list ap;
    if (module_qn >= MODULE_Q)
        return;
    va_start(ap, fmt);
    vsnprintf(module_q[module_qn++], BL_MSG_MAX, fmt, ap);
    va_end(ap);
}

/* État du poste : ce que rendrait app/etat.c */
static int etat_items = 15;
bool etat_item(int i, char *key, size_t key_size, char *value, size_t value_size)
{
    if (i >= etat_items)
        return false;
    snprintf(key, key_size, "cle%d", i);
    snprintf(value, value_size, i == 3 ? "Écoute « %d » \\ \"oui\"" : i == 5 ? "%d une valeur bien trop longue pour tenir dans un message de la liaison" : "valeur %d", i);
    return true;
}

typedef struct {
    uint8_t seq, ack, flags;
    char msg[BL_MSG_MAX];
    uint8_t zone[BL_PCM_BYTES];
} pkt_t;

static struct {
    /* radio */
    uint8_t r_tx, r_rx, r_peer_ack;
    bool r_prev;
    /* module */
    uint8_t m_tx, m_rx, m_peer_ack;
    pkt_t m_pkt;                    /* son paquet, préparé après l'échange précédent */
    jrncat_ring_t ring;             /* sa mémoire qui survit aux redémarrages */
    jrncat_t cat;
    jrncat_piece_t piece;
    bool piece_on;
    jrncat_state_t state;
    bool state_got;
    jrncat_etat_t etat;
    bool etat_on;
    bool muted;                     /* le module n'envoie pas ses traces (essais du journal seul) */
    /* pertes, en pour mille */
    int loss_to_radio, loss_to_module;
    unsigned exchanges, lost;
} lk;

static bool drop(int per_mille)
{
    return per_mille && rand() % 1000 < per_mille;
}

static void module_build(void)
{
    pkt_t *p = &lk.m_pkt;
    memset(p, 0, sizeof *p);
    p->seq = ++lk.m_tx;
    p->ack = lk.m_rx;
    if (!lk.muted && jrncat_fill(&lk.cat, p->zone, p->seq, now_ms + 777))   /* son horloge n'est pas celle de la radio */
        p->flags = BL_FLAG_LOG;
    if (module_qn) {
        memcpy(p->msg, module_q[0], BL_MSG_MAX);
        memmove(module_q[0], module_q[1], (size_t)(--module_qn) * BL_MSG_MAX);
    }
}

static void module_command(const char *m)
{
    jrncat_state_t s;
    if (jrncat_state_msg(m, &s)) {
        lk.state = s;
        lk.state_got = true;
    } else if (lk.piece_on && jrncat_piece_msg(&lk.piece, m)) {
    } else if (lk.etat_on) {
        jrncat_etat_msg(&lk.etat, m);
    }
}

/* Un échange, comme le font btlink.c (radio) et link.c (module) */
static void exchange(void)
{
    pkt_t r;
    memset(&r, 0, sizeof r);
    r.seq = ++lk.r_tx;
    r.ack = lk.r_rx;
    if (jrnlink_fill(r.zone, r.seq))
        r.flags = BL_FLAG_LOG;
    if (radio_qn) {
        memcpy(r.msg, radio_q[0], BL_MSG_MAX);
        memmove(radio_q[0], radio_q[1], (size_t)(--radio_qn) * BL_MSG_MAX);
    }
    lk.exchanges++;
    /* La radio reçoit le paquet du module */
    pkt_t m = lk.m_pkt;
    if (drop(lk.loss_to_radio)) {
        lk.lost++;
        jrnlink_lost();
        lk.r_prev = false;
    } else {
        lk.r_rx = m.seq;
        bool acked = lk.r_prev && m.ack == (uint8_t)(r.seq - 1);
        jrnlink_fate((uint8_t)(r.seq - 1), acked && m.ack != lk.r_peer_ack);
        lk.r_peer_ack = m.ack;
        lk.r_prev = true;
        if (m.msg[0])
            CHECK(jrnlink_message(m.msg));
        if (m.flags & BL_FLAG_LOG)
            jrnlink_rx(m.zone);
    }
    /* Le module reçoit celui de la radio, puis prépare le suivant */
    if (drop(lk.loss_to_module)) {
        lk.lost++;
        jrncat_lost(&lk.cat);
    } else {
        lk.m_rx = r.seq;
        if ((r.flags & BL_FLAG_LOG) && lk.piece_on)
            jrncat_piece_rx(&lk.piece, r.zone);
        if (r.msg[0])
            module_command(r.msg);
        jrncat_fate(&lk.cat, (uint8_t)(lk.m_tx - 1), r.ack == (uint8_t)(lk.m_tx - 1) && r.ack != lk.m_peer_ack);
        lk.m_peer_ack = r.ack;
    }
    module_build();
    jrnlink_poll();
    now_ms += jrnlink_active() ? 4 : 100;
}

static void link_reset(int loss)
{
    memset(&lk, 0, sizeof lk);
    radio_qn = module_qn = 0;
    lk.loss_to_radio = lk.loss_to_module = loss;
    jrncat_init(&lk.cat, &lk.ring, (uint16_t)rand());
    jrnlink_link(false);
    jrnlink_link(true);
    module_build();
}

/* Redémarrage du module : sa mémoire garde (ou non) l'anneau de ses traces */
static void module_reboot(bool ram)
{
    if (!ram)
        memset(&lk.ring, 0xA7, sizeof lk.ring);
    lk.m_tx = (uint8_t)rand();
    lk.m_rx = 0;
    module_qn = 0;
    jrncat_init(&lk.cat, &lk.ring, (uint16_t)rand());
    module_build();
}

static void module_log(const char *fmt, ...)
{
    char line[300];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    jrncat_put(&lk.cat, line, strlen(line));
}

static void run(int n)
{
    for (int i = 0; i < n; i++) {
        exchange();
        journal_step();
    }
}

/* Ce que fait la page : lit un bloc en entier par morceaux. Retourne le nombre d'octets, -1 si le
 * bloc est absent, -2 si la radio ne répond pas. */
static uint8_t piece_buf[JRN_PIECE];
static uint16_t piece_id = 100;

static unsigned retries;

/* Un morceau, comme le demande le serveur du module : false si la radio n'a pas répondu à temps.
 * Les octets du journal ne se perdent pas ; un message, lui, part avec son paquet. */
static bool piece(uint32_t seq, uint32_t off)
{
    jrncat_piece_begin(&lk.piece, ++piece_id, piece_buf, sizeof piece_buf);
    lk.piece_on = true;
    link_event("JRN GET %u %lu %lu", piece_id, (unsigned long)seq, (unsigned long)off);
    int idle = 0;
    uint32_t got = 0;
    while (!jrncat_piece_done(&lk.piece) && idle < 120) {
        exchange();
        idle = lk.piece.got != got ? 0 : idle + 1;
        got = lk.piece.got;
    }
    lk.piece_on = false;
    return jrncat_piece_done(&lk.piece) && !lk.piece.broken;
}

static long download(uint32_t seq, char *dst)
{
    long total = 0;
    for (uint32_t off = 0;;) {
        int tries = 0;
        while (!piece(seq, off) && ++tries < 12)
            retries++;              /* la page redemande le même morceau */
        if (tries >= 12)
            return -2;
        if (lk.piece.err)
            return -1;
        memcpy(dst + total, piece_buf, lk.piece.got);
        total += lk.piece.got;
        off += lk.piece.got;
        if (off >= lk.piece.len)
            return total;
    }
}

/* ---------------------------------------------------------------- essais */

static void test_format(void)
{
    printf("Mise en forme des lignes\n");
    fresh();
    journal_put(JRN_RADIO, JRN_INFO, "bt", "liaison établie");
    now_ms += 1234;
    journal_put(JRN_RADIO, JRN_ERR, "faute", "arrêt sur faute : pc=08012345");
    journal_put(JRN_MODULE, JRN_WARN, NULL, "wifi: réseau injoignable");
    journal_put(JRN_RADIO, JRN_INFO, "x", "commande \x01\x02 et octet \xFF interdits");
    now_ms = 7000;                      /* l'horloge ne donne que des secondes entières : lue à une seconde ronde */
    settle();
    read_all();
    CHECK(all && strstr(all, "2026-12-25 14:00:05.000 R I bt: liaison établie"));
    CHECK(all && strstr(all, "2026-12-25 14:00:06.234 R E faute: arrêt sur faute : pc=08012345"));
    CHECK(all && strstr(all, " M W wifi: réseau injoignable"));
    CHECK(all && strstr(all, "commande    et octet ? interdits"));
    CHECK(all_len % 2 == 0 && malformed() == 0);
    /* chaque ligne a un nombre pair d'octets : la flash ne s'écrit que par paires */
    for (const char *p = all; p && *p;) {
        const char *e = strchr(p, '\n');
        CHECK(e && (e - p + 1) % 2 == 0);
        p = e ? e + 1 : p + strlen(p);
    }
    /* Horloge non réglée : secondes depuis le démarrage */
    fresh();
    clock_set_ = false;
    now_ms = 123456;
    journal_put(JRN_RADIO, JRN_INFO, "main", "sans heure");
    settle();
    read_all();
    CHECK(all && strstr(all, "---------- +0000123.456 R I main: sans heure"));
    CHECK(malformed() == 0);
    /* L'heure arrive : les lignes suivantes sont datées */
    clock_set_ = true;
    now_ms += 2000;
    journal_put(JRN_RADIO, JRN_INFO, "clock", "heure réglée");
    settle();
    read_all();
    CHECK(all && strstr(all, "2026-12-25 14:02:05.000 R I clock: heure réglée"));
    /* Ligne trop longue : coupée, jamais de débordement */
    char big[600];
    memset(big, 'x', sizeof big - 1);
    big[sizeof big - 1] = 0;
    journal_put(JRN_RADIO, JRN_INFO, "long", big);
    settle();
    read_all();
    CHECK(malformed() == 0 && count("long: xxxx") == 1);
    /* L'heure ne recule pas d'une ligne à l'autre, même rangées en plusieurs fois */
    fresh();
    for (int i = 0; i < 400; i++) {
        journal_put(JRN_RADIO, JRN_INFO, "t", "tic");
        now_ms += 37;
        if (i % 7 == 0)
            journal_step();
        journal_put(JRN_RADIO, JRN_INFO, "t", "tac");
        now_ms += 91;
    }
    settle();
    read_all();
    char prev[24] = "";
    int back = 0;
    for (const char *p = all; p && *p;) {
        if (strncmp(p, prev, 23) < 0)
            back++;
        memcpy(prev, p, 23);
        const char *e = strchr(p, '\n');
        p = e ? e + 1 : p + strlen(p);
    }
    CHECK(back == 0);
}

static void test_blocks(void)
{
    printf("Blocs, anneau plein, redémarrages\n");
    fresh();
    journal_state_t s;
    CHECK(!journal_state(&s));          /* rien tant que la tâche n'a pas lu la flash */
    settle();
    CHECK(journal_state(&s) && s.last == 0);
    /* 6 000 lignes : plusieurs blocs, une ligne à cheval sur chaque frontière */
    char text[120];
    int n = 0;
    for (; n < 6000; n++) {
        snprintf(text, sizeof text, "ligne numéro #%d;, avec assez de texte pour remplir les blocs un peu vite", n);
        journal_put(JRN_RADIO, JRN_INFO, "essai", text);
        now_ms += 1200;                 /* sous la limite d'une ligne par seconde */
        if (n % 20 == 0)
            journal_step();
    }
    settle();
    CHECK(journal_state(&s) && s.first == 1 && s.last >= 4);
    read_all();
    int dups, order;
    CHECK(sequence("numéro #", 0, 5999, &dups, &order) == 0 && !dups && !order);
    CHECK(malformed() == 0);
    /* Redémarrage : la suite s'ajoute au bon endroit */
    uint32_t fill = s.fill, last = s.last;
    reboot(true);
    settle();
    CHECK(journal_state(&s) && s.first == 1 && s.last == last && s.fill == fill);
    for (; n < 6200; n++) {
        snprintf(text, sizeof text, "ligne numéro #%d; après redémarrage", n);
        journal_put(JRN_RADIO, JRN_INFO, "essai", text);
        now_ms += 1200;
    }
    settle();
    read_all();
    CHECK(sequence("numéro #", 0, 6199, &dups, &order) == 0 && !dups && !order);
    /* Anneau plein : les plus anciens blocs s'en vont, jamais plus de JRN_BLOCKS, rien hors de la zone */
    for (; n < 70000; n++) {
        snprintf(text, sizeof text, "ligne numéro #%d;, avec assez de texte pour remplir les blocs un peu vite", n);
        journal_put(JRN_RADIO, JRN_INFO, "essai", text);
        now_ms += 1200;
        if (n % 20 == 0)
            journal_step();
    }
    settle();
    CHECK(journal_state(&s) && s.last > JRN_BLOCKS && s.last - s.first + 1 <= JRN_BLOCKS && s.last - s.first + 1 >= JRN_BLOCKS - 1);
    read_all();
    const char *p = all ? strstr(all, "numéro #") : NULL;
    int oldest = p ? atoi(p + strlen("numéro #")) : -1;
    CHECK(oldest > 6200);
    CHECK(sequence("numéro #", oldest, 69999, &dups, &order) == 0 && !dups && !order);
    CHECK(outside == 0);
    if (verbose)
        printf("    blocs %lu à %lu, plus ancienne ligne gardée : #%d;, %u effacements\n", (unsigned long)s.first,
               (unsigned long)s.last, oldest, erases);
    /* Un bloc qui n'existe plus, un qui n'existe pas encore */
    uint8_t buf[66];
    uint32_t len;
    CHECK(journal_read(s.first - 1, 0, buf, 64, &len) == JRN_ABSENT);
    CHECK(journal_read(s.last + 1, 0, buf, 64, &len) == JRN_ABSENT);
    CHECK(journal_read(s.last, s.fill, buf, 64, &len) == 0 && len == s.fill);
    busy_reads = 1;
    CHECK(journal_read(s.first, 0, buf, 64, &len) == JRN_BUSY);
    CHECK(journal_read(s.first, 0, buf, 64, &len) == 64 && len == JRN_CAP);
    /* Redémarrage, anneau plein */
    uint32_t first = s.first;
    last = s.last;
    reboot(false);
    settle();
    CHECK(journal_state(&s) && s.last == last && (s.first == first || s.first == first + 1));
}

static void test_crash(void)
{
    printf("Arrêt sur erreur : les dernières lignes sont retrouvées\n");
    fresh();
    journal_put(JRN_RADIO, JRN_INFO, "main", "avant, rangée en flash");
    settle();
    /* Ces lignes restent en mémoire vive : le poste s'arrête avant que la tâche les range */
    journal_put(JRN_RADIO, JRN_INFO, "radio", "accord FRANCE INTER");
    journal_put(JRN_RADIO, JRN_ERR, "faute", "arrêt sur faute : pc=0802beef lr=0801cafe");
    reboot(true);
    now_ms = 300;                       /* l'horloge du poste repart de zéro */
    journal_put(JRN_RADIO, JRN_INFO, "main", "démarrage : radio 0.15.0");
    settle();
    read_all();
    CHECK(count("avant, rangée en flash") == 1);
    CHECK(count("R I [avant le redémarrage] radio: accord FRANCE INTER") == 1);
    CHECK(count("R E [avant le redémarrage] faute: arrêt sur faute : pc=0802beef lr=0801cafe") == 1);
    CHECK(count("démarrage : radio 0.15.0") == 1 && malformed() == 0);
    const char *a = all ? strstr(all, "pc=0802beef") : NULL, *b = all ? strstr(all, "démarrage : radio") : NULL;
    CHECK(a && b && a < b);             /* dans l'ordre : la faute, puis le démarrage */
    journal_stats_t st;
    journal_stats(&st);
    CHECK(st.recovered == 2);
    /* Deux arrêts de suite sans que rien ait pu être rangé : les lignes ne sont pas doublées */
    journal_put(JRN_RADIO, JRN_ERR, "faute", "assertion fausse : ligne 42");
    reboot(true);
    reboot(true);
    settle();
    read_all();
    CHECK(count("assertion fausse : ligne 42") == 1);
    /* Mémoire vive perdue (coupure de courant) : contenu quelconque, rien de faux n'est écrit */
    for (int i = 0; i < 200; i++) {
        journal_put(JRN_RADIO, JRN_INFO, "x", "perdue avec le courant");
        reboot(false);
        journal_put(JRN_RADIO, JRN_INFO, "main", "reparti");
        settle();
    }
    read_all();
    CHECK(count("perdue avec le courant") == 0 && malformed() == 0);
    CHECK(count("reparti") == 200);
    /* Tampon abîmé en cours de route : la ligne abîmée et les suivantes sont laissées, le journal continue */
    fresh();
    settle();
    journal_put(JRN_RADIO, JRN_INFO, "a", "saine");
    journal_put(JRN_RADIO, JRN_INFO, "b", "celle-ci sera abîmée");
    size_t size;
    uint8_t *ring = journal_banc_ring(&size);
    for (size_t i = 0; i + 4 < size; i++)
        if (!memcmp(ring + i, "abîm", 4))
            ring[i + 1] ^= 0x40;
    reboot(true);
    journal_put(JRN_RADIO, JRN_INFO, "c", "après");
    settle();
    read_all();
    CHECK(count("saine") == 1 && count("après") == 1 && malformed() == 0);
}

static void test_power_cut(void)
{
    printf("Coupures de courant en pleine écriture\n");
    char text[100];
    int total_bad = 0;
    /* À chaque position possible dans une écriture, puis au milieu d'un changement de bloc */
    for (int round = 0; round < 60; round++) {
        fresh();
        int n = 0;
        for (; n < 40; n++) {
            snprintf(text, sizeof text, "avant la coupure #%d;", n);
            journal_put(JRN_RADIO, JRN_INFO, "essai", text);
            now_ms += 1100;
        }
        settle();
        for (; n < 60; n++) {
            snprintf(text, sizeof text, "avant la coupure #%d;", n);
            journal_put(JRN_RADIO, JRN_INFO, "essai", text);
            now_ms += 1100;
        }
        cut_in = round * 13 + 1;        /* le courant part au milieu de cette écriture-là */
        settle();
        reboot(false);
        for (int k = 0; k < 30; k++) {
            snprintf(text, sizeof text, "après la coupure #%d;", k);
            journal_put(JRN_RADIO, JRN_INFO, "essai", text);
            now_ms += 1100;
        }
        settle();
        read_all();
        int dups, order;
        /* Ce qui était rangé avant la coupure est intact, ce qui suit aussi ; une seule ligne, celle
         * en cours d'écriture, peut être incomplète */
        CHECK(sequence("avant la coupure #", 0, 39, &dups, &order) == 0 && !dups && !order);
        CHECK(sequence("après la coupure #", 0, 29, &dups, &order) == 0 && !dups && !order);
        int bad = malformed();
        CHECK(bad <= 1);
        total_bad += bad;
    }
    if (verbose)
        printf("    60 coupures : %d lignes incomplètes en tout\n", total_bad);
    /* Coupure pendant l'effacement du bloc suivant, et pendant l'écriture de son en-tête */
    for (int mode = 0; mode < 2; mode++) {
        fresh();
        int n = 0;
        journal_state_t s = {0};
        while (!(journal_state(&s) && s.last == 1 && s.fill > JRN_CAP - 3000)) {
            snprintf(text, sizeof text, "remplissage du premier bloc, ligne numéro #%d;, texte de bourrage", n++);
            journal_put(JRN_RADIO, JRN_INFO, "essai", text);
            now_ms += 1100;
            if (n % 10 == 0)
                journal_step();
        }
        settle();
        if (mode == 0) {
            /* le bloc suivant porte de vieilles données : il faudra l'effacer, et le courant part à ce moment */
            memset(blk(JRN_BASE + 2 * JRN_BLOCK) + 100, 0x33, 5000);
            cut_on_erase = true;
        }
        int before = n;
        for (int k = 0; k < 60; k++) {
            snprintf(text, sizeof text, "remplissage du premier bloc, ligne numéro #%d;, texte de bourrage", n++);
            journal_put(JRN_RADIO, JRN_INFO, "essai", text);
            now_ms += 1100;
            if (mode == 1 && journal_state(&s) && s.fill > JRN_CAP - 200 && cut_in < 0 && !flash_dead)
                cut_in = 200 + 7;       /* après la fin du bloc : dans l'en-tête du suivant */
            journal_step();
        }
        reboot(false);
        for (int k = 0; k < 40; k++) {
            snprintf(text, sizeof text, "reprise #%d;", k);
            journal_put(JRN_RADIO, JRN_INFO, "essai", text);
            now_ms += 1100;
        }
        settle();
        read_all();
        int dups, order;
        CHECK(sequence("reprise #", 0, 39, &dups, &order) == 0 && !dups && !order);
        CHECK(sequence("numéro #", 0, before - 40, &dups, &order) == 0 && !dups);
        CHECK(malformed() <= 1 && outside == 0);
        CHECK(journal_state(&s) && s.last >= 1);
    }
}

static void test_flash_failures(void)
{
    printf("Flash absente ou en panne : le poste continue\n");
    /* Absente */
    fresh();
    flash_dead = true;
    journal_state_t s;
    for (int i = 0; i < 5000; i++) {
        journal_put(JRN_RADIO, JRN_INFO, "x", "sans flash");
        if (i % 50 == 0)
            journal_step();
    }
    settle();
    CHECK(!journal_state(&s));
    journal_stats_t st;
    journal_stats(&st);
    CHECK(!st.flash && writes == writes);
    uint8_t buf[66];
    uint32_t len;
    CHECK(journal_read(1, 0, buf, 64, &len) == JRN_ABSENT);
    /* Écritures qui échouent : après trois échecs de suite, le journal s'arrête ; rien ne plante */
    fresh();
    journal_put(JRN_RADIO, JRN_INFO, "x", "une");
    settle();
    CHECK(journal_state(&s) && s.last == 1);
    fail_all_writes = 1;
    for (int i = 0; i < 20; i++) {
        char t[32];
        snprintf(t, sizeof t, "échec %d", i);
        journal_put(JRN_RADIO, JRN_INFO, "x", t);
        now_ms += 1100;
        settle();
    }
    journal_stats(&st);
    CHECK(!st.flash && st.flash_errors >= 3 && !journal_state(&s));
    /* Un échec isolé : le journal continue */
    fresh();
    journal_put(JRN_RADIO, JRN_INFO, "x", "une");
    settle();
    fail_write_in = 0;
    journal_put(JRN_RADIO, JRN_INFO, "x", "deux, perdue");
    settle();
    now_ms += 1100;
    journal_put(JRN_RADIO, JRN_INFO, "x", "trois");
    settle();
    read_all();
    CHECK(journal_state(&s) && count("une") == 1 && count("trois") == 1);
}

static void test_limits(void)
{
    printf("Trop de traces : répétitions et rafales\n");
    fresh();
    settle();
    /* La même ligne mille fois : une fois, puis le compte */
    for (int i = 0; i < 1000; i++) {
        journal_put(JRN_RADIO, JRN_WARN, "bt", "paquet refusé");
        now_ms += 5;
        if (i % 40 == 0)
            journal_step();
    }
    journal_put(JRN_RADIO, JRN_INFO, "bt", "autre chose");
    settle();
    read_all();
    CHECK(count("bt: paquet refusé") == 1 && count("ligne précédente répétée 999 fois") == 1 && count("autre chose") == 1);
    /* Une répétition qui dure : le compte est écrit au bout d'une minute, sans attendre la ligne suivante */
    fresh();
    settle();
    for (int i = 0; i < 100; i++) {
        journal_put(JRN_RADIO, JRN_WARN, "bt", "toujours pareil");
        now_ms += 1000;
        journal_step();
    }
    read_all();
    CHECK(count("toujours pareil") >= 1 && count("répétée") >= 1);
    /* Une rafale de lignes toutes différentes : la rafale passe, la suite est limitée à une par seconde, et c'est dit */
    fresh();
    settle();
    char t[96];
    for (int i = 0; i < 5000; i++) {
        snprintf(t, sizeof t, "boucle folle #%d;", i);
        journal_put(JRN_RADIO, JRN_INFO, "x", t);
        now_ms += 2;
        if (i % 30 == 0)
            journal_step();
    }
    settle();
    now_ms += 5000;
    journal_put(JRN_RADIO, JRN_INFO, "x", "retour au calme");
    settle();
    read_all();
    int kept = count("boucle folle #");
    CHECK(kept >= 300 && kept < 400 && count("lignes écartées (trop de traces à la fois)") >= 1 && count("retour au calme") == 1);
    journal_stats_t st;
    journal_stats(&st);
    CHECK(st.limited == (uint32_t)(5000 - kept));
    /* Le module n'est pas privé de journal par une radio bavarde : chaque source a sa part */
    journal_put(JRN_MODULE, JRN_INFO, NULL, "wifi: relié");
    settle();
    read_all();
    CHECK(count("M I wifi: relié") == 1);
    /* Tampon plein avant que la tâche passe : les lignes en trop sont comptées */
    fresh();
    settle();
    for (int i = 0; i < 400; i++) {
        snprintf(t, sizeof t, "sans que la tâche tourne #%d;, texte de bourrage, texte de bourrage", i);
        journal_put(JRN_RADIO, JRN_INFO, "x", t);
    }
    settle();
    read_all();
    journal_stats(&st);
    CHECK(st.dropped > 0 && count("lignes perdues (mémoire du journal pleine)") == 1 && malformed() == 0);
}

static void test_module_traces(int loss)
{
    printf("Traces du module vers la radio, %d %% de paquets perdus\n", loss / 10);
    fresh();
    settle();
    link_reset(loss);
    int n = 0;
    /* Au fil de l'eau, par petites rafales, comme un module qui vit */
    for (int burst = 0; burst < 300; burst++) {
        int k = 1 + rand() % 3;
        for (int i = 0; i < k; i++, n++)
            module_log("%c (%lu) essai: trace du module #%d;", "IWE"[n % 3], (unsigned long)(now_ms + 777), n);
        run(3 + rand() % 30);
    }
    run(400);
    read_all();
    int dups, order;
    CHECK(sequence("trace du module #", 0, n - 1, &dups, &order) == 0);
    CHECK(dups == 0 && order == 0);
    CHECK(malformed() == 0 && count(" M E essai: trace du module #2;") == 1);
    CHECK(count("octets de traces perdus") == 0);
    if (verbose)
        printf("    %d lignes, %u échanges dont %u paquets perdus\n", n, lk.exchanges, lk.lost);
    /* L'heure d'une ligne est celle où le module l'a écrite, pas celle où elle arrive : une ligne
     * gardée 30 s chez lui (liaison coupée) est datée 30 s plus tôt */
    uint32_t wrote = now_ms;
    module_log("I (%lu) essai: écrite pendant que la liaison était coupée", (unsigned long)(now_ms + 777));
    lk.muted = true;
    run(300);                           /* 30 s */
    lk.muted = false;
    run(200);
    read_all();
    const char *p = all ? strstr(all, "écrite pendant que la liaison") : NULL;
    CHECK(p != NULL);
    if (p) {
        while (p > all && p[-1] != '\n')
            p--;
        struct tm tm;
        clock_local(utc0 + wrote / 1000, &tm);
        char want[24];
        snprintf(want, sizeof want, "%02d:%02d:%02d", tm.tm_hour, tm.tm_min, tm.tm_sec);
        CHECK(!strncmp(p + 11, want, 8));
    }
    /* Niveaux de mise au point : pas dans le journal. Ligne qui n'a pas la forme d'ESP-IDF : gardée telle quelle. */
    module_log("D (%lu) essai: détail de mise au point", (unsigned long)now_ms);
    module_log("V (%lu) essai: détail encore plus fin", (unsigned long)now_ms);
    module_log("une ligne écrite par printf, sans en-tête");
    module_log("\033[0;32mI (%lu) essai: ligne en couleur\033[0m", (unsigned long)(now_ms + 777));
    run(300);
    read_all();
    CHECK(count("détail de mise au point") == 0 && count("détail encore plus fin") == 0);
    CHECK(count(" M I une ligne écrite par printf, sans en-tête") == 1);
    CHECK(count(" M I essai: ligne en couleur") == 1 && malformed() == 0);
}

static void test_module_overflow(void)
{
    printf("Module bavard pendant que la liaison est coupée, puis redémarrages\n");
    fresh();
    settle();
    link_reset(20);
    int n = 0;
    for (; n < 50; n++)
        module_log("I (%lu) essai: trace du module #%d;", (unsigned long)now_ms, n);
    run(200);
    /* Liaison coupée : le module écrit plus que son anneau ne garde */
    lk.muted = true;
    int from = n;
    for (; n < from + 600; n++)
        module_log("I (%lu) essai: trace du module #%d;, avec du texte pour remplir son anneau de 12 Ko", (unsigned long)now_ms, n);
    lk.muted = false;
    run(600);
    read_all();
    int dups, order;
    int missing = sequence("trace du module #", 0, n - 1, &dups, &order);
    CHECK(missing > 100 && missing < 500 && !dups && !order);    /* les plus anciennes sont parties… */
    CHECK(count("octets de traces perdus avant d'arriver") == 1);  /* …et le journal le dit */
    CHECK(count("trace du module #649;") == 1 && malformed() == 0); /* la dernière est là, aucune ligne tronquée */
    /* Redémarrage du module, mémoire gardée : ce qui était remis ne l'est pas une seconde fois, ce
     * qui ne l'était pas arrive, avec la mention */
    int before = n;
    for (; n < before + 20; n++)
        module_log("I (%lu) essai: trace du module #%d;", (unsigned long)now_ms, n);
    run(8);                             /* une partie seulement est passée */
    for (; n < before + 40; n++)
        module_log("E (%lu) essai: trace du module #%d;", (unsigned long)now_ms, n);
    module_reboot(true);
    module_log("I (12) main: modem Bluetooth du radio-réveil");
    run(400);
    read_all();
    CHECK(sequence("trace du module #", before, n - 1, &dups, &order) == 0 && !dups && !order);
    CHECK(count("datent d'avant son redémarrage") == 1 && count("main: modem Bluetooth du radio-réveil") == 1);
    /* Redémarrage, mémoire perdue : rien de faux, et les nouvelles traces passent */
    module_reboot(false);
    module_log("I (15) main: reparti de zéro");
    run(300);
    read_all();
    CHECK(count("main: reparti de zéro") == 1 && malformed() == 0);
    /* La radio redémarre pendant que le module continue : pas de doublon, pas de trou silencieux */
    before = n;
    for (; n < before + 30; n++)
        module_log("I (%lu) essai: trace du module #%d;", (unsigned long)now_ms, n);
    run(5);
    settle();
    reboot(true);
    jrnlink_link(false);
    jrnlink_link(true);
    lk.r_prev = false;
    for (; n < before + 60; n++)
        module_log("I (%lu) essai: trace du module #%d;", (unsigned long)now_ms, n);
    run(400);
    read_all();
    missing = sequence("trace du module #", before, n - 1, &dups, &order);
    CHECK(!dups && !order && malformed() <= 1);
    /* ce qui était en vol au moment du redémarrage de la radio peut manquer : une ligne ou deux au plus */
    CHECK(missing <= 12);
}

static void test_download(int loss)
{
    printf("Lecture du journal par la page, %d %% de paquets perdus\n", loss / 10);
    fresh();
    settle();
    link_reset(loss);
    lk.muted = true;
    char text[120];
    for (int n = 0; n < 4500; n++) {
        snprintf(text, sizeof text, "ligne numéro #%d;, avec assez de texte pour remplir les blocs un peu vite", n);
        journal_put(JRN_RADIO, JRN_INFO, "essai", text);
        now_ms += 1200;
        if (n % 20 == 0)
            journal_step();
    }
    settle();
    /* État */
    lk.state_got = false;
    link_event("JRN ?");
    for (int i = 0; i < 50 && !lk.state_got; i++)
        exchange();
    journal_state_t s;
    CHECK(journal_state(&s) && lk.state_got && lk.state.ok && lk.state.first == s.first && lk.state.last == s.last &&
          lk.state.fill == s.fill && lk.state.cap == JRN_CAP);
    /* Chaque bloc, lu par la liaison, est octet pour octet celui de la flash */
    static char got[JRN_BLOCK], want[JRN_BLOCK + 2];
    unsigned before = lk.exchanges;
    for (uint32_t seq = s.first; seq <= s.last; seq++) {
        long n = download(seq, got);
        uint32_t len = seq == s.last ? s.fill : JRN_CAP;
        CHECK(n == (long)len);
        CHECK(extflash_read(JRN_BASE + (seq % JRN_BLOCKS) * JRN_BLOCK + JRN_HDR, want, len));
        CHECK(n == (long)len && !memcmp(got, want, len));
    }
    if (verbose)
        printf("    %lu blocs en %u échanges, %u paquets perdus, %u morceaux redemandés\n",
               (unsigned long)(s.last - s.first + 1), lk.exchanges - before, lk.lost, retries);
    /* Le journal grandit pendant la lecture : la suite du dernier bloc se lit à partir d'où l'on en était */
    uint32_t at = s.fill;
    journal_put(JRN_RADIO, JRN_INFO, "essai", "arrivée pendant que la page lisait");
    settle();
    bool ok = false;
    for (int i = 0; i < 12 && !ok; i++)
        ok = piece(s.last, at);
    CHECK(ok && !lk.piece.err && lk.piece.got > 30);
    piece_buf[lk.piece.got < sizeof piece_buf ? lk.piece.got : sizeof piece_buf - 1] = 0;
    CHECK(strstr((char *)piece_buf, "arrivée pendant que la page lisait") && lk.piece.len == at + lk.piece.got);
    /* À jour : rien de plus, sans erreur */
    uint32_t end = lk.piece.len;
    ok = false;
    for (int i = 0; i < 12 && !ok; i++)
        ok = piece(s.last, end);
    CHECK(ok && !lk.piece.err && lk.piece.got == 0 && lk.piece.go && lk.piece.len == end);
    /* Bloc qui n'existe pas : la page apprend lesquels existent */
    CHECK(download(s.last + 5, got) == -1 && lk.piece.first == s.first && lk.piece.last == s.last);
    CHECK(download(0, got) == -1);
    /* Flash occupée un instant (un effacement) : la lecture attend et reprend */
    busy_reads = 40;
    CHECK(download(s.first, got) == (long)JRN_CAP);
    /* Demandes sans queue ni tête : ignorées sans dommage */
    link_event("JRN GET");
    link_event("JRN GET 7");
    link_event("JRN GET x y z");
    link_event("JRN GET 9 999999999999 5");
    for (int i = 0; i < 100; i++)
        exchange();
    CHECK(download(s.first, got) == (long)JRN_CAP);
    /* Une demande abandonnée par le module (page fermée) : la radio cesse d'envoyer au bout de 5 s */
    link_event("JRN GET 4242 %lu 0", (unsigned long)s.first);
    lk.loss_to_module = 1000;           /* plus rien n'arrive au module */
    for (int i = 0; i < 3000; i++)
        exchange();
    CHECK(!jrnlink_active());
    lk.loss_to_module = loss;
    for (int i = 0; i < 50; i++)
        exchange();
    CHECK(download(s.last, got) > 0);
}

static void test_etat(void)
{
    printf("État du poste rendu à la page\n");
    fresh();
    settle();
    link_reset(0);
    lk.muted = true;
    for (int round = 0; round < 3; round++) {
        etat_items = round == 2 ? 0 : 15;
        jrncat_etat_begin(&lk.etat);
        lk.etat_on = true;
        link_event("ETAT ?");
        for (int i = 0; i < 600 && !lk.etat.done; i++)
            exchange();
        CHECK(lk.etat.done && lk.etat.n == etat_items);
        if (verbose)
            printf("    %s\n", lk.etat.json);
        CHECK(lk.etat.json[0] == '{' && lk.etat.json[lk.etat.len - 1] == '}');
        if (etat_items) {
            CHECK(strstr(lk.etat.json, "\"cle0\":\"valeur 0\",\"cle1\":\"valeur 1\""));
            /* guillemets et barres protégés, valeur trop longue coupée sans casser un caractère */
            CHECK(strstr(lk.etat.json, "\"cle3\":\"Écoute « 3 » \\\\ \\\"oui\\\"\""));
            CHECK(strstr(lk.etat.json, "\"cle5\":\"5 une valeur bien trop longue pour"));
            CHECK(strstr(lk.etat.json, "\"cle14\":\"valeur 14\"}"));
        } else {
            CHECK(!strcmp(lk.etat.json, "{}"));
        }
    }
    CHECK(too_long == 0);               /* aucun message plus long que ce que porte la liaison */
    /* Paquets perdus : un message part avec son paquet. L'état est alors incomplet ou sans fin, la
     * page le redemandera ; rien ne casse et ce qui est rendu reste du JSON entier. */
    lk.loss_to_radio = lk.loss_to_module = 200;
    etat_items = 15;
    int whole = 0;
    for (int round = 0; round < 40; round++) {
        jrncat_etat_begin(&lk.etat);
        lk.etat_on = true;
        link_event("ETAT ?");
        for (int i = 0; i < 200 && !lk.etat.done; i++)
            exchange();
        CHECK(lk.etat.json[0] == '{' && lk.etat.len < sizeof lk.etat.json && lk.etat.n <= 15);
        CHECK(!lk.etat.done || lk.etat.json[lk.etat.len - 1] == '}');
        whole += lk.etat.done && lk.etat.n == 15;
    }
    CHECK(whole >= 1);
    lk.loss_to_radio = lk.loss_to_module = 0;
    /* Un état sans fin (la radio redémarre au milieu) ne déborde pas, des messages malformés non plus */
    jrncat_etat_begin(&lk.etat);
    for (int i = 0; i < 400; i++) {
        char m[BL_MSG_MAX];
        snprintf(m, sizeof m, "ETAT = k%d %s", i, "une valeur assez longue pour remplir");
        CHECK(jrncat_etat_msg(&lk.etat, m));
    }
    CHECK(jrncat_etat_msg(&lk.etat, "ETAT = "));
    CHECK(jrncat_etat_msg(&lk.etat, "ETAT = seul"));
    CHECK(jrncat_etat_msg(&lk.etat, "ETAT =  vide"));
    CHECK(jrncat_etat_msg(&lk.etat, "ETAT FIN 3"));
    CHECK(lk.etat.done && lk.etat.len < sizeof lk.etat.json && lk.etat.json[lk.etat.len - 1] == '}');
    CHECK(!jrncat_etat_msg(&lk.etat, "SON = 1 2 trois"));
}

static void test_fuzz(void)
{
    printf("Paquets et messages quelconques\n");
    fresh();
    settle();
    link_reset(0);
    /* Zones PCM quelconques reçues par la radio et par le module : rien ne déborde (ASan veille) */
    for (int i = 0; i < 20000; i++) {
        uint8_t zone[BL_PCM_BYTES];
        for (unsigned k = 0; k < sizeof zone; k++)
            zone[k] = (uint8_t)rand();
        if (i % 3 == 0) {
            bl_log_t h = {.session = (uint16_t)(rand() % 3), .len = (uint16_t)(rand() % 1200), .offset = (uint32_t)rand() % 5000u,
                          .base = (uint32_t)rand() % 5000u, .clock = (uint32_t)rand()};
            memcpy(zone, &h, sizeof h);
        }
        jrnlink_rx(zone);
        jrncat_piece_begin(&lk.piece, (uint16_t)(rand() % 3), piece_buf, (uint32_t)(rand() % sizeof piece_buf));
        jrncat_piece_rx(&lk.piece, zone);
        char m[BL_MSG_MAX];
        static const char *heads[] = {"JRN GO ", "JRN ERR ", "JRN = ", "ETAT = ", "JRN GET ", "ETAT FIN", "JRN "};
        int n = snprintf(m, sizeof m, "%s", heads[rand() % 7]);
        for (; n < BL_MSG_MAX - 1 && rand() % 20; n++)
            m[n] = "0123456789 -absent\xC3\xA9"[rand() % 20];
        m[n] = 0;
        jrncat_state_t s;
        jrncat_state_msg(m, &s);
        jrncat_piece_msg(&lk.piece, m);
        jrncat_etat_msg(&lk.etat, m);
        jrnlink_message(m);
        if (i % 50 == 0) {
            jrnlink_poll();
            radio_qn = 0;
            journal_step();
        }
        char line[400];
        int l = rand() % (int)sizeof line;
        for (int k = 0; k < l; k++)
            line[k] = (char)(rand() % 255 + 1);
        jrncat_put(&lk.cat, line, (size_t)l);
    }
    settle();
    read_all();
    /* Le journal reste lisible : des lignes au format, quoi que le module ait envoyé */
    CHECK(malformed() == 0 && outside == 0);
}

int main(int argc, char **argv)
{
    verbose = argc > 1 && !strcmp(argv[1], "-v");
    srand(20261225);
    test_format();
    test_blocks();
    test_crash();
    test_power_cut();
    test_flash_failures();
    test_limits();
    test_module_traces(0);
    test_module_traces(50);
    test_module_traces(300);
    test_module_overflow();
    test_download(0);
    test_download(100);
    test_download(300);
    test_etat();
    test_fuzz();
    printf("\n%d contrôles, %d échec%s\n", checks, fails, fails > 1 ? "s" : "");
    return fails != 0;
}
