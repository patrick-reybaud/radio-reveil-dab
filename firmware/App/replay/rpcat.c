#include "rpcat.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "clock.h"
#include "platform.h"

#ifndef RP_BIG
#define RP_BIG
#endif

#define LISTS 10                 /* listes gardées : revenir sur une journée ne redemande rien */
#define TIMEOUT_MS 80000u        /* le modem abandonne de lui-même après 45 s, plus le Wi-Fi */
#define SEND_MS 4000u            /* modem absent : inutile de faire attendre */
#define URL_CHUNK 40             /* morceau d'adresse par message : « RP U= » et 40 caractères font 46 sur 47 */

/* Une journée va de 5 h à 5 h et se demande par tranches : l'API met une fraction de seconde par
 * diffusion, la première tranche s'affiche donc vite. */
static const uint8_t cuts[] = {5, 8, 11, 14, 17, 20, 24, 29};
#define SLICES ((int)(sizeof cuts / sizeof cuts[0]) - 1)

typedef struct {
    bool used, show, find;
    bool truncated;              /* recherche : toutes les émissions trouvées n'ont pas été rendues */
    uint16_t scanned;            /* recherche : émissions passées en revue par le modem */
    char query[REPLAY_QUERY_MAX];
    uint32_t number;
    char station[32];            /* journée : station et début */
    uint32_t start;
    uint32_t show_item;          /* épisodes : élément d'où l'on vient ; 0 pour une favorite, qui
                                  * n'est désignée que par son adresse */
    char show_name[REPLAY_SHOW_MAX];
    char show_url[REPLAY_URL_MAX];   /* épisodes : adresse de l'émission, donnée par le modem */
    char cursor[24];

    replay_list_state_t state;
    const char *error;
    uint8_t done;                /* tranches reçues, un bit chacune */
    bool today;                  /* la plus récente d'abord */
    uint32_t loaded_ms, used_ms;
    uint16_t count, hidden;
    replay_item_t items[REPLAY_LIST_MAX];
} list_t;

static list_t lists[LISTS] RP_BIG;
/* Listes affichées : les épisodes d'une émission passent devant la recherche, qui passe devant la
 * journée */
static list_t *day_list, *show_list, *find_list;

static list_t *shown(void)
{
    return show_list ? show_list : find_list ? find_list : day_list;
}
static int cur_day;
static uint32_t seq, numbers;

static list_t *loading;                  /* liste en cours de réception */
static int slice;
static uint16_t slice_first, slice_hidden;
static bool slice_ok;
static const char *slice_error;
static uint32_t asked_ms;
static bool to_send;                     /* file pleine : demande à refaire */
static char asked_cursor[24];            /* suite demandée : à redonner si la demande est refaite */
static char line[320];
static uint32_t line_len;

/* ---------------------------------------------------------------- stations */

/* Nom de la station dans l'Open API d'après son numéro DAB, ou son nom pour les antennes d'« ici »
 * (une par région). FIP et Mouv' n'ont pas de grille. */
static bool api_station(uint16_t sid, const char *label, char *out, size_t size)
{
    static const struct { uint16_t sid; const char *name; } nat[] = {
        {0xF201, "FRANCEINTER"}, {0xF202, "FRANCECULTURE"}, {0xF203, "FRANCEMUSIQUE"}, {0xF206, "FRANCEINFO"},
    };
    for (unsigned i = 0; i < sizeof nat / sizeof nat[0]; i++)
        if (nat[i].sid == sid) {
            snprintf(out, size, "%s", nat[i].name);
            return true;
        }
    if (strncmp(label, "ICI ", 4) && strncmp(label, "ici ", 4))
        return false;
    size_t n = (size_t)snprintf(out, size, "FRANCEBLEU_");
    for (const char *p = label + 4; *p && n + 1 < size; p++) {
        char c = *p;
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 32);
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) {
            if (c != ' ' && c != '-' && c != '\'' && c != '_')
                return false;            /* accent : nom inconnu de l'API */
            c = '_';
        }
        out[n++] = c;
    }
    while (n && out[n - 1] == '_')
        n--;
    out[n] = 0;
    return n > 11;
}

