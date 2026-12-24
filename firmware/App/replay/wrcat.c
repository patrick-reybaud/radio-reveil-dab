#include "wrcat.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"
#include "replay.h"
#include "rpcat.h"

#ifndef RP_BIG
#define RP_BIG
#endif

#define TIMEOUT_MS 50000u        /* le module abandonne de lui-même après 35 s, plus le Wi-Fi */
#define SEND_MS 4000u            /* module absent : inutile de faire attendre */
#define KEEP_MS 900000u          /* une liste reçue ressert un quart d'heure */

/* Une seule liste : la dernière demande. Sur la carte, les stations sont en mémoire externe, qui
 * n'est pas mise à zéro au démarrage : seules les `count` premières sont lues. */
static webradio_t items[WEBRADIO_LIST_MAX] RP_BIG;
static struct {
    webradio_list_state_t state;
    bool top;
    char query[WEBRADIO_QUERY_MAX];
    const char *error;
    uint16_t count, hidden;
    bool truncated;
    uint32_t number, loaded_ms;
} cat;
static uint32_t seq;

static bool loading;                     /* liste en cours de réception */
static bool to_send;                     /* file pleine : demande à refaire */
static bool end_ok;                      /* la ligne de fin est arrivée */
static const char *end_error;
static uint32_t asked_ms;
static char line[WEBRADIO_NAME_MAX + WEBRADIO_URL_MAX + 64];
static uint32_t line_len;
static bool line_over;                   /* ligne trop longue : elle est jetée entière */

const char *webradio_error_text(const char *code)
{
    static const struct { const char *code, *text; } t[] = {
        {"DIR", "L'annuaire des radios ne répond pas"},
        {"FILE", "Cette radio ne répond pas"},
        {"FORMAT", "Cette radio émet dans un format que le poste ne lit pas"},
        {"GONE", "Cette radio n'a pas pu être demandée au module"},
        {"END", "Cette radio a cessé d'émettre"},
        {"OLD", "Module à mettre à jour pour écouter les radios en ligne"},
    };
    static const char *const shared[] = {"NOWIFI", "WIFI", "MEM", "MODEM"};
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++)
        if (!strcmp(code, t[i].code))
            return t[i].text;
    for (unsigned i = 0; i < sizeof shared / sizeof shared[0]; i++)
        if (!strcmp(code, shared[i]))
            return replay_error_text(code);
    return "Radio en ligne : le module a rencontré une erreur";
}

/* ---------------------------------------------------------------- demandes */

static void ask(void)
{
    char cmd[64];
    uint8_t gen = wr_list_open();
    bool sent = true;
    if (cat.top) {
        snprintf(cmd, sizeof cmd, "RP WTOP %s %u", WEBRADIO_COUNTRY, gen);
    } else {
        /* les mots d'abord, comme pour la recherche d'émissions : ils ne tiendraient pas avec le reste */
        snprintf(cmd, sizeof cmd, "RP FQ %s", cat.query);
        sent = rp_send(cmd);
        snprintf(cmd, sizeof cmd, "RP WFIND %u", gen);
    }
    cat.count = cat.hidden = 0;
    cat.truncated = false;
    line_len = 0;
    line_over = false;
    end_ok = false;
    end_error = NULL;
    to_send = !sent || !rp_send(cmd);
    if (to_send)
        rp_list_close();
}

static void start(bool top, const char *query)
{
    char q[WEBRADIO_QUERY_MAX];
    snprintf(q, sizeof q, "%s", query);          /* `query` peut être cat.query */
    cat.top = top;
    memcpy(cat.query, q, sizeof cat.query);
    cat.state = WEBRADIO_LIST_LOADING;
    cat.error = NULL;
    cat.number++;
    loading = true;
    asked_ms = platform_millis();
    seq++;
    ask();
}

/* La liste gardée répond-elle encore à cette demande ? */
static bool kept(bool top, const char *query)
{
    if (!cat.number || cat.top != top || (!top && strcmp(cat.query, query)))
        return false;
    return loading || (cat.state == WEBRADIO_LIST_READY && platform_millis() - cat.loaded_ms < KEEP_MS);
}

