#include "jrnlink.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "btlink.h"
#include "btlink_flux.h"
#include "journal.h"
#include "platform.h"

/* ---------------------------------------------------------------- traces du module */

static bl_flux_rx_t in;
static char line[JRN_TEXT_MAX + 24];
static uint16_t line_len;

/* Une ligne du module, au format d'ESP-IDF : « I (12345) wifi: texte ». L'instant entre parenthèses
 * est celui de son horloge ; `clock` est cette horloge à l'envoi du paquet : la différence est l'âge
 * de la ligne. Les niveaux D et V ne sont pas gardés. */
static void module_line(char *l, uint32_t clock)
{
    size_t n = strlen(l);
    while (n && (l[n - 1] == ' ' || l[n - 1] == '\r'))
        l[--n] = 0;
    while (*l == ' ')
        l++;
    if (!*l)
        return;
    uint8_t level = JRN_INFO;
    uint32_t age = 0;
    if (l[1] == ' ' && l[2] == '(' && strchr("EWIDV", l[0])) {
        char *end;
        unsigned long ms = strtoul(l + 3, &end, 10);
        if (end > l + 3 && end[0] == ')' && end[1] == ' ') {
            if (l[0] == 'D' || l[0] == 'V')
                return;
            level = l[0] == 'E' ? JRN_ERR : l[0] == 'W' ? JRN_WARN : JRN_INFO;
            age = clock - (uint32_t)ms;
            /* Une ligne d'avant un redémarrage du module porte un instant de son ancienne horloge */
            if (age > 3600000u)
                age = 0;
            l = end + 2;
        }
    }
    while (*l == ' ')
        l++;
    if (!*l)
        return;                     /* un en-tête sans texte */
    uint32_t now = platform_millis();
    journal_put_aged(JRN_MODULE, level, l, age > now ? now : age);
}

void jrnlink_rx(const uint8_t *zone)
{
    bl_flux_in_t c;
    if (!bl_flux_rx(&in, zone, &c))
        return;
    if (c.fresh || c.lost)
        line_len = 0;               /* la ligne en cours n'aura pas sa fin */
    if (c.lost) {
        char text[64];
        snprintf(text, sizeof text, "journal: %lu octets de traces perdus avant d'arriver", (unsigned long)c.lost);
        journal_put_aged(JRN_MODULE, JRN_WARN, text, 0);
    }
    for (uint32_t i = 0; i < c.len; i++) {
        char ch = (char)c.data[i];
        if (ch == '\n') {
            line[line_len] = 0;
            module_line(line, c.clock);
            line_len = 0;
        } else if (line_len < sizeof line - 1) {
            line[line_len++] = ch;
        }
    }
}

/* ---------------------------------------------------------------- journal pour la page */

static struct {
    bool active;
    uint32_t seq, start, total;     /* bloc, position du morceau, sa taille */
    bl_flux_tx_t tx;
    uint32_t stamp;                 /* dernier progrès */
} dl;
static char reply[BL_MSG_MAX];      /* réponse à la dernière demande, à envoyer */
static bool state_due;
static int etat_next = -1, etat_count;

#define DL_STALL_MS 5000u           /* le module ne prend plus rien : il a renoncé, ou redémarré */

bool jrnlink_active(void)
{
    return dl.active;
}

static void get(unsigned id, uint32_t seq, uint32_t off)
{
    journal_state_t s = {0};
    bool ok = journal_state(&s) && s.last && seq >= s.first && seq <= s.last;
    dl.active = false;
    if (!ok) {
        snprintf(reply, sizeof reply, "JRN ERR %u absent %lu %lu", id & 0xFFFFu, (unsigned long)s.first,
                 (unsigned long)s.last);
        return;
    }
    uint32_t len = seq == s.last ? s.fill : JRN_CAP;
    off &= ~1u;
    dl.seq = seq;
    dl.start = off;
    dl.total = off >= len ? 0 : len - off < JRN_PIECE ? len - off : JRN_PIECE;
    dl.stamp = platform_millis();
    bl_flux_tx_start(&dl.tx, (uint16_t)id, 0);
    dl.active = dl.total != 0;
    snprintf(reply, sizeof reply, "JRN GO %u %lu %lu %lu %lu", id & 0xFFFFu, (unsigned long)dl.total, (unsigned long)len,
             (unsigned long)s.first, (unsigned long)s.last);
}