bool replay_has_catalog(uint16_t sid, const char *label)
{
    char s[32];
    return sid && api_station(sid, label, s, sizeof s);
}

/* ---------------------------------------------------------------- journées */

/* Instant UTC de l'heure locale `h` (0 à 29) du jour commencé il y a `day` jours */
static uint32_t day_time(int day, int h)
{
    struct tm t;
    clock_local(clock_utc() - 5 * 3600, &t);     /* avant 5 h, on est encore la veille */
    t.tm_mday += h / 24 - day;
    t.tm_hour = h % 24;
    t.tm_min = t.tm_sec = 0;
    return (uint32_t)tz_paris_to_utc(&t);
}

uint32_t replay_day_start(int day)
{
    return day_time(day, cuts[0]);
}

/* Heure de la liste `l` à la coupure `i`, à partir de son début (changement d'heure compris) */
static uint32_t cut_time(const list_t *l, int i)
{
    struct tm t;
    clock_local(l->start, &t);
    t.tm_mday += cuts[i] / 24;
    t.tm_hour = cuts[i] % 24;
    t.tm_min = t.tm_sec = 0;
    return (uint32_t)tz_paris_to_utc(&t);
}

/* Prochaine tranche à demander, -1 si la journée est complète */
static int next_slice(const list_t *l)
{
    uint32_t now = (uint32_t)clock_utc();
    for (int k = 0; k < SLICES; k++) {
        int i = l->today ? SLICES - 1 - k : k;
        if (!(l->done >> i & 1) && cut_time(l, i) < now)
            return i;
    }
    return -1;
}

/* ---------------------------------------------------------------- demandes */

static void load_next(void);

static void fail(list_t *l, const char *why)
{
    l->state = REPLAY_LIST_FAILED;
    l->error = why;
    seq++;
    if (l == loading) {
        loading = NULL;
        to_send = false;
        rp_list_close();
    }
}

static void finished(list_t *l)
{
    l->state = REPLAY_LIST_READY;
    l->loaded_ms = platform_millis();
    loading = NULL;
    seq++;
}

static void ask(void)
{
    char cmd[64];
    uint8_t gen = rp_list_open();
    bool sent = true;
    memcpy(asked_cursor, loading->cursor, sizeof asked_cursor);
    if (loading->find) {
        /* les mots d'abord : avec le nom de la station, ils ne tiendraient pas dans un message */
        snprintf(cmd, sizeof cmd, "RP FQ %s", loading->query);
        sent = rp_send(cmd);
        snprintf(cmd, sizeof cmd, "RP FIND %s %u", loading->station, gen);
    } else if (loading->show && loading->show_url[0]) {
        /* émission dont on connaît l'adresse (favorite, ou suite d'une liste déjà commencée) : par
         * elle plutôt que par un numéro que le modem a pu oublier. L'adresse d'abord, par morceaux,
         * elle ne tient pas dans un message ; sa longueur suit, le modem refuse une adresse dont il
         * manquerait un morceau */
        size_t len = strlen(loading->show_url);
        for (size_t at = 0; at < len && sent; at += URL_CHUNK) {
            snprintf(cmd, sizeof cmd, "RP U%c %.*s", at ? '+' : '=', URL_CHUNK, loading->show_url + at);
            sent = rp_send(cmd);
        }
        snprintf(cmd, sizeof cmd, "RP SHOWU %u %s %u", (unsigned)len, loading->cursor[0] ? loading->cursor : "-", gen);
    } else if (loading->show) {
        snprintf(cmd, sizeof cmd, "RP SHOW %lu %s %u", (unsigned long)loading->show_item,
                 loading->cursor[0] ? loading->cursor : "-", gen);
    } else {
        uint32_t a = cut_time(loading, slice), b = cut_time(loading, slice + 1), now = (uint32_t)clock_utc();
        if (b > now)
            b = now;                     /* ce qui n'est pas encore passé n'intéresse pas */
        snprintf(cmd, sizeof cmd, "RP DAY %s %lu %lu %u", loading->station, (unsigned long)a,
                 (unsigned long)((b - a + 3599) / 3600), gen);
    }
    line_len = 0;
    if (loading->find)
        loading->count = loading->scanned = 0;   /* une recherche se refait en entier */
    slice_first = loading->count;
    slice_hidden = 0;
    slice_ok = false;
    slice_error = NULL;
    to_send = !sent || !rp_send(cmd);
    if (to_send)
        rp_list_close();
}

