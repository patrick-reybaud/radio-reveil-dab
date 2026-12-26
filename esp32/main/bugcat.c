#include "bugcat.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "btlink_proto.h"

/* ---------------------------------------------------------------- titre */

static bugcat_result_t bad(bugcat_title_t *t, const char **why, const char *cause)
{
    memset(t, 0, sizeof *t);
    *why = cause;
    return BUGCAT_BAD;
}

bugcat_result_t bugcat_command(bugcat_title_t *t, const char *cmd, const char **why)
{
    *why = "";
    if (strncmp(cmd, "BUG ", 4))
        return BUGCAT_NOT_MINE;
    const char *a = cmd + 4;
    if (!strncmp(a, "T ", 2)) {
        size_t n = strlen(a + 2);
        memset(t, 0, sizeof *t);
        if (!n || n > BUGCAT_PART_MAX)
            return bad(t, why, "TITRE");
        memcpy(t->title, a + 2, n);
        t->open = true;
        return BUGCAT_MORE;
    }
    if (!strncmp(a, "+ ", 2)) {
        size_t n = strlen(a + 2), have = strlen(t->title);
        if (!t->open)
            return bad(t, why, "INCOMPLET");    /* le début s'est perdu */
        if (!n || n > BUGCAT_PART_MAX || have + n > BUGCAT_TITLE_MAX)
            return bad(t, why, "TITRE");
        memcpy(t->title + have, a + 2, n);
        return BUGCAT_MORE;
    }
    if (!strncmp(a, "GO ", 3)) {
        unsigned n = 0, crc = 0;
        if (!t->open || sscanf(a + 3, "%u %x", &n, &crc) != 2 || n != strlen(t->title) ||
            crc != bl_crc16((const uint8_t *)t->title, n))
            return bad(t, why, "INCOMPLET");
        t->open = false;
        return BUGCAT_GO;
    }
    return bad(t, why, "COMMANDE");
}

/* ---------------------------------------------------------------- texte d'un ticket */

void bugcat_doc_begin(bugcat_doc_t *d, char *buf, size_t cap)
{
    memset(d, 0, sizeof *d);
    d->buf = buf;
    d->cap = cap;
    if (cap)
        buf[0] = 0;
    else
        d->over = true;
}

void bugcat_doc_json(bugcat_doc_t *d, const char *syntax)
{
    size_t n = strlen(syntax);
    if (d->over || d->len + n + 1 > d->cap) {
        d->over = true;
        return;
    }
    memcpy(d->buf + d->len, syntax, n + 1);
    d->len += n;
}

/* Longueur du caractère UTF-8 bien formé qui commence en `p` (2 à 4 octets), 0 si ce n'en est pas un.
 * Les formes trop longues, les demi-codes et ce qui dépasse U+10FFFF sont refusés : GitHub rejette
 * tout le document pour un seul octet mal formé. */
static size_t utf8_len(const unsigned char *p, size_t n)
{
    unsigned char c = p[0];
    size_t k;
    unsigned char lo = 0x80, hi = 0xBF;
    if (c >= 0xC2 && c <= 0xDF) {
        k = 2;
    } else if (c >= 0xE0 && c <= 0xEF) {
        k = 3;
        if (c == 0xE0)
            lo = 0xA0;
        if (c == 0xED)
            hi = 0x9F;
    } else if (c >= 0xF0 && c <= 0xF4) {
        k = 4;
        if (c == 0xF0)
            lo = 0x90;
        if (c == 0xF4)
            hi = 0x8F;
    } else {
        return 0;
    }
    if (n < k || p[1] < lo || p[1] > hi)
        return 0;
    for (size_t i = 2; i < k; i++)
        if (p[i] < 0x80 || p[i] > 0xBF)
            return 0;
    return k;
}