void webradio_open_find(const char *query)
{
    rp_lock();
    if (!kept(false, query))
        start(false, query);
    rp_unlock();
}

void webradio_open_top(void)
{
    rp_lock();
    if (!kept(true, ""))
        start(true, "");
    rp_unlock();
}

void webradio_retry(void)
{
    rp_lock();
    if (cat.number && !loading && cat.state != WEBRADIO_LIST_READY)
        start(cat.top, cat.query);
    rp_unlock();
}

void webradio_list(webradio_list_t *st)
{
    memset(st, 0, sizeof *st);
    rp_lock();
    st->state = cat.state;
    st->top = cat.top;
    memcpy(st->query, cat.query, sizeof st->query);
    st->count = cat.count;
    st->hidden = cat.hidden;
    st->truncated = cat.truncated;
    st->error = cat.error;
    st->list = cat.number;
    st->seq = seq;
    rp_unlock();
}

bool webradio_item(int index, webradio_t *out)
{
    rp_lock();
    bool ok = index >= 0 && index < cat.count;
    if (ok)
        *out = items[index];
    rp_unlock();
    return ok;
}

/* ---------------------------------------------------------------- réception */

/* Champ suivant d'une ligne, séparé par une tabulation */
static char *field(char **p)
{
    char *s = *p, *t = s ? strchr(s, '\t') : NULL;
    if (t)
        *t++ = 0;
    *p = t;
    return s ? s : "";
}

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
    memset(dst + n, 0, size - n);
}

static void on_line(char *s)
{
    char *p = s;
    const char *kind = field(&p);
    if (!strcmp(kind, "W")) {
        const char *codec = field(&p), *kbps = field(&p), *cc = field(&p), *name = field(&p), *url = field(&p);
        if (cat.count >= WEBRADIO_LIST_MAX || !name[0] || !url[0] || strlen(url) >= WEBRADIO_URL_MAX)
            return;                      /* une adresse coupée ne servirait à rien */
        webradio_t *it = &items[cat.count];
        memset(it, 0, sizeof *it);
        utf8_copy(it->name, sizeof it->name, name);
        strcpy(it->url, url);
        if (strlen(cc) == 2)
            memcpy(it->country, cc, 2);
        it->codec = codec[0] == 'A' ? 'A' : 'M';
        unsigned long k = strtoul(kbps, NULL, 10);
        it->kbps = k < 10000 ? (uint16_t)k : 0;
        cat.count++;
        seq++;                           /* chaque station s'affiche dès qu'elle arrive */
    } else if (!strcmp(kind, "N")) {
        unsigned long h = strtoul(field(&p), NULL, 10);
        cat.hidden = h < 65535 ? (uint16_t)h : 65535;
        cat.truncated = field(&p)[0] == '+';
        end_ok = true;
    } else if (!strcmp(kind, "E")) {
        end_error = webradio_error_text(field(&p));
    }
}

void wrcat_data(const uint8_t *p, uint32_t n)
{
    if (!loading)
        return;
    for (uint32_t i = 0; i < n; i++) {
        if (p[i] == '\n') {
            line[line_len] = 0;
            if (!line_over)
                on_line(line);
            line_len = 0;
            line_over = false;
        } else if (line_len < sizeof line - 1) {
            line[line_len++] = (char)p[i];
        } else {
            line_over = true;
        }
    }
}

static void fail(const char *why)
{
    cat.state = WEBRADIO_LIST_FAILED;
    cat.error = why;
    loading = false;
    to_send = false;
    seq++;
}

void wrcat_end(void)
{
    if (!loading)
        return;
    if (!end_ok) {
        fail(end_error ? end_error : webradio_error_text("DIR"));
        return;
    }
    cat.state = WEBRADIO_LIST_READY;
    cat.loaded_ms = platform_millis();
    loading = false;
    seq++;
}

void wrcat_poll(void)
{
    if (!loading)
        return;
    if (platform_millis() - asked_ms > (to_send ? SEND_MS : TIMEOUT_MS)) {
        fail(replay_error_text("MODEM"));
        rp_list_close();
    } else if (to_send) {
        ask();
    }
}

void wrcat_lost(void)
{
    if (loading)
        fail(replay_error_text("MODEM"));
}
