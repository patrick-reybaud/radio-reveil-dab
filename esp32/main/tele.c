#include "tele.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bugcat.h"

#ifdef ESP_PLATFORM
/* La tâche des commandes reçoit l'état, celle du serveur le lit */
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
static SemaphoreHandle_t lock;
#define LOCK() (lock ? xSemaphoreTake(lock, portMAX_DELAY) : pdFALSE)
#define UNLOCK() (void)(lock && xSemaphoreGive(lock))
#else
#define LOCK() ((void)0)
#define UNLOCK() ((void)0)
#endif

#define WATCH_MS 2000u          /* « TEL W » : la page regarde encore */
#define FULL_MS 10000u          /* « TEL ? » : l'état en entier, la radio a pu redémarrer entre-temps */
#define LIST_MS 8000u           /* « TEL LIST » redemandée si elle n'est pas arrivée entière */
#define SLOW_MS 60000u          /* radio muette (deux demandes sans réponse) : l'état redemandé une fois par minute */
#define MISSES 2
#define PRESETS 8
#define NAME 36

typedef struct {
    uint16_t sid;
    char name[34];
} station_t;

static struct {
    bool ready;                 /* tele_init() est passé */
    /* état */
    bool have;                  /* un « TEL E » est arrivé */
    uint32_t have_ms;
    int mode, vol, max, count;
    char src;
    unsigned sid, sig;          /* signature des présélections et de la liste, selon la radio */
    char name[48], text[48], more[48];
    /* présélections et stations */
    char preset_kind[PRESETS];
    char preset[PRESETS][NAME];
    unsigned preset_got;        /* un bit par présélection reçue depuis le début de la liste */
    station_t *st;
    int cap, n, expect;         /* reçues ; attendues (« TEL L »), -1 tant que la liste n'est pas entière */
    /* demandes à la radio */
    bool asked;                 /* au moins une demande est partie */
    bool pending;               /* la dernière demande de l'état est restée sans réponse jusqu'ici */
    int misses;                 /* demandes de suite sans réponse */
    uint32_t watch_ms, full_ms, list_ms;
    bool list_asked;
} t = {.expect = -1};

void tele_init(void *memory, size_t size)
{
#ifdef ESP_PLATFORM
    if (!lock)
        lock = xSemaphoreCreateMutex();
#endif
    LOCK();
    t.st = memory;
    t.cap = memory ? (int)(size / sizeof(station_t)) : 0;
    if (t.cap > TELE_STATIONS)
        t.cap = TELE_STATIONS;
    t.ready = true;
    UNLOCK();
}

static void copy(char *dst, size_t size, const char *src)
{
    snprintf(dst, size, "%s", src);
}