static void emit(bugcat_doc_t *d, const char *s, size_t n)
{
    const unsigned char *p = (const unsigned char *)s;
    for (size_t i = 0; i < n && !d->over;) {
        unsigned char c = p[i];
        char out[4];
        size_t len = 1, used = 1, counted = 1;
        out[0] = (char)c;
        if (c == '"' || c == '\\') {
            out[0] = '\\';
            out[1] = (char)c;
            len = 2;
        } else if (c == '\n') {
            out[0] = '\\';
            out[1] = 'n';
            len = 2;
        } else if (c == '\r' || c == 0x7F) {
            len = counted = 0;
        } else if (c < 0x20) {
            out[0] = ' ';
        } else if (c >= 0x80) {
            size_t k = utf8_len(p + i, n - i);
            if (k) {
                memcpy(out, p + i, k);
                len = used = counted = k;
            } else {
                out[0] = '?';
            }
        }
        if (d->len + len + 1 > d->cap) {
            d->over = true;
            break;
        }
        memcpy(d->buf + d->len, out, len);
        d->len += len;
        d->text += (uint32_t)counted;
        i += used;
    }
    if (d->cap)
        d->buf[d->len < d->cap ? d->len : d->cap - 1] = 0;
}

void bugcat_doc_text(bugcat_doc_t *d, const char *text)
{
    emit(d, text, strlen(text));
}

void bugcat_doc_textf(bugcat_doc_t *d, const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    emit(d, buf, strlen(buf));
}

/* Élément suivant d'un objet JSON plat, dont les valeurs sont des chaînes où seuls « " » et « \ » sont
 * protégés (jrncat_json_str). Retourne la suite, NULL à la fin ou si ce n'est pas cette forme. */
static const char *etat_next(const char *p, char *key, size_t key_size, char *value, size_t value_size)
{
    char *out[2] = {key, value};
    size_t size[2] = {key_size, value_size};
    while (*p == '{' || *p == ',' || *p == ' ')
        p++;
    for (int i = 0; i < 2; i++) {
        size_t n = 0;
        if (*p != '"')
            return NULL;
        for (p++; *p && *p != '"'; p++) {
            if (*p == '\\' && p[1])
                p++;
            if (n + 1 < size[i])
                out[i][n++] = *p;
        }
        out[i][n] = 0;
        if (*p != '"')
            return NULL;
        p++;
        if (i == 0) {
            if (*p != ':')
                return NULL;
            p++;
        }
    }
    return p;
}

bool bugcat_etat_value(const char *json, const char *key, char *out, size_t size)
{
    char k[24], v[128];
    for (const char *p = json; p && (p = etat_next(p, k, sizeof k, v, sizeof v)) != NULL;)
        if (!strcmp(k, key)) {
            snprintf(out, size, "%s", v);
            return true;
        }
    if (size)
        out[0] = 0;
    return false;
}

void bugcat_doc_etat(bugcat_doc_t *d, const char *json)
{
    static const struct {
        const char *key, *label;
    } lib[] = {
        {"version", "Radio"}, {"compile", "Compilée le"}, {"heure", "Heure du poste"},
        {"marche", "En marche depuis (s)"}, {"reset", "Dernier démarrage"}, {"source", "Source"},
        {"ecoute", "Écoute"}, {"volume", "Volume"}, {"tuner", "Tuner DAB+"}, {"telephone", "Téléphone"},
        {"enceinte", "Enceinte"}, {"tas", "Mémoire libre (octets)"}, {"tas_min", "Mémoire libre, au plus bas"},
        {"sons", "Sonneries déposées"}, {"liaison", "Liaison avec le module"}, {"mem_ext", "Mémoire externe"},
        {"traces", "Traces depuis le démarrage"},
    };
    char k[24], v[128];
    for (const char *p = json; p && (p = etat_next(p, k, sizeof k, v, sizeof v)) != NULL;) {
        const char *label = k;
        for (unsigned i = 0; i < sizeof lib / sizeof lib[0]; i++)
            if (!strcmp(k, lib[i].key))
                label = lib[i].label;
        /* le nom d'un appareil relié ne va pas dans un ticket public : seulement s'il y en a un */
        if (!strcmp(k, "telephone") && strcmp(v, "aucun"))
            snprintf(v, sizeof v, "relié");
        if (!strcmp(k, "enceinte") && strcmp(v, "aucune"))
            snprintf(v, sizeof v, "reliée");
        bugcat_doc_text(d, "- ");
        bugcat_doc_text(d, label);
        bugcat_doc_text(d, " : ");
        bugcat_doc_text(d, v);
        bugcat_doc_text(d, "\n");
    }
}