/* Demande la suite de la liste `loading`, ou la déclare finie */
static void load_next(void)
{
    if (!loading->show && !loading->find) {
        slice = next_slice(loading);
        if (slice < 0 || loading->count >= REPLAY_LIST_MAX) {
            finished(loading);
            return;
        }
    }
    asked_ms = platform_millis();
    ask();
}

static void load(list_t *l)
{
    if (loading == l)
        return;
    if (loading) {
        /* abandonnée en route : ce qui est reçu reste, la suite sera redemandée au besoin */
        loading->count = slice_first;
        loading->state = REPLAY_LIST_EMPTY;
        rp_list_close();
    }
    loading = l;
    l->state = REPLAY_LIST_LOADING;
    l->error = NULL;
    seq++;
    load_next();
}

/* Une place pour une nouvelle liste : libre, sinon la moins récemment affichée */
static list_t *new_list(void)
{
    list_t *best = NULL;
    uint32_t now = platform_millis();
    for (int i = 0; i < LISTS; i++) {
        list_t *l = &lists[i];
        if (!l->used) {
            best = l;
            break;
        }
        if (l == day_list || l == show_list || l == find_list || l == loading)
            continue;
        if (!best || now - l->used_ms > now - best->used_ms)
            best = l;
    }
    memset(best, 0, offsetof(list_t, items));
    best->used = true;
    best->number = ++numbers;
    best->used_ms = now;
    return best;
}

/* Une liste gardée est-elle encore à jour ? Aujourd'hui change sans cesse ; les fichiers d'hier
 * arrivent parfois avec quelques heures de retard. */
static bool fresh(const list_t *l, uint32_t max_age_s)
{
    return l->state != REPLAY_LIST_READY || platform_millis() - l->loaded_ms < max_age_s * 1000u;
}

void replay_open_day(uint16_t sid, const char *label, int day)
{
    char station[32];
    if (!api_station(sid, label, station, sizeof station))
        return;
    if (day < 0)
        day = 0;
    if (day >= REPLAY_DAYS)
        day = REPLAY_DAYS - 1;
    uint32_t start = replay_day_start(day);
    rp_lock();
    cur_day = day;
    show_list = find_list = NULL;
    list_t *l = NULL;
    for (int i = 0; i < LISTS && !l; i++)
        if (lists[i].used && !lists[i].show && !lists[i].find && lists[i].start == start &&
            !strcmp(lists[i].station, station))
            l = &lists[i];
    if (l && (!fresh(l, day == 0 ? 600 : day == 1 ? 3600 : 12 * 3600) || l->today != (day == 0))) {
        if (l == loading) {
            loading = NULL;
            rp_list_close();
        }
        l->used = false;
        l = NULL;
    }
    day_list = NULL;
    if (!l) {
        l = new_list();
        snprintf(l->station, sizeof l->station, "%s", station);
        l->start = start;
        l->today = day == 0;
    }
    day_list = l;
    l->used_ms = platform_millis();
    seq++;
    if (l->state == REPLAY_LIST_EMPTY || l->state == REPLAY_LIST_FAILED)
        load(l);
    rp_unlock();
}