bool tele_command(const char *cmd, uint32_t now_ms)
{
    if (strncmp(cmd, "TEL ", 4))
        return false;
    const char *a = cmd + 4;
    if (!t.ready)
        return true;            /* pas encore de serveur, donc pas de page : sans objet */
    LOCK();
    t.pending = false;          /* elle parle : c'est une radio qui connaît la télécommande */
    t.misses = 0;
    if (a[0] == 'E' && a[1] == ' ') {
        int mode, vol, max, count;
        unsigned sid, sig = 0;
        char src;
        if (sscanf(a + 2, "%d %d %d %c %x %d %x", &mode, &vol, &max, &src, &sid, &count, &sig) >= 6) {
            /* les présélections ou les stations ont changé : la liste gardée ne vaut plus */
            if (t.have && (count != t.count || sig != t.sig)) {
                t.n = 0;
                t.preset_got = 0;
                t.expect = -1;
                t.list_asked = false;
            }
            t.mode = mode;
            t.vol = vol;
            t.max = max;
            t.src = src;
            t.sid = sid;
            t.count = count;
            t.sig = sig;
            t.have = true;
            t.have_ms = now_ms;
        }
    } else if (a[0] == 'N' && (a[1] == ' ' || !a[1])) {
        copy(t.name, sizeof t.name, a[1] ? a + 2 : "");
    } else if (a[0] == 'T' && (a[1] == ' ' || !a[1])) {
        copy(t.text, sizeof t.text, a[1] ? a + 2 : "");
    } else if (a[0] == 'U' && (a[1] == ' ' || !a[1])) {
        copy(t.more, sizeof t.more, a[1] ? a + 2 : "");
    } else if (a[0] == 'K' && a[1] == ' ') {
        char *end;
        long n = strtol(a + 2, &end, 10);
        bool ok = n >= 1 && n <= PRESETS && end[0] == ' ' && end[1] && (end[2] == ' ' || !end[2]);
        if (n == 1) {           /* la liste repart du début */
            t.n = 0;
            t.preset_got = 0;
            t.expect = -1;
        }
        if (ok) {
            t.preset_kind[n - 1] = end[1];
            copy(t.preset[n - 1], NAME, end[2] ? end + 3 : "");
            t.preset_got |= 1u << (n - 1);
        }
    } else if (a[0] == 'S' && a[1] == ' ') {
        char *end, *end2;
        long i = strtol(a + 2, &end, 10);
        unsigned long sid = *end == ' ' ? strtoul(end + 1, &end2, 16) : 0;
        /* dans l'ordre, sans trou : un message perdu, et la liste est redemandée plutôt que rendue fausse */
        if (*end == ' ' && i == t.n && i < t.cap && sid && sid <= 0xFFFF && (*end2 == ' ' || !*end2)) {
            t.st[i].sid = (uint16_t)sid;
            copy(t.st[i].name, sizeof t.st[i].name, *end2 ? end2 + 1 : "");
            t.n = (int)i + 1;
        }
    } else if (a[0] == 'L' && a[1] == ' ') {
        long n = strtol(a + 2, NULL, 10);
        /* entière si tout est arrivé, les huit présélections comprises (un message perdu, et elle est
         * redemandée) ; des stations, si elles ne tiennent pas ici, on rend ce qu'on a, rien sans mémoire */
        if (t.preset_got == (1u << PRESETS) - 1 && (n == t.n || (n > t.n && t.n == t.cap)))
            t.expect = (int)n;
        else
            t.list_asked = false;       /* il en manque : à redemander */
    }
    UNLOCK();
    return true;
}

bool tele_due(uint32_t now_ms, bool list, char *msg, size_t size)
{
    bool due = false;
    if (!t.ready)
        return false;
    LOCK();
    /* Tant que la radio n'a pas répondu à la demande de son état, rien d'autre ne lui est dit ; deux
     * demandes sans réponse, et elle n'est plus redemandée qu'une fois par minute (tele.h). */
    bool mute = t.misses >= MISSES;
    if (!t.asked || now_ms - t.full_ms >= (mute ? SLOW_MS : FULL_MS)) {
        if (t.pending && t.misses < MISSES)
            t.misses++;
        copy(msg, size, "TEL ?");
        t.asked = t.pending = true;
        t.full_ms = t.watch_ms = now_ms;
        due = true;
    } else if (t.pending) {
        ;
    } else if (now_ms - t.watch_ms >= WATCH_MS) {
        copy(msg, size, "TEL W");
        t.watch_ms = now_ms;
        due = true;
    } else if (list && t.have && t.expect < 0 && (!t.list_asked || now_ms - t.list_ms >= LIST_MS)) {
        copy(msg, size, "TEL LIST");
        t.list_asked = true;
        t.list_ms = now_ms;
        t.n = 0;                /* chaque demande repart de rien : les morceaux d'un envoi d'avant ne comptent pas */
        t.preset_got = 0;
        due = true;
    }
    UNLOCK();
    return due;
}

/* Un nombre et rien d'autre, dans ses bornes */
static bool number(const char *s, int base, long min, long max, long *v)
{
    char *end;
    if (!*s || *s == ' ' || *s == '+' || *s == '-')
        return false;
    *v = strtol(s, &end, base);
    return !*end && *v >= min && *v <= max;
}