void bugcat_issue_begin(bugcat_doc_t *d, const char *title, const char *etat, const char *module, const char *note)
{
    bugcat_doc_json(d, "{\"title\":\"");
    bugcat_doc_text(d, title);
    bugcat_doc_json(d, "\",\"labels\":[\"bug\",\"poste\"],\"body\":\"");
    d->text = 0;                    /* seul le texte du message est compté */
    bugcat_doc_text(d, BUGCAT_MARK "\nBug déclaré depuis l'écran du poste (Réglages, onglet Infos).\n\n### Poste\n");
    if (etat)
        bugcat_doc_etat(d, etat);
    else
        bugcat_doc_text(d, "- La radio n'a pas donné son état.\n");
    bugcat_doc_text(d, "\n### Module\n");
    bugcat_doc_text(d, module);
    bugcat_doc_text(d, "\n### Journal\n");
    bugcat_doc_text(d, note);
    bugcat_doc_text(d, "\n\n```text\n");
}

void bugcat_comment_begin(bugcat_doc_t *d, int k, int n)
{
    bugcat_doc_json(d, "{\"body\":\"");
    d->text = 0;
    bugcat_doc_textf(d, "**Journal du poste, suite %d sur %d** : les lignes qui précèdent celles du message "
                        "d'avant.\n\n```text\n", k, n);
}

bool bugcat_doc_end(bugcat_doc_t *d, const bugcat_log_t *l)
{
    bugcat_doc_text(d, "```\n\n");
    if (!l || !l->lines)
        bugcat_doc_text(d, "_Aucune ligne._");
    else if (l->first[0])
        bugcat_doc_textf(d, "_%lu lignes, du %s au %s. Sont masqués : la fin des adresses MAC, les noms de réseaux "
                            "Wi-Fi et d'appareils Bluetooth, les titres joués depuis un téléphone._",
                         (unsigned long)l->lines, l->first, l->last);
    else
        bugcat_doc_textf(d, "_%lu lignes. Sont masqués : la fin des adresses MAC, les noms de réseaux Wi-Fi et "
                            "d'appareils Bluetooth, les titres joués depuis un téléphone._", (unsigned long)l->lines);
    if (l && l->dropped)
        bugcat_doc_textf(d, " _%lu lignes plus récentes n'ont pas tenu dans ce message._", (unsigned long)l->dropped);
    bugcat_doc_json(d, "\"}");
    return !d->over;
}

/* ---------------------------------------------------------------- journal */

void bugcat_log_begin(bugcat_log_t *l, bugcat_doc_t *d, uint32_t max, uint32_t keep, bool skip_first)
{
    memset(l, 0, sizeof *l);
    l->doc = d;
    l->max = max;
    l->keep = keep;
    l->skipping = skip_first;
}

void bugcat_log_mask(bugcat_log_t *l, const char *word, const char *shown)
{
    if (!word || strlen(word) < 4)
        return;                     /* un mot si court se trouverait partout */
    for (int i = 0; i < BUGCAT_MASKS; i++)
        if (!l->mask[i].word) {
            l->mask[i].word = word;
            l->mask[i].shown = shown;
            return;
        }
}