bool jrnlink_message(const char *msg)
{
    if (!strcmp(msg, "ETAT ?")) {
        etat_next = 0;
        etat_count = 0;
        return true;
    }
    if (strncmp(msg, "JRN ", 4))
        return false;
    if (!strcmp(msg + 4, "?")) {
        state_due = true;
    } else if (!strncmp(msg + 4, "GET ", 4)) {
        char *p;
        unsigned long id = strtoul(msg + 8, &p, 10);
        unsigned long seq = strtoul(p, &p, 10);
        char *q = p;
        unsigned long off = strtoul(p, &q, 10);
        if (q != p)
            get((unsigned)id, (uint32_t)seq, (uint32_t)off);
    }
    return true;
}

bool jrnlink_fill(uint8_t *zone, uint8_t seq)
{
    if (!dl.active)
        return false;
    if (dl.tx.base >= dl.total || platform_millis() - dl.stamp > DL_STALL_MS) {
        dl.active = false;
        return false;
    }
    if (dl.tx.next >= dl.total)
        return false;               /* tout est parti : reste à savoir si c'est arrivé */
    uint32_t n = dl.total - dl.tx.next, len;
    if (n > (uint32_t)BL_LOG_MAX)
        n = BL_LOG_MAX;
    int r = journal_read(dl.seq, dl.start + dl.tx.next, zone + sizeof(bl_log_t), n, &len);
    if (r == JRN_BUSY)
        return false;               /* flash occupée : au paquet suivant */
    if (r != (int)n) {
        /* Le bloc vient d'être effacé pour recevoir la suite du journal : la page le saura */
        dl.active = false;
        journal_state_t s = {0};
        journal_state(&s);
        snprintf(reply, sizeof reply, "JRN ERR %u absent %lu %lu", dl.tx.session, (unsigned long)s.first,
                 (unsigned long)s.last);
        return false;
    }
    bl_flux_tx_send(&dl.tx, zone, seq, (uint16_t)n, 0);
    return true;
}

void jrnlink_fate(uint8_t seq, bool arrived)
{
    if (!dl.active)
        return;
    uint32_t base = dl.tx.base;
    bl_flux_tx_fate(&dl.tx, seq, arrived);
    if (dl.tx.base != base)
        dl.stamp = platform_millis();
    if (dl.tx.base >= dl.total)
        dl.active = false;
}

void jrnlink_lost(void)
{
    if (dl.active)
        bl_flux_tx_lost(&dl.tx);
}

void jrnlink_link(bool up)
{
    if (up) {
        in.have = false;            /* le module repart peut-être de zéro : son flux aussi */
        line_len = 0;
    }
    dl.active = false;
    reply[0] = 0;
    state_due = false;
    etat_next = -1;
}

/* Coupe `s` à `max` octets sans couper un caractère UTF-8 en deux */
static void clip(char *s, size_t max)
{
    if (strlen(s) <= max)
        return;
    while (max && ((unsigned char)s[max] & 0xC0) == 0x80)
        max--;
    s[max] = 0;
}

void jrnlink_poll(void)
{
    char m[BL_MSG_MAX + 80];
    if (reply[0]) {
        if (!btlink_send(reply))
            return;
        reply[0] = 0;
    }
    if (state_due) {
        journal_state_t s;
        if (journal_state(&s))
            snprintf(m, sizeof m, "JRN = %lu %lu %lu %lu", (unsigned long)s.first, (unsigned long)s.last,
                     (unsigned long)s.fill, (unsigned long)JRN_CAP);
        else
            snprintf(m, sizeof m, "JRN = -");
        if (!btlink_send(m))
            return;
        state_due = false;
    }
    /* L'état part au rythme de la file d'envoi de la liaison : ce qui n'y entre pas attend */
    while (etat_next >= 0) {
        char key[16], value[64];
        if (etat_item(etat_next, key, sizeof key, value, sizeof value)) {
            snprintf(m, sizeof m, "ETAT = %s %s", key, value);
            clip(m, BL_MSG_MAX - 1);
            if (!btlink_send(m))
                return;
            etat_next++;
            etat_count++;
        } else {
            snprintf(m, sizeof m, "ETAT FIN %d", etat_count);
            if (!btlink_send(m))
                return;
            etat_next = -1;
        }
    }
}