void replay_open_show(const replay_item_t *it)
{
    if (!it->has_show)
        return;
    rp_lock();
    show_list = NULL;
    list_t *l = NULL;
    for (int i = 0; i < LISTS && !l; i++)
        if (lists[i].used && lists[i].show && !strcmp(lists[i].show_name, it->show) && fresh(&lists[i], 3600) &&
            lists[i].state != REPLAY_LIST_FAILED)
            l = &lists[i];
    if (!l) {
        l = new_list();
        l->show = true;
        l->show_item = it->id;
        snprintf(l->show_name, sizeof l->show_name, "%s", it->show);
    }
    show_list = l;
    l->used_ms = platform_millis();
    seq++;
    if (l->state == REPLAY_LIST_EMPTY)
        load(l);
    rp_unlock();
}

void replay_open_fav(const replay_fav_t *fav)
{
    if (!fav->url[0])
        return;
    rp_lock();
    show_list = NULL;
    list_t *l = NULL;
    for (int i = 0; i < LISTS && !l; i++)
        if (lists[i].used && lists[i].show && !strcmp(lists[i].show_url, fav->url) && fresh(&lists[i], 3600) &&
            lists[i].state != REPLAY_LIST_FAILED)
            l = &lists[i];
    if (!l) {
        l = new_list();
        l->show = true;
        snprintf(l->show_name, sizeof l->show_name, "%s", fav->title);
        snprintf(l->show_url, sizeof l->show_url, "%s", fav->url);
    }
    show_list = l;
    l->used_ms = platform_millis();
    seq++;
    if (l->state == REPLAY_LIST_EMPTY)
        load(l);
    rp_unlock();
}

void replay_open_find(uint16_t sid, const char *label, const char *query)
{
    char station[32];
    if (!api_station(sid, label, station, sizeof station))
        return;
    rp_lock();
    show_list = NULL;
    list_t *l = NULL;
    for (int i = 0; i < LISTS && !l; i++)
        if (lists[i].used && lists[i].find && !strcmp(lists[i].station, station) && !strcmp(lists[i].query, query))
            l = &lists[i];
    /* une recherche gardée ressert un quart d'heure ; interrompue ou échouée, elle est refaite */
    if (l && l != loading && (l->state != REPLAY_LIST_READY || !fresh(l, 900))) {
        l->used = false;
        l = NULL;
    }
    find_list = NULL;
    if (!l) {
        l = new_list();
        l->find = true;
        snprintf(l->station, sizeof l->station, "%s", station);
        snprintf(l->query, sizeof l->query, "%s", query);
    }
    find_list = l;
    l->used_ms = platform_millis();
    seq++;
    if (l->state == REPLAY_LIST_EMPTY)
        load(l);
    rp_unlock();
}

void replay_close_show(void)
{
    rp_lock();
    show_list = NULL;
    seq++;
    /* la liste du dessous, interrompue par la demande des épisodes, reprend où elle en était */
    list_t *l = shown();
    if (l && l->state == REPLAY_LIST_EMPTY)
        load(l);
    rp_unlock();
}

void replay_more(void)
{
    rp_lock();
    list_t *l = shown();
    if (l && l != loading && (l->state == REPLAY_LIST_FAILED || (l->show && l->cursor[0] && l->count < REPLAY_LIST_MAX)))
        load(l);
    rp_unlock();
}

void replay_list(replay_list_t *st)
{
    memset(st, 0, sizeof *st);
    rp_lock();
    const list_t *l = shown();
    st->seq = seq;
    st->day = cur_day;
    if (l) {
        st->list = l->number;
        st->state = l->state;
        st->show = l->show;
        st->find = l->find;
        st->truncated = l->truncated;
        st->scanned = l->scanned;
        memcpy(st->query, l->query, sizeof st->query);
        st->count = l == loading ? slice_first : l->count;    /* la tranche en cours n'est pas triée */
        st->hidden = l->hidden;
        st->more = l->show && l->cursor[0] && l->count < REPLAY_LIST_MAX;
        st->error = l->error;
        memcpy(st->show_name, l->show_name, sizeof st->show_name);
        memcpy(st->show_url, l->show_url, sizeof st->show_url);
    }
    rp_unlock();
}