bool tele_order(const char *body, char *msg, size_t size)
{
    long v;
    if (!strcmp(body, "ON") || !strcmp(body, "OFF") || !strcmp(body, "NEXT") || !strcmp(body, "PREV") || !strcmp(body, "STOP") ||
        !strcmp(body, "SNOOZE") || !strcmp(body, "VOL+") || !strcmp(body, "VOL-"))
        snprintf(msg, size, "TEL %s", body);
    else if (!strncmp(body, "VOL ", 4) && number(body + 4, 10, 0, 100, &v))
        snprintf(msg, size, "TEL VOL %ld", v);
    else if (!strncmp(body, "P ", 2) && number(body + 2, 10, 1, PRESETS, &v))
        snprintf(msg, size, "TEL P %ld", v);
    else if (!strncmp(body, "SID ", 4) && number(body + 4, 16, 1, 0xFFFF, &v))
        snprintf(msg, size, "TEL SID %lX", (unsigned long)v);
    else
        return false;
    return true;
}

size_t tele_json(char *buf, size_t size, uint32_t now_ms, bool list)
{
    bugcat_doc_t d;
    bugcat_doc_begin(&d, buf, size);
    LOCK();
    if (!t.have) {
        bugcat_doc_json(&d, "{\"etat\":false}");
    } else {
        char src[2] = {t.src, 0}, head[160];
        /* `now_ms` est lu avant le verrou : un état arrivé entre-temps est plus récent que lui */
        uint32_t age = (int32_t)(now_ms - t.have_ms) > 0 ? now_ms - t.have_ms : 0;
        /* (la syntaxe est écrite telle quelle ; seuls les textes venus de la radio passent par la protection) */
        snprintf(head, sizeof head,
                 "{\"etat\":true,\"age\":%lu,\"mode\":%d,\"vol\":%d,\"max\":%d,\"n\":%d,\"sig\":\"%X\",\"sid\":\"%X\",\"src\":\"",
                 (unsigned long)age, t.mode, t.vol, t.max, t.count, t.sig, t.sid);
        bugcat_doc_json(&d, head);
        bugcat_doc_text(&d, src);
        bugcat_doc_json(&d, "\",\"nom\":\"");
        bugcat_doc_text(&d, t.name);
        bugcat_doc_json(&d, "\",\"texte\":\"");
        bugcat_doc_text(&d, t.text);
        if (t.more[0]) {
            bugcat_doc_text(&d, " ");
            bugcat_doc_text(&d, t.more);
        }
        bugcat_doc_json(&d, "\"");
        if (list && t.expect >= 0) {
            bugcat_doc_json(&d, ",\"presets\":[");
            for (int i = 0; i < PRESETS; i++) {
                char k[2] = {t.preset_kind[i] ? t.preset_kind[i] : '-', 0};
                bugcat_doc_json(&d, i ? ",{\"k\":\"" : "{\"k\":\"");
                bugcat_doc_text(&d, k);
                bugcat_doc_json(&d, "\",\"nom\":\"");
                bugcat_doc_text(&d, t.preset[i]);
                bugcat_doc_json(&d, "\"}");
            }
            bugcat_doc_json(&d, "],\"stations\":[");
            for (int i = 0; i < t.n; i++) {
                snprintf(head, sizeof head, "%s{\"sid\":\"%X\",\"nom\":\"", i ? "," : "", t.st[i].sid);
                bugcat_doc_json(&d, head);
                bugcat_doc_text(&d, t.st[i].name);
                bugcat_doc_json(&d, "\"}");
            }
            bugcat_doc_json(&d, "]");
        }
        bugcat_doc_json(&d, "}");
    }
    UNLOCK();
    if (d.over || d.len >= size)
        return 0;
    buf[d.len] = 0;
    return d.len;
}