static bool hex(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

/* Adresses MAC « aa:bb:cc:dd:ee:ff » : la moitié qui désigne l'appareil devient « xx:xx:xx ». Celle
 * du fabricant reste, elle sert à reconnaître de quel appareil une ligne parle. */
static void mask_mac(char *s, size_t n)
{
    for (size_t i = 0; i + 17 <= n; i++) {
        if (i && (hex(s[i - 1]) || s[i - 1] == ':'))
            continue;
        bool mac = true;
        for (int k = 0; k < 17 && mac; k++)
            mac = k % 3 == 2 ? s[i + (size_t)k] == ':' : hex(s[i + (size_t)k]);
        if (!mac || (i + 17 < n && (hex(s[i + 17]) || s[i + 17] == ':')))
            continue;
        memcpy(s + i + 9, "xx:xx:xx", 8);
        i += 16;
    }
}

/* Lignes qui portent un nom propre à la maison ou à ses voisins. Le journal couvre des jours : il garde
 * les réseaux Wi-Fi vus par une recherche, les appareils Bluetooth vus par une autre, les téléphones
 * et les enceintes reliés un jour, les titres joués depuis un téléphone. Ces noms-là ne sont pas
 * connus au moment d'envoyer le ticket : ils sont reconnus à la forme de la ligne, et remplacés. */
typedef struct {
    const char *begin;              /* ce qui précède le nom */
    uint8_t skip;                   /* mots à passer avant lui (adresse, niveau reçu) */
    const char *end;                /* ce qui le suit ; NULL : il va jusqu'au bout de la ligne */
    const char *shown;
    bool event;                     /* message de la liaison : `begin` suit « ← » ou « : » */
} name_rule_t;

static const name_rule_t name_rules[] = {
    /* événements du module notés par la radio (« bt: ← … ») et commandes notées par le module */
    {"META ", 1, NULL, "(titre)", true},
    {"SINK NAME ", 0, NULL, "(appareil)", true},
    {"SPK NAME ", 0, NULL, "(appareil)", true},
    {"FOUND ", 2, NULL, "(appareil)", true},
    {"WFOUND ", 2, NULL, "(réseau)", true},
    {"WCFG 1 ", 0, NULL, "(réseau)", true},
    {"UPDATE AP ", 0, NULL, "(réseau)", true},
    {"SPK CONNECT ", 1, NULL, "(appareil)", true},
    /* traces du module, et de sa bibliothèque Wi-Fi */
    {"connexion à l'enceinte ", 1, ", essai", "(enceinte)", false},
    {"l'enceinte ", 0, " est revenue", "(enceinte)", false},
    {"enceinte ", 0, " injoignable", "(enceinte)", false},
    {"enceinte ", 0, " reliée", "(enceinte)", false},
    {"relié au réseau ", 0, ", adresse", "(réseau)", false},
    {"réseau ", 0, " injoignable (cause", "(réseau)", false},
    {"connected with ", 0, ", aid", "(réseau)", false},
};

/* Dernière position de `what` dans s[from..n), ou n s'il n'y est pas */
static size_t find_last(const char *s, size_t n, size_t from, const char *what)
{
    size_t w = strlen(what), at = n;
    for (size_t i = from; i + w <= n; i++)
        if (!memcmp(s + i, what, w))
            at = i;
    return at;
}

/* Remplace le nom que porte la ligne, s'il y en a un. `s` a `cap` octets ; retourne sa longueur. */
static size_t hide_names(char *s, size_t n, size_t cap)
{
    for (unsigned r = 0; r < sizeof name_rules / sizeof name_rules[0]; r++) {
        const name_rule_t *rule = &name_rules[r];
        size_t b = strlen(rule->begin);
        for (size_t i = 0; i + b <= n; i++) {
            if (memcmp(s + i, rule->begin, b))
                continue;
            /* « ← » finit par l'octet 0x90 ; « commande : », « (file pleine) : » par deux-points */
            if (rule->event && !(i >= 2 && s[i - 1] == ' ' && (s[i - 2] == ':' || (unsigned char)s[i - 2] == 0x90)))
                continue;
            size_t from = i + b;
            for (int k = 0; k < rule->skip; k++) {
                while (from < n && s[from] != ' ')
                    from++;
                while (from < n && s[from] == ' ')
                    from++;
            }
            size_t to = rule->end ? find_last(s, n, from, rule->end) : n;
            if (from >= to || (rule->end && to == n))
                continue;           /* pas de nom ici, ou pas cette phrase-là */
            size_t shown = strlen(rule->shown), tail = n - to;
            if (from + shown >= cap) {      /* tout au bout d'une ligne pleine : le nom est seulement retiré */
                s[from] = 0;
                return from;
            }
            if (from + shown + tail >= cap)
                tail = cap - 1 - from - shown;
            memmove(s + from + shown, s + to, tail);
            memcpy(s + from, rule->shown, shown);
            n = from + shown + tail;
            s[n] = 0;
            return n;
        }
    }
    return n;
}

static bool digits(const char *s, int n)
{
    for (int i = 0; i < n; i++)
        if (s[i] < '0' || s[i] > '9')
            return false;
    return true;
}

static void put_line(bugcat_log_t *l, const char *s, size_t n)
{
    bugcat_doc_t *d = l->doc, saved = *d;
    for (size_t i = 0; i < n;) {
        const char *shown = NULL;
        size_t take = 1;
        for (int m = 0; m < BUGCAT_MASKS && !shown; m++) {
            size_t w = l->mask[m].word ? strlen(l->mask[m].word) : 0;
            if (w && n - i >= w && !memcmp(s + i, l->mask[m].word, w)) {
                shown = l->mask[m].shown;
                take = w;
            }
        }
        if (shown) {
            emit(d, shown, strlen(shown));
        } else if (s[i] == '`') {
            emit(d, "'", 1);        /* le journal est dans un bloc de code : rien ne doit le refermer */
        } else {
            /* jusqu'au prochain octet à traiter à part : un caractère ne se coupe pas en deux */
            size_t run = 1;
            while (i + run < n && s[i + run] != '`') {
                bool starts = false;
                for (int m = 0; m < BUGCAT_MASKS && !starts; m++)
                    starts = l->mask[m].word && s[i + run] == l->mask[m].word[0];
                if (starts)
                    break;
                run++;
            }
            emit(d, s + i, run);
            take = run;
        }
        i += take;
    }
    emit(d, "\n", 1);
    if (d->over || d->text > l->max || d->cap - d->len < l->keep) {
        *d = saved;                 /* une ligne entière ou rien */
        d->buf[d->len] = 0;
        l->dropped++;
    } else {
        l->lines++;
    }
}

static void flush(bugcat_log_t *l)
{
    char *s = l->line;
    size_t n = l->n;
    l->n = 0;
    /* espace de fin : chaque ligne du journal a un nombre pair d'octets en flash */
    while (n && s[n - 1] == ' ')
        n--;
    if (!n)
        return;
    s[n] = 0;
    n = hide_names(s, n, sizeof l->line);
    mask_mac(s, n);
    /* « 2026-12-25 14:03:22.123 R I … » */
    if (n >= 19 && digits(s, 4) && s[4] == '-' && digits(s + 5, 2) && s[7] == '-' && digits(s + 8, 2) && s[10] == ' ' &&
        digits(s + 11, 2) && s[13] == ':' && digits(s + 14, 2) && s[16] == ':' && digits(s + 17, 2)) {
        memcpy(l->last, s, 19);
        l->last[19] = 0;
        if (!l->first[0])
            memcpy(l->first, l->last, sizeof l->first);
    }
    if (l->dropped)
        l->dropped++;               /* le document est plein : la suite n'y entre pas dans le désordre */
    else
        put_line(l, s, n);
}

void bugcat_log_feed(bugcat_log_t *l, const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        uint8_t c = p[i];
        if (c == '\n') {
            if (l->skipping)
                l->skipping = false;
            else
                flush(l);
            l->n = 0;
        } else if (l->skipping || !c || c >= 0xF8 || c == '\r') {
            /* fin d'une ligne sans début ; octets d'une flash effacée (reste d'une coupure de courant) */
        } else {
            if (l->n == BUGCAT_LINE) {
                /* Ligne sans fin (zone abîmée) : coupée là. Sa suite n'est pas écrite : sans son
                 * début, on n'y reconnaîtrait plus un nom à masquer. */
                flush(l);
                l->skipping = true;
                continue;
            }
            l->line[l->n++] = (char)c;
        }
    }
}