bool replay_item(int index, replay_item_t *out)
{
    rp_lock();
    const list_t *l = shown();
    bool ok = l && index >= 0 && index < l->count;
    if (ok)
        *out = l->items[index];
    rp_unlock();
    return ok;
}

/* ---------------------------------------------------------------- réception */

/* Copie sans couper un caractère en deux */
static void utf8_copy(char *dst, size_t size, const char *src)
{
    size_t n = strlen(src);
    if (n >= size) {
        n = size - 1;
        while (n && ((unsigned char)src[n] & 0xC0) == 0x80)
            n--;
    }
    memcpy(dst, src, n);
    dst[n] = 0;
}

/* Champ suivant d'une ligne, séparé par une tabulation */
static char *field(char **p)
{
    char *s = *p, *t = s ? strchr(s, '\t') : NULL;
    if (t)
        *t++ = 0;
    *p = t;
    return s ? s : "";
}

static void on_line(char *s)
{
    char *p = s;
    const char *kind = field(&p);
    if (!strcmp(kind, "I")) {
        if (loading->count >= REPLAY_LIST_MAX)
            return;
        replay_item_t *it = &loading->items[loading->count];
        memset(it, 0, sizeof *it);
        it->id = strtoul(field(&p), NULL, 10);
        it->start = strtoul(field(&p), NULL, 10);
        it->dur_s = strtoul(field(&p), NULL, 10);
        it->has_show = field(&p)[0] == '1' && !loading->show;
        snprintf(it->show, sizeof it->show, "%s", field(&p));
        snprintf(it->title, sizeof it->title, "%s", field(&p));
        if (loading->show)               /* l'émission n'est pas répétée à chaque épisode */
            memcpy(it->show, loading->show_name, sizeof it->show);
        if (it->id && (it->title[0] || it->show[0]))
            loading->count++;
    } else if (!strcmp(kind, "S")) {
        /* émission trouvée par une recherche : son numéro sert à demander ses épisodes */
        if (!loading->find || loading->count >= REPLAY_LIST_MAX)
            return;
        replay_item_t *it = &loading->items[loading->count];
        memset(it, 0, sizeof *it);
        it->id = strtoul(field(&p), NULL, 10);
        const char *name = field(&p);
        utf8_copy(it->show, sizeof it->show, name);
        utf8_copy(it->title, sizeof it->title, name);
        it->has_show = true;
        if (it->id && it->title[0]) {
            loading->count++;
            slice_first = loading->count;    /* chaque émission s'affiche dès qu'elle arrive */
            seq++;
        }
    } else if (!strcmp(kind, "U")) {
        /* adresse de l'émission dont viennent les épisodes : gardée entière, ou pas du tout */
        const char *url = field(&p);
        if (loading->show && !loading->show_url[0] && strlen(url) < sizeof loading->show_url) {
            strcpy(loading->show_url, url);
            seq++;
        }
    } else if (!strcmp(kind, "P")) {
        /* la recherche avance : le modem lit la liste des émissions, page par page */
        loading->scanned = (uint16_t)strtoul(field(&p), NULL, 10);
        asked_ms = platform_millis();
        seq++;
    } else if (!strcmp(kind, "N")) {
        slice_hidden = (uint16_t)strtoul(field(&p), NULL, 10);
        const char *rest = field(&p);
        snprintf(loading->cursor, sizeof loading->cursor, "%s", loading->show ? rest : "");
        loading->truncated = loading->find && rest[0] == '+';
        slice_ok = true;
    } else if (!strcmp(kind, "E")) {
        slice_error = replay_error_text(field(&p));
    }
}

void rpcat_data(const uint8_t *p, uint32_t n)
{
    if (!loading)
        return;
    for (uint32_t i = 0; i < n; i++) {
        if (p[i] == '\n') {
            line[line_len] = 0;
            on_line(line);
            line_len = 0;
        } else if (line_len < sizeof line - 1) {
            line[line_len++] = (char)p[i];
        }
    }
}

void rpcat_end(void)
{
    list_t *l = loading;
    if (!l)
        return;
    if (!slice_ok) {
        l->count = slice_first;
        fail(l, slice_error ? slice_error : replay_error_text("API"));
        return;
    }
    l->hidden = (uint16_t)(l->hidden + slice_hidden);
    if (l->show || l->find) {
        slice_first = l->count;
        finished(l);
        return;
    }
    l->done |= (uint8_t)(1u << slice);
    if (l->today) {
        /* la plus récente d'abord : la tranche arrive dans l'ordre des heures, on la retourne */
        for (int a = slice_first, b = l->count - 1; a < b; a++, b--) {
            static replay_item_t tmp RP_BIG;
            tmp = l->items[a];
            l->items[a] = l->items[b];
            l->items[b] = tmp;
        }
    }
    slice_first = l->count;
    seq++;
    load_next();
}

void rpcat_poll(void)
{
    if (!loading)
        return;
    if (platform_millis() - asked_ms > (to_send ? SEND_MS : TIMEOUT_MS)) {
        loading->count = slice_first;
        fail(loading, replay_error_text("MODEM"));
    } else if (to_send) {
        ask();
    }
}

void rpcat_invalidate(void)
{
    if (loading) {
        loading = NULL;
        to_send = false;
        rp_list_close();
    }
    for (int i = 0; i < LISTS; i++) {
        list_t *l = &lists[i];
        if (!l->used)
            continue;
        if (l == day_list || l == show_list || l == find_list) {
            /* affichée : on garde la place, à redemander */
            l->number = ++numbers;
            l->count = l->hidden = 0;
            l->done = 0;
            l->cursor[0] = 0;
            l->state = REPLAY_LIST_FAILED;
            l->error = replay_error_text("GONE");
        } else {
            l->used = false;
        }
    }
    seq++;
}

void rpcat_resume(void)
{
    if (!loading)
        return;
    /* ce qui était arrivé de cette tranche sera redonné, à partir de la même suite */
    loading->count = slice_first;
    memcpy(loading->cursor, asked_cursor, sizeof loading->cursor);
    asked_ms = platform_millis();
    ask();
    seq++;
}

void rpcat_yield(void)
{
    if (!loading)
        return;
    /* comme une liste abandonnée pour une autre : ce qui est reçu reste, la suite sera redemandée */
    loading->count = slice_first;
    loading->state = REPLAY_LIST_EMPTY;
    loading = NULL;
    to_send = false;
    seq++;
}

const char *replay_error_text(const char *code)
{
    static const struct { const char *code, *text; } t[] = {
        {"NOKEY", "Clé Radio France absente : à coller dans la page de configuration (Réglages, Wi-Fi)"},
        {"KEY", "Clé Radio France refusée : à recoller dans la page de configuration (Réglages, Wi-Fi)"},
        {"QUOTA", "Nombre de demandes du jour atteint"},
        {"NOWIFI", "Aucun réseau Wi-Fi : à régler dans Réglages, onglet Wi-Fi"},
        {"WIFI", "Réseau Wi-Fi injoignable"},
        {"FILE", "Cette émission n'a pas pu être lue"},
        {"NOAUDIO", "Radio France ne propose pas cette émission à la réécoute"},
        {"FORMAT", "Cette émission est dans un format que le poste ne lit pas"},
        {"GONE", "Liste périmée : touchez Réessayer"},
        {"MEM", "Module sans mémoire externe"},
        {"MODEM", "Le module Wi-Fi ne répond pas"},
        {"API", "Radio France ne répond pas"},
    };
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++)
        if (!strcmp(code, t[i].code))
            return t[i].text;
    return t[sizeof t / sizeof t[0] - 1].text;
}