void bugcat_log_gap(bugcat_log_t *l)
{
    static const char note[] = "[… des lignes manquent ici : ce bloc du journal a été effacé pendant la lecture …]";
    l->n = 0;
    l->skipping = true;
    if (!l->dropped)
        put_line(l, note, sizeof note - 1);
}

void bugcat_log_end(bugcat_log_t *l)
{
    if (!l->skipping)
        flush(l);
    l->n = 0;
}

uint32_t bugcat_total(const jrncat_state_t *s)
{
    if (!s->ok || !s->last || s->last < s->first || !s->cap || s->fill > s->cap)
        return 0;
    uint64_t t = (uint64_t)(s->last - s->first) * s->cap + s->fill;
    return t > 0xFFFFFFFEu ? 0 : (uint32_t)t;
}

bool bugcat_part(uint32_t total, uint32_t first, uint32_t next, int k, uint32_t *a, uint32_t *b)
{
    uint64_t back = k ? (uint64_t)first + (uint64_t)(k - 1) * next : 0;     /* octets plus récents que ce message */
    if (k < 0 || back >= total || !first || !next)
        return false;
    uint32_t end = total - (uint32_t)back, len = k ? next : first;
    *b = end;
    *a = (end > len ? end - len : 0) & ~1u;
    return true;
}

int bugcat_parts(uint32_t total, uint32_t first, uint32_t next)
{
    uint32_t a, b;
    int n = 0;
    while (n < BUGCAT_PARTS && bugcat_part(total, first, next, n, &a, &b))
        n++;
    return n;
}

bool bugcat_log_range(bugcat_log_t *l, const jrncat_state_t *s, uint32_t a, uint32_t b, bugcat_read_t rd, void *ctx,
                      uint8_t *buf, uint32_t cap)
{
    uint32_t total = bugcat_total(s);
    if (!total || !cap || a >= b)
        return true;
    /* Le dernier message n'a pas de borne : il prend aussi ce qui s'est écrit depuis l'état `s` */
    uint32_t stop = b >= total ? UINT32_MAX : b - (b >= 2 ? 2 : b);
    uint32_t g = a >= 2 ? a - 2 : 0;
    l->skipping = a >= 2;
    for (;;) {
        uint32_t seq = s->first + g / s->cap, off = g % s->cap;
        if (seq > s->last)
            return true;
        /* La radio ne lit qu'à partir d'une position paire */
        uint32_t skip = off & 1u, got = 0;
        bugcat_rd_t r = rd(ctx, seq, off - skip, buf, cap, &got);
        if (r == BUGCAT_RD_SILENT)
            return false;
        if (r == BUGCAT_RD_ABSENT || got <= skip) {
            /* Bloc effacé entre-temps pour recevoir la suite du journal, ou fini : au suivant */
            if (r == BUGCAT_RD_ABSENT)
                bugcat_log_gap(l);
            else if (seq >= s->last)
                return true;
            g = (g / s->cap + 1) * s->cap;
            continue;
        }
        if (got > cap)
            got = cap;
        for (uint32_t i = skip; i < got; i++) {
            bugcat_log_feed(l, buf + i, 1);
            if (buf[i] == '\n' && g + (i - skip) >= stop)
                return true;
        }
        g += got - skip;
    }
}
