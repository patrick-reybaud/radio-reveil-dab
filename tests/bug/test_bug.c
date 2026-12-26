/* Déclaration d'un bug depuis l'écran de la radio, essayée sur le poste.
 *
 * Première partie : le vrai code de la radio (firmware/App/bt/bugctl.c) face au vrai assemblage du
 * titre côté module (esp32/main/bugcat.c), habillé comme esp32/main/bug.c le fait. Entre les deux, une
 * liaison qui a les limites de la vraie : 47 caractères par message, une file de 8, et des messages
 * qui se perdent. Ce qui est vérifié : le module ne déclare jamais autre chose que le titre saisi, une
 * seule fois, et la radio finit toujours par savoir ce qu'il en est.
 *
 * Seconde partie : les tickets. Un journal simulé, lu par morceaux comme chez la radio, est découpé en
 * messages par bugcat.c ; ils sont écrits dans le dossier donné en argument, avec le texte attendu à
 * côté, et verifier.py les relit comme GitHub le ferait (JSON, UTF-8, taille, lignes ni perdues ni
 * doublées, rien de ce qui doit être masqué).
 */
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "btlink_proto.h"
#include "bugcat.h"
#include "bugctl.h"
#include "journal.h"
#include "log.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); fails++; } } while (0)

/* ================================================================ première partie : le titre */

static uint32_t now_ms = 1000;
uint32_t platform_millis(void) { return now_ms; }

static char logged[400];
static int syncs;
void log_write(int level, const char *tag, const char *fmt, ...)
{
    va_list ap;
    int n = snprintf(logged, sizeof logged, "%d %s: ", level, tag);
    va_start(ap, fmt);
    vsnprintf(logged + n, sizeof logged - (size_t)n, fmt, ap);
    va_end(ap);
}
void journal_sync(uint32_t ms) { syncs++; }

#define QUEUE 8
static char queue[QUEUE][BL_MSG_MAX];
static int q_len, q_room = QUEUE;
static int sent_total, drop_at = -1;         /* numéro du message à perdre, -1 : aucun */
static int events_total, drop_event_at = -1;
static bool too_long;

bool btlink_send(const char *text)
{
    if (strlen(text) >= BL_MSG_MAX)
        too_long = true;             /* un message trop long serait tronqué par la vraie liaison */
    if (q_len >= q_room)
        return false;
    snprintf(queue[q_len++], BL_MSG_MAX, "%s", text);
    return true;
}

/* ---------------------------------------------------------------- faux module */

static bugcat_title_t cat;
static char want[200];               /* titre que le module doit recevoir */
static int jobs;                     /* travaux lancés */
static bool module_old, module_mute_after_ok;
static const char *module_error;     /* cause rendue à la place du ticket */
static bool job_running;
static char job_title[BUGCAT_TITLE_MAX + 1];
static bool done_valid;              /* ticket créé à l'instant : le même titre le redonne (bug.c) */
static char done_title[BUGCAT_TITLE_MAX + 1];
static bool link_on = true;          /* liaison coupée : rien ne passe, dans aucun sens */

static struct { char m[BL_MSG_MAX]; uint32_t due; } ev[16];
static int ev_len;

static void event_at(uint32_t delay, const char *fmt, ...)
{
    va_list ap;
    if (ev_len == 16)
        return;
    va_start(ap, fmt);
    vsnprintf(ev[ev_len].m, sizeof ev[ev_len].m, fmt, ap);   /* comme link_event() : 47 caractères */
    va_end(ap);
    ev[ev_len++].due = now_ms + delay;
}

static void module_command(const char *cmd)
{
    const char *why;
    if (module_old) {
        event_at(0, "ERR commande inconnue");
        return;
    }
    switch (bugcat_command(&cat, cmd, &why)) {
    case BUGCAT_NOT_MINE:
        event_at(0, "ERR commande inconnue");
        break;
    case BUGCAT_MORE:
        break;
    case BUGCAT_BAD:
        event_at(0, "BUG ERR %s", why);
        break;
    case BUGCAT_GO:
        CHECK(!strcmp(cat.title, want));     /* jamais autre chose que ce qui a été saisi */
        if (job_running) {
            event_at(0, strcmp(cat.title, job_title) ? "BUG ERR BUSY" : "BUG OK");
            break;
        }
        if (done_valid && !strcmp(cat.title, done_title)) {
            event_at(0, "BUG OK");
            event_at(0, "BUG DONE 12 3 %04x", bl_crc16((const uint8_t *)cat.title, strlen(cat.title)));
            break;
        }
        jobs++;
        job_running = true;
        snprintf(job_title, sizeof job_title, "%s", cat.title);
        event_at(0, "BUG OK");
        if (module_mute_after_ok)
            break;
        if (module_error && !strcmp(module_error, "JETON")) {
            event_at(10, "BUG ERR JETON");
            break;
        }
        event_at(20, "BUG P WIFI");
        if (module_error && (!strcmp(module_error, "WIFI") || !strcmp(module_error, "NOWIFI"))) {
            event_at(900, "BUG ERR %s", module_error);
            break;
        }
        event_at(1500, "BUG P JOURNAL");
        event_at(2500, "BUG P ENVOI");
        if (module_error) {
            event_at(3500, "BUG ERR %s", module_error);
            break;
        }
        event_at(4000, "BUG P SUITE 1 2");
        event_at(5000, "BUG P SUITE 2 2");
        event_at(6000, "BUG DONE 12 3 %04x", bl_crc16((const uint8_t *)cat.title, strlen(cat.title)));
        break;
    }
}

/* Dix millisecondes de vie des deux cartes : la radio envoie un message par échange */
static void run(uint32_t ms)
{
    for (uint32_t t = 0; t < ms; t += 10) {
        now_ms += 10;
        bugctl_poll();
        if (q_len && link_on) {
            char m[BL_MSG_MAX];
            memcpy(m, queue[0], sizeof m);
            memmove(queue[0], queue[1], sizeof queue[0] * (size_t)(QUEUE - 1));
            q_len--;
            if (sent_total++ != drop_at)
                module_command(m);
        }
        for (int i = 0; i < ev_len;) {
            if (ev[i].due > now_ms) {
                i++;
                continue;
            }
            char m[BL_MSG_MAX];
            memcpy(m, ev[i].m, sizeof m);
            memmove(&ev[i], &ev[i + 1], sizeof ev[0] * (size_t)(--ev_len - i));
            if (!strncmp(m, "BUG DONE", 8) || !strncmp(m, "BUG ERR", 7))
                job_running = strstr(m, "INCOMPLET") || strstr(m, "BUSY") ? job_running : false;
            if (!strncmp(m, "BUG DONE", 8) && !done_valid) {
                done_valid = true;
                snprintf(done_title, sizeof done_title, "%s", job_title);
            }
            if (events_total++ != drop_event_at && link_on)   /* dit pendant une coupure : perdu */
                bugctl_event(m);
        }
    }
}

static bugctl_status_t s;

static void reset(void)
{
    run(200);
    q_len = ev_len = 0;
    link_on = true;
    bugctl_link(false);
    now_ms += 11000;             /* une déclaration restée en route renonce : liaison absente trop longtemps */
    bugctl_poll();
    bugctl_link(true);
    bugctl_get(&s);
    bugctl_clear();
    done_valid = false;
    memset(&cat, 0, sizeof cat);
    jobs = sent_total = events_total = 0;
    drop_at = drop_event_at = -1;
    module_error = NULL;
    module_old = module_mute_after_ok = job_running = false;
    q_room = QUEUE;
    syncs = 0;
}

/* La liaison tombe `ms` millisecondes. `flush` : les messages en attente chez la radio sont perdus.
 * `restart` : le module a redémarré pendant ce temps, et tout oublié sauf ses réglages. */
static void link_cut(uint32_t ms, bool flush, bool restart)
{
    bugctl_link(false);
    link_on = false;
    if (flush)
        q_len = 0;
    run(ms);
    if (restart) {
        ev_len = 0;
        job_running = done_valid = false;
        memset(&cat, 0, sizeof cat);
    }
    link_on = true;
    bugctl_link(true);
}

/* Déclare un bug et attend la fin ; `expect` : le titre que le module doit recevoir */
static bugctl_phase_t declare(const char *typed, const char *expect, uint32_t ms)
{
    snprintf(want, sizeof want, "%s", expect);
    bugctl_report(typed);
    for (uint32_t t = 0; t < ms; t += 50) {
        run(50);
        bugctl_get(&s);
        if (s.phase == BUGCTL_DONE || s.phase == BUGCTL_FAILED)
            break;
        CHECK(bugctl_hold());        /* tant que ça dure, la radio ne s'endort pas */
    }
    bugctl_get(&s);
    return s.phase;
}

static void title_tests(void)
{
    static const char t80[] = "éééééééééééééééééééééééééééééééééééééééé";             /* 40 lettres de 2 octets */
    static const char t79[] = "Le réveil de 6 h 45 n'a pas sonné : l'écran est resté noir jusqu'à midi!!!";
    static const char emoji[] = "Plus de son 🔇 après la pause, même volume à fond 🔊🔊🔊";
    char longer[200], cut[BUGCTL_TITLE_MAX + 1];
    bugctl_link(true);

    /* --- Le cas courant */
    reset();
    CHECK(declare("Le réveil n'a pas sonné", "Le réveil n'a pas sonné", 20000) == BUGCTL_DONE);
    CHECK(s.number == 12 && s.parts == 3 && jobs == 1 && s.percent == 100);
    CHECK(syncs == 1 && strstr(logged, "ticket n° 12"));
    CHECK(!bugctl_hold());
    bugctl_clear();
    bugctl_get(&s);
    CHECK(s.phase == BUGCTL_IDLE);

    /* --- Titres de toutes sortes : 80 octets, coupés ni au milieu d'un caractère ni d'un message */
    CHECK(strlen(t80) == 80 && strlen(t79) == 79);
    reset();
    CHECK(declare(t80, t80, 20000) == BUGCTL_DONE && jobs == 1);
    reset();
    CHECK(declare(t79, t79, 20000) == BUGCTL_DONE && jobs == 1);
    reset();
    CHECK(declare(emoji, emoji, 20000) == BUGCTL_DONE && jobs == 1);
    reset();
    CHECK(declare("   espaces autour   ", "espaces autour", 20000) == BUGCTL_DONE);
    reset();
    CHECK(declare("x", "x", 20000) == BUGCTL_DONE);
    /* plus long que permis : coupé à 80 octets au plus, sur un caractère entier */
    snprintf(longer, sizeof longer, "a%s%s", t80, t80);
    snprintf(cut, sizeof cut, "a%.78s", t80);
    reset();
    CHECK(declare(longer, cut, 20000) == BUGCTL_DONE && strlen(s.title) == 79);
    /* rien que des espaces : rien n'est déclaré */
    reset();
    bugctl_report("    ");
    run(500);
    bugctl_get(&s);
    CHECK(s.phase == BUGCTL_IDLE && jobs == 0 && syncs == 0);

    /* --- Un message du titre se perd, n'importe lequel : le titre arrive quand même, une fois */
    for (int d = 0; d < 4; d++) {
        reset();
        drop_at = d;
        CHECK(declare(t79, t79, 40000) == BUGCTL_DONE);
        CHECK(jobs == 1);
    }
    /* --- Une réponse du module se perd */
    for (int d = 0; d < 7; d++) {
        reset();
        drop_event_at = d;
        bugctl_phase_t p = declare(t79, t79, 120000);
        /* « BUG DONE » perdu : la radio renvoie le titre au module resté muet, qui redit le ticket */
        CHECK(p == BUGCTL_DONE && s.number == 12 && s.parts == 3);
        CHECK(jobs == 1);            /* jamais deux tickets pour une déclaration */
    }
    /* --- File de la liaison pleine au moment de l'envoi */
    reset();
    q_room = 1;
    snprintf(want, sizeof want, "%s", t79);
    bugctl_report(t79);
    run(1000);
    q_room = QUEUE;
    CHECK(declare(t79, t79, 40000) == BUGCTL_DONE && jobs == 1);

    /* --- Ce qui peut mal tourner, dit en clair */
    static const struct { const char *cause, *word; } errs[] = {
        {"JETON", "jeton"}, {"NOWIFI", "Wi-Fi"}, {"WIFI", "Wi-Fi"}, {"NET", "injoignable"}, {"REFUS", "refuse"},
        {"DROIT", "Issues"}, {"MEM", "mémoire"}, {"GITHUB 422", "422"}, {"AUTRE CHOSE", "AUTRE CHOSE"},
        {"BUSY", "mise à jour"},
    };
    for (unsigned i = 0; i < sizeof errs / sizeof errs[0]; i++) {
        reset();
        module_error = errs[i].cause;
        CHECK(declare("Titre", "Titre", 20000) == BUGCTL_FAILED);
        CHECK(strstr(s.error, errs[i].word) != NULL);
        CHECK(!strcmp(s.title, "Titre") && !bugctl_hold());
    }
    /* --- Module d'avant la 0.15.0 : il ne connaît pas la commande */
    reset();
    module_old = true;
    CHECK(declare("Titre", "Titre", 20000) == BUGCTL_FAILED && strstr(s.error, "ne répond pas"));
    /* --- Module qui se tait après avoir pris le titre */
    reset();
    module_mute_after_ok = true;
    CHECK(declare("Titre", "Titre", 120000) == BUGCTL_FAILED && strstr(s.error, "ne répond plus"));
    /* --- Liaison perdue en route */
    reset();
    snprintf(want, sizeof want, "Titre");
    bugctl_report("Titre");
    run(1000);
    bugctl_get(&s);
    CHECK(s.phase == BUGCTL_WORKING && s.step && s.percent > 5);
    {
        /* La radio attend le module dix secondes, le dit à l'écran au bout d'une et demie, ne dort pas */
        const char *step = s.step;
        bugctl_link(false);
        link_on = false;
        bugctl_get(&s);
        CHECK(s.phase == BUGCTL_WORKING && s.step == step);
        run(1000);
        bugctl_get(&s);
        CHECK(s.phase == BUGCTL_WORKING && s.step == step && bugctl_hold());
        run(1000);
        bugctl_get(&s);
        CHECK(s.phase == BUGCTL_WORKING && strstr(s.step, "reprend") && bugctl_hold());
        run(7500);
        bugctl_get(&s);
        CHECK(s.phase == BUGCTL_WORKING);
        run(1000);
        bugctl_get(&s);
        CHECK(s.phase == BUGCTL_FAILED && strstr(s.error, "perdue") && !bugctl_hold());
        link_on = true;
        bugctl_link(true);
    }
    /* --- Coupure longue, puis retour : l'étape d'avant revient à l'écran, et le ticket se fait */
    reset();
    snprintf(want, sizeof want, "Titre");
    bugctl_report("Titre");
    run(1000);
    bugctl_get(&s);
    {
        const char *step = s.step;
        bugctl_link(false);
        link_on = false;
        run(2000);
        bugctl_get(&s);
        CHECK(strstr(s.step, "reprend"));
        link_on = true;
        bugctl_link(true);
        bugctl_get(&s);
        CHECK(s.phase == BUGCTL_WORKING && s.step == step);
    }
    CHECK(declare("Titre", "Titre", 20000) == BUGCTL_DONE && jobs == 1 && s.number == 12);
    /* --- La liaison saute au démarrage du Wi-Fi du module (0,2 s sur le poste), ou plus longtemps, à
     *     n'importe quel moment, messages en attente perdus ou non : un ticket, un seul. Ce que le
     *     module a dit pendant la coupure est perdu, y compris « ticket créé ». */
    for (int flush = 0; flush < 2; flush++)
        for (uint32_t len = 200; len <= 3000; len += 2800)
            for (uint32_t at = 0; at <= 6400; at += 50) {
                reset();
                snprintf(want, sizeof want, "La radio saute après le journal de 13 h");
                bugctl_report(want);
                run(at);
                bugctl_get(&s);
                if (s.phase != BUGCTL_SENDING && s.phase != BUGCTL_WORKING)
                    break;
                link_cut(len, flush, false);
                CHECK(declare("ignoré : une déclaration est en route", want, 20000) == BUGCTL_DONE);
                CHECK(jobs == 1 && s.number == 12 && s.parts == 3 && s.percent == 100);
                if (jobs != 1 || s.phase != BUGCTL_DONE)
                    printf("  coupure de %u ms à %u ms, file %s : %d travaux, %s\n", (unsigned)len, (unsigned)at,
                           flush ? "perdue" : "gardée", jobs, s.error);
            }
    /* --- Le titre renvoyé après la coupure se perd lui aussi, message après message : un ticket quand même */
    for (int lost = 0; lost < 8; lost++) {
        reset();
        snprintf(want, sizeof want, "Un titre assez long pour partir en deux messages, et même un peu plus");
        bugctl_report(want);
        run(5800);                   /* la coupure emporte « ticket créé » */
        link_cut(300, true, false);
        drop_at = sent_total + lost;
        CHECK(declare("ignoré", want, 20000) == BUGCTL_DONE && jobs == 1 && s.number == 12);
    }
    /* --- La réponse au titre renvoyé se perd : il repart */
    for (int lost = 0; lost < 3; lost++) {
        reset();
        snprintf(want, sizeof want, "Titre");
        bugctl_report(want);
        run(5800);
        link_cut(300, false, false);
        drop_event_at = events_total + lost;
        CHECK(declare("ignoré", want, 20000) == BUGCTL_DONE && jobs == 1 && s.number == 12);
    }
    /* --- Le module a redémarré pendant la coupure : il a tout oublié, le titre renvoyé relance le travail */
    for (uint32_t at = 0; at <= 5000; at += 250) {
        reset();
        snprintf(want, sizeof want, "Titre");
        bugctl_report(want);
        run(at);
        int before = jobs;
        link_cut(3000, true, true);
        CHECK(declare("ignoré", want, 20000) == BUGCTL_DONE && jobs == before + 1 && s.number == 12);
    }
    /* --- L'échec dit pendant la coupure est perdu : le titre renvoyé fait réessayer, et l'échec est dit */
    reset();
    module_error = "NET";
    snprintf(want, sizeof want, "Titre");
    bugctl_report(want);
    run(3400);
    link_cut(300, false, false);
    CHECK(declare("ignoré", want, 20000) == BUGCTL_FAILED && strstr(s.error, "injoignable") && jobs == 2);
    /* --- Liaison qui ne tient pas : la radio renonce au lieu d'attendre sans fin */
    reset();
    module_mute_after_ok = true;
    snprintf(want, sizeof want, "Titre");
    bugctl_report(want);
    run(500);
    for (int i = 0; i < 4; i++) {
        link_cut(200, false, false);
        run(500);
        bugctl_get(&s);
        CHECK(s.phase == BUGCTL_WORKING);
    }
    bugctl_link(false);
    bugctl_get(&s);
    CHECK(s.phase == BUGCTL_FAILED && strstr(s.error, "instable") && !bugctl_hold());
    bugctl_link(true);
    /* --- Refus d'un second envoi du titre, arrivé alors que le module travaille déjà : sans effet */
    reset();
    snprintf(want, sizeof want, "Titre");
    bugctl_report("Titre");
    run(1000);
    bugctl_event("BUG ERR INCOMPLET");
    bugctl_event("BUG ERR TITRE");
    bugctl_get(&s);
    CHECK(s.phase == BUGCTL_WORKING);
    CHECK(declare("Titre", "Titre", 20000) == BUGCTL_DONE && jobs == 1);
    /* --- Refus du titre pendant l'envoi (deux envois mêlés chez le module) : l'envoi est refait */
    reset();
    snprintf(want, sizeof want, "Titre");
    bugctl_report("Titre");
    bugctl_event("BUG ERR TITRE");
    bugctl_get(&s);
    CHECK(s.phase == BUGCTL_SENDING);
    CHECK(declare("Titre", "Titre", 20000) == BUGCTL_DONE && jobs == 1);
    /* --- Issue d'une déclaration plus ancienne, arrivée pendant une nouvelle : ce n'est pas la sienne */
    reset();
    module_mute_after_ok = true;
    snprintf(want, sizeof want, "Nouveau titre");
    bugctl_report("Nouveau titre");
    run(500);
    bugctl_event("BUG DONE 7 2 1234");           /* CRC d'un autre titre */
    bugctl_get(&s);
    CHECK(s.phase == BUGCTL_WORKING && s.number == 0);
    {
        char m[BL_MSG_MAX];
        snprintf(m, sizeof m, "BUG DONE 8 1 %04x", bl_crc16((const uint8_t *)"Nouveau titre", 13));
        bugctl_event(m);
    }
    bugctl_get(&s);
    CHECK(s.phase == BUGCTL_DONE && s.number == 8 && s.parts == 1);
    /* --- Ticket créé dont GitHub n'a pas rendu le numéro : créé quand même, sans numéro */
    reset();
    module_mute_after_ok = true;
    snprintf(want, sizeof want, "Titre");
    bugctl_report("Titre");
    run(500);
    {
        char m[BL_MSG_MAX];
        snprintf(m, sizeof m, "BUG DONE 0 1 %04x", bl_crc16((const uint8_t *)"Titre", 5));
        bugctl_event(m);
    }
    bugctl_get(&s);
    CHECK(s.phase == BUGCTL_DONE && s.number == 0);
    /* --- Module non relié */
    reset();
    bugctl_link(false);
    bugctl_report("Titre");
    bugctl_get(&s);
    CHECK(s.phase == BUGCTL_FAILED && strstr(s.error, "relié") && jobs == 0);
    bugctl_link(true);
    /* --- Une seconde déclaration pendant la première : ignorée */
    reset();
    snprintf(want, sizeof want, "Premier");
    bugctl_report("Premier");
    run(300);
    bugctl_report("Second");
    bugctl_get(&s);
    CHECK(!strcmp(s.title, "Premier"));
    CHECK(declare("Second", "Premier", 20000) == BUGCTL_DONE && jobs == 1 && !strcmp(s.title, "Premier"));
    /* --- Après un échec, on peut recommencer */
    reset();
    module_error = "NET";
    CHECK(declare("Titre", "Titre", 20000) == BUGCTL_FAILED);
    module_error = NULL;
    job_running = false;
    CHECK(declare("Titre", "Titre", 20000) == BUGCTL_DONE && jobs == 2);
    /* --- Événements hors de propos : sans effet */
    reset();
    bugctl_event("BUG DONE 99 1");
    bugctl_event("BUG ERR NET");
    bugctl_event("BUG P WIFI");
    bugctl_get(&s);
    CHECK(s.phase == BUGCTL_IDLE);

    CHECK(!too_long);

    /* --- Commandes quelconques chez le module : rien ne déborde, rien n'est déclaré à tort */
    unsigned x = 12345;
    bugcat_title_t t;
    memset(&t, 0, sizeof t);
    for (int i = 0; i < 200000; i++) {
        char m[BL_MSG_MAX];
        static const char *const heads[] = {"BUG T ", "BUG + ", "BUG GO ", "BUG ", "BUG GO 3 ", ""};
        int n = snprintf(m, sizeof m, "%s", heads[(x = x * 1103515245u + 12345u) >> 16 & 7 ? (x >> 20) % 6 : 0]);
        int len = (int)((x = x * 1103515245u + 12345u) >> 16) % (BL_MSG_MAX - n);
        for (int k = 0; k < len; k++)
            m[n + k] = (char)(1 + ((x = x * 1103515245u + 12345u) >> 16) % 255);
        m[n + len] = 0;
        const char *why;
        if (bugcat_command(&t, m, &why) == BUGCAT_GO)
            CHECK(strlen(t.title) <= BUGCAT_TITLE_MAX && strlen(t.title) > 0);
        CHECK(strlen(t.title) <= BUGCAT_TITLE_MAX);
    }
}

/* ================================================================ seconde partie : les tickets */

static const char *out_dir;

/* Le journal : un texte continu, découpé en blocs de `cap` octets numérotés à partir de `first` */
static uint8_t *jr;
static uint32_t jr_len;              /* octets écrits (le journal « vivant ») */
static uint32_t jr_cap, jr_first;
static int rd_absent = -1;           /* bloc effacé entre-temps */
static int rd_silent_after = -1;     /* la radio se tait après tant de lectures */
static bool rd_odd;                  /* rend un nombre impair d'octets quand elle le peut */
static int rd_calls;
static uint32_t rd_piece = 16384;

/* Lignes du journal : où elles sont, et ce qu'on doit en lire dans un ticket */
typedef struct {
    uint32_t pos, end;               /* premier octet, position de son retour à la ligne */
    char *expect;
} line_t;
static line_t *lines;
static int n_lines;

static bugcat_rd_t rd(void *ctx, uint32_t seq, uint32_t off, uint8_t *buf, uint32_t cap, uint32_t *got)
{
    CHECK(!(off & 1u));              /* la radio ne lit qu'à partir d'une position paire */
    if (rd_silent_after >= 0 && rd_calls++ >= rd_silent_after)
        return BUGCAT_RD_SILENT;
    uint32_t last = jr_first + (jr_len ? (jr_len - 1) / jr_cap : 0);
    if (seq < jr_first || seq > last || (int)seq == rd_absent)
        return BUGCAT_RD_ABSENT;
    uint32_t len = seq == last ? jr_len - (last - jr_first) * jr_cap : jr_cap;
    uint32_t n = off >= len ? 0 : len - off;
    if (n > rd_piece)
        n = rd_piece;
    if (n > cap)
        n = cap;
    /* (au moins deux octets quand il y en a deux : sinon ce serait ne rien rendre de neuf) */
    if (rd_odd && n > 2 && !(n & 1u))
        n--;
    memcpy(buf, jr + (size_t)(seq - jr_first) * jr_cap + off, n);
    *got = n;
    return BUGCAT_RD_OK;
}

static unsigned rnd_state;
static unsigned rnd(unsigned n)
{
    rnd_state = rnd_state * 1103515245u + 12345u;
    return (rnd_state >> 16) % n;
}

static void add_raw(const char *raw, size_t n, const char *expect)
{
    lines = realloc(lines, sizeof *lines * (size_t)(n_lines + 1));
    jr = realloc(jr, jr_len + n + 3);
    line_t *l = &lines[n_lines++];
    l->pos = jr_len;
    memcpy(jr + jr_len, raw, n);
    jr_len += (uint32_t)n;
    if (!(n & 1u))
        jr[jr_len++] = ' ';          /* une ligne a un nombre pair d'octets, retour à la ligne compris */
    l->end = jr_len;
    jr[jr_len++] = '\n';
    l->expect = expect ? strdup(expect) : NULL;
}

/* Une ligne de la sorte `kind` : `raw` ce que la radio a écrit, `expect` ce que le ticket doit dire */
static void add_line(int i, int kind)
{
    char raw[900], expect[900], head[64];
    snprintf(head, sizeof head, "2026-12-%02d %02d:%02d:%02d.%03d %c %c ", 1 + i / 5000 % 28, i / 3600 % 24, i / 60 % 60, i % 60,
             i * 7 % 1000, i % 3 ? 'R' : 'M', "IWE"[i % 7 % 3]);
    size_t n;
    switch (kind) {
    case 1:
        snprintf(raw, sizeof raw, "%swifi: connected with Livebox-7A3C, bssid = a4:3e:51:12:34:%02x, canal %d", head, i % 256, i % 13);
        snprintf(expect, sizeof expect, "%swifi: connected with (réseau), bssid = a4:3e:51:xx:xx:xx, canal %d", head, i % 13);
        break;
    case 2:
        snprintf(raw, sizeof raw, "%sbt: téléphone iPhone de Camille (F0:99:B6:AB:CD:EF) relié, enceinte JBL Flip 5", head);
        snprintf(expect, sizeof expect, "%sbt: téléphone (téléphone) (F0:99:B6:xx:xx:xx) relié, enceinte (enceinte)", head);
        break;
    case 3:
        snprintf(raw, sizeof raw, "%sshell: commande `bt ```status```` reçue, \"guillemets\" et \\ barre", head);
        snprintf(expect, sizeof expect, "%sshell: commande 'bt '''status'''' reçue, \"guillemets\" et \\ barre", head);
        break;
    case 4:
        /* un octet qui n'est pas de l'UTF-8, un caractère coupé en fin de ligne, une tabulation */
        snprintf(raw, sizeof raw, "%sdab: station FRANCE INT\xC9R\tDLS : caf\xC3", head);
        snprintf(expect, sizeof expect, "%sdab: station FRANCE INT?R DLS : caf?", head);
        break;
    case 5:
        /* une heure qui ressemble à une adresse, une adresse trop longue pour en être une, une IPv4 */
        snprintf(raw, sizeof raw, "%snet: 12:34:56 puis 00:11:22:33:44:55:66 et 192.168.1.%d, masque 255.255.255.0", head, i % 255);
        snprintf(expect, sizeof expect, "%s", raw);
        break;
    case 6:
        snprintf(raw, sizeof raw, "%sapp: réveil « Été à Sète » prêt, 6 h 45 — ça ira ? € ✓ 日本 🎵", head);
        snprintf(expect, sizeof expect, "%s", raw);
        break;
    case 8: {
        /* Noms que le poste ne connaît plus au moment du ticket : reconnus à la forme de la ligne */
        static const struct { const char *raw, *expect; } named[] = {
            {"bt: ← WFOUND -47 1 Bbox-Voisin du 3e", "bt: ← WFOUND -47 1 (réseau)"},
            {"bt: ← WCFG 1 Ancien Réseau", "bt: ← WCFG 1 (réseau)"},
            {"bt: ← WCFG 0", "bt: ← WCFG 0"},
            {"bt: ← FOUND 5C:F3:70:11:22:33 -61 Casque de Dominique", "bt: ← FOUND 5C:F3:70:xx:xx:xx -61 (appareil)"},
            {"bt: ← SINK NAME Pixel de Dominique", "bt: ← SINK NAME (appareil)"},
            {"bt: ← SPK NAME Enceinte de la cuisine", "bt: ← SPK NAME (appareil)"},
            {"bt: ← META T Chanson écoutée hier", "bt: ← META T (titre)"},
            {"bt: ← META A Artiste", "bt: ← META A (titre)"},
            {"bt: ← UPDATE AP Tuner-Voisin 192.168.4.1", "bt: ← UPDATE AP (réseau)"},
            {"bt: ← SINK ON 5C:F3:70:11:22:33", "bt: ← SINK ON 5C:F3:70:xx:xx:xx"},
            {"main: commande : SPK CONNECT 00:1A:7D:44:55:66 Barre de son", "main: commande : SPK CONNECT 00:1A:7D:xx:xx:xx (appareil)"},
            {"link: événement perdu (file pleine) : WFOUND -80 0 Freebox-Voisin", "link: événement perdu (file pleine) : WFOUND -80 0 (réseau)"},
            {"bt: connexion à l'enceinte 00:1A:7D:44:55:66 (Barre de son), essai 2", "bt: connexion à l'enceinte 00:1A:7D:xx:xx:xx (enceinte), essai 2"},
            {"bt: l'enceinte Barre de son est revenue d'elle-même", "bt: l'enceinte (enceinte) est revenue d'elle-même"},
            {"bt: enceinte Barre de son injoignable (0x04), essai 1", "bt: enceinte (enceinte) injoignable (0x04), essai 1"},
            {"bt: enceinte Barre de son reliée", "bt: enceinte (enceinte) reliée"},
            {"bt: haut-parleur du poste coupé (enceinte Bluetooth)", "bt: haut-parleur du poste coupé (enceinte Bluetooth)"},
            {"net: relié au réseau Ancien Réseau, adresse 192.168.0.12", "net: relié au réseau (réseau), adresse 192.168.0.12"},
            {"net: réseau Ancien Réseau injoignable (cause 201)", "net: réseau (réseau) injoignable (cause 201)"},
            {"wifi:connected with Ancien Réseau, aid = 2, channel 6, BW20, bssid = 00:11:22:33:44:55",
             "wifi:connected with (réseau), aid = 2, channel 6, BW20, bssid = 00:11:22:xx:xx:xx"},
            {"bt: ← NET STA 192.168.1.42", "bt: ← NET STA 192.168.1.42"},
            {"bt: ← SPK FAIL 04", "bt: ← SPK FAIL 04"},
        };
        unsigned k = (unsigned)i % (sizeof named / sizeof named[0]);
        snprintf(raw, sizeof raw, "%s%s", head, named[k].raw);
        snprintf(expect, sizeof expect, "%s%s", head, named[k].expect);
        break;
    }
    case 7: {
        /* deux octets de flash effacée au milieu d'une ligne */
        int k = snprintf(raw, sizeof raw, "%sjournal: avant", head);
        raw[k] = raw[k + 1] = (char)0xFF;
        snprintf(raw + k + 2, sizeof raw - (size_t)k - 2, " après");
        snprintf(expect, sizeof expect, "%sjournal: avant après", head);
        n = (size_t)k + 2 + strlen(" après");
        add_raw(raw, n, expect);
        return;
    }
    default:
        snprintf(raw, sizeof raw, "%smod%d: ligne %06d %.*s", head, i % 9, i, (int)rnd(90),
                 "abcdefghijklmnopqrstuvwxyz0123456789 ABCDEFGHIJKLMNOPQRSTUVWXYZ abcdefghijklmnopqrstuvwxyz0123456789");
        /* les espaces de fin sont du remplissage */
        n = strlen(raw);
        while (n && raw[n - 1] == ' ')
            raw[--n] = 0;
        snprintf(expect, sizeof expect, "%s", raw);
        break;
    }
    add_raw(raw, strlen(raw), expect);
}

static void journal_free(void)
{
    for (int i = 0; i < n_lines; i++)
        free(lines[i].expect);
    free(lines);
    free(jr);
    lines = NULL;
    jr = NULL;
    n_lines = 0;
    jr_len = 0;
}

static void journal_build(uint32_t want_len, uint32_t cap, uint32_t first, unsigned seed, bool plain)
{
    journal_free();
    jr_cap = cap;
    jr_first = first;
    rnd_state = seed;
    for (int i = 0; jr_len < want_len; i++)
        add_line(i, plain || rnd(4) ? 0 : 1 + (int)rnd(8));
}

static jrncat_state_t sim_state(void)
{
    jrncat_state_t st = {.ok = jr_len != 0, .cap = jr_cap};
    if (jr_len) {
        st.first = jr_first;
        st.last = jr_first + (jr_len - 1) / jr_cap;
        st.fill = jr_len - (st.last - st.first) * jr_cap;
    }
    return st;
}

static void save(const char *name, int k, const char *data, size_t n)
{
    char path[512];
    if (k >= 0)
        snprintf(path, sizeof path, "%s/%s_%d.json", out_dir, name, k);
    else
        snprintf(path, sizeof path, "%s/%s.attendu", out_dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) {
        printf("ÉCHEC : %s ne s'ouvre pas\n", path);
        fails++;
        return;
    }
    fwrite(data, 1, n, f);
    fclose(f);
}

static const char ETAT[] = "{\"version\":\"0.16.0\",\"compile\":\"Dec 26 2026 10:00:00\",\"heure\":\"2026-12-26 14:03:22\","
                           "\"marche\":\"86400\",\"reset\":\"mise sous tension\",\"source\":\"DAB+\",\"ecoute\":\"FRANCE INTER\","
                           "\"volume\":\"12\",\"tuner\":\"présent (version 10)\",\"telephone\":\"iPhone de Camille\","
                           "\"enceinte\":\"Enceinte \\\"du salon\\\" \\\\ JBL\",\"tas\":\"61234\",\"inconnue\":\"valeur\"}";
static const char MODULE[] = "- Version : 0.15.0\n- En marche depuis (s) : 1234\n";

typedef struct {
    int parts;                       /* messages écrits */
    uint32_t lines, dropped;
    bool complete;                   /* la radio a tout rendu */
} made_t;

/* Écrit les messages d'un ticket comme le fait bug.c, d'après l'état `snap` du journal. Les lignes
 * attendues vont dans <nom>.attendu, si `expect` le demande. */
static made_t make(const char *name, const char *title, const jrncat_state_t *snap, uint32_t part0, uint32_t partn, size_t cap,
                   uint32_t piece_cap, bool expect)
{
    made_t m = {.complete = true};
    char *doc = malloc(cap);
    uint8_t *piece = malloc(piece_cap + 1);
    uint32_t total = bugcat_total(snap), a = 0, b = 0;
    int parts = bugcat_parts(total, part0, partn);
    bugcat_doc_t d;
    static bugcat_log_t l;
    CHECK(parts <= BUGCAT_PARTS);
    for (int k = 0; k < (parts ? parts : 1); k++) {
        bugcat_doc_begin(&d, doc, cap);
        if (k == 0)
            bugcat_issue_begin(&d, title, ETAT, MODULE, "Les dernières lignes du journal du poste.");
        else
            bugcat_comment_begin(&d, k, parts - 1);
        bugcat_log_begin(&l, &d, BUGCAT_BODY_MAX - BUGCAT_END_KEEP, BUGCAT_END_KEEP, false);
        bugcat_log_mask(&l, "Livebox-7A3C", "(réseau)");
        bugcat_log_mask(&l, "iPhone de Camille", "(téléphone)");
        bugcat_log_mask(&l, "JBL Flip 5", "(enceinte)");
        bugcat_log_mask(&l, "abc", "(trop court)");     /* refusé : il se trouverait partout */
        if (total) {
            CHECK(bugcat_part(total, part0, partn, k, &a, &b));
            CHECK(a < b && b <= total && !(a & 1u));
            if (!bugcat_log_range(&l, snap, a, b, rd, NULL, piece, piece_cap))
                m.complete = false;
        }
        bugcat_log_end(&l);
        bool ok = bugcat_doc_end(&d, &l);
        CHECK(ok);
        CHECK(d.len < cap && d.buf[d.len] == 0 && strlen(d.buf) == d.len);
        CHECK(d.text <= BUGCAT_BODY_MAX);
        save(name, k, d.buf, d.len);
        m.parts++;
        m.lines += l.lines;
        m.dropped += l.dropped;
    }
    CHECK(!bugcat_part(total, part0, partn, parts > BUGCAT_PARTS ? parts : BUGCAT_PARTS + 40, &a, &b) || total > 0);
    if (expect) {
        /* Le plus ancien message commence après le premier retour à la ligne à partir de a - 2 */
        uint32_t oldest_a = 0, x;
        if (parts)
            bugcat_part(total, part0, partn, parts - 1, &oldest_a, &x);
        int from = 0;
        if (oldest_a >= 2)
            while (from < n_lines && lines[from].end < oldest_a - 2)
                from++;
        if (oldest_a >= 2)
            from++;
        size_t n = 0, size = jr_len + (size_t)n_lines * 16 + 16;
        char *text = malloc(size);
        uint32_t count = 0;
        for (int i = from; i < n_lines; i++, count++)
            n += (size_t)snprintf(text + n, size - n, "%s\n", lines[i].expect);
        save(name, -1, text, n);
        free(text);
        if (m.lines != count)
            printf("   %s : %lu lignes écrites, %lu attendues\n", name, (unsigned long)m.lines, (unsigned long)count);
        CHECK(m.lines == count);     /* compte dit dans le ticket = lignes attendues */
        CHECK(m.dropped == 0);
    }
    free(doc);
    free(piece);
    return m;
}

static void ticket_tests(void)
{
    jrncat_state_t st;
    made_t m;
    uint32_t a, b;

    /* --- Découpage : les messages se suivent sans trou, du plus récent au plus ancien */
    CHECK(bugcat_parts(0, BUGCAT_PART0, BUGCAT_PARTN) == 0);
    CHECK(bugcat_parts(1000, BUGCAT_PART0, BUGCAT_PARTN) == 1);
    CHECK(bugcat_parts(BUGCAT_PART0, BUGCAT_PART0, BUGCAT_PARTN) == 1);
    CHECK(bugcat_parts(BUGCAT_PART0 + 2, BUGCAT_PART0, BUGCAT_PARTN) == 2);
    CHECK(bugcat_parts(4u * 1024 * 1024, BUGCAT_PART0, BUGCAT_PARTN) == BUGCAT_PARTS);
    CHECK(bugcat_part(300000, 56000, 60000, 0, &a, &b) && a == 244000 && b == 300000);
    CHECK(bugcat_part(300000, 56000, 60000, 1, &a, &b) && a == 184000 && b == 244000);
    CHECK(bugcat_part(100000, 56000, 60000, 1, &a, &b) && a == 0 && b == 44000);
    CHECK(!bugcat_part(100000, 56000, 60000, 2, &a, &b));
    st = (jrncat_state_t){.ok = true, .first = 7, .last = 9, .fill = 40000, .cap = 131056};
    CHECK(bugcat_total(&st) == 302112);
    st.ok = false;
    CHECK(bugcat_total(&st) == 0);
    st = (jrncat_state_t){.ok = true};
    CHECK(bugcat_total(&st) == 0);   /* journal vide */

    /* --- Petit journal : un seul message, tout y est, dès la première ligne */
    journal_build(20000, 131056, 1, 1, false);
    st = sim_state();
    m = make("petit", "Le réveil n'a pas sonné", &st, BUGCAT_PART0, BUGCAT_PARTN, BUGCAT_DOC_CAP, 16384, true);
    CHECK(m.parts == 1 && m.complete);

    /* --- Journal de trois blocs : le ticket et trois commentaires, aux tailles du poste */
    journal_build(302000, 131056, 7, 2, false);
    st = sim_state();
    m = make("moyen", "Titre avec \"guillemets\", \\ barre,\tune tabulation et un octet \xE9 perdu", &st, BUGCAT_PART0,
             BUGCAT_PARTN, BUGCAT_DOC_CAP, 16384, true);
    CHECK(m.parts == 4 && m.complete);
    /* le même, lu par petits morceaux (module sans mémoire externe) : même résultat */
    m = make("moyen4k", "Titre", &st, BUGCAT_PART0, BUGCAT_PARTN, BUGCAT_DOC_CAP, 4096, true);
    CHECK(m.parts == 4 && m.complete);
    /* le même, avec une radio qui rend des morceaux de longueur impaire */
    rd_odd = true;
    m = make("moyenimpair", "Titre", &st, BUGCAT_PART0, BUGCAT_PARTN, BUGCAT_DOC_CAP, 4096, true);
    CHECK(m.parts == 4 && m.complete);
    rd_odd = false;

    /* --- Le journal continue de s'écrire pendant l'envoi : le dernier message prend la suite, les
     * autres ne bougent pas */
    journal_build(250000, 131056, 3, 3, false);
    st = sim_state();
    for (int i = 0; i < 40; i++)
        add_line(900000 + i, 0);
    m = make("vivant", "Titre", &st, BUGCAT_PART0, BUGCAT_PARTN, BUGCAT_DOC_CAP, 16384, false);
    CHECK(m.parts == 4 && m.complete);
    {
        /* attendu : comme pour l'état d'avant, plus les 40 lignes écrites depuis */
        uint32_t oa, x;
        bugcat_part(bugcat_total(&st), BUGCAT_PART0, BUGCAT_PARTN, 3, &oa, &x);
        int from = 0;
        while (from < n_lines && lines[from].end < oa - 2)
            from++;
        from++;
        size_t n = 0, size = jr_len + 16;
        char *text = malloc(size);
        for (int i = from; i < n_lines; i++)
            n += (size_t)snprintf(text + n, size - n, "%s\n", lines[i].expect);
        save("vivant", -1, text, n);
        free(text);
        CHECK(m.lines == (uint32_t)(n_lines - from));
    }

    /* --- Toutes les tailles et tous les alignements : petits blocs, petits messages, petits morceaux */
    for (unsigned seed = 1; seed <= 60; seed++) {
        char name[32];
        rnd_state = seed * 7919u;
        uint32_t cap = 2u * (500u + rnd(4000)), len = 200u + rnd(40000);
        uint32_t p0 = 2u * (600u + rnd(3000)), pn = 2u * (600u + rnd(3000));
        rd_piece = 64u + 2u * rnd(900);
        rd_odd = seed % 5 == 0;
        journal_build(len, cap, 1 + rnd(50), seed, seed % 3 == 0);
        st = sim_state();
        snprintf(name, sizeof name, "alea%02u", seed);
        m = make(name, "Titre", &st, p0, pn, 16384, 64u + 2u * rnd(1000), true);
        CHECK(m.complete);
    }
    rd_piece = 16384;
    rd_odd = false;

    /* --- Un bloc effacé pendant la lecture (le journal a tourné) : signalé, le reste est entier */
    journal_build(302000, 131056, 7, 4, false);
    st = sim_state();
    rd_absent = 8;
    m = make("efface", "Titre", &st, BUGCAT_PART0, BUGCAT_PARTN, BUGCAT_DOC_CAP, 16384, false);
    rd_absent = -1;
    CHECK(m.parts == 4 && m.complete && m.lines > 100);

    /* --- La radio cesse de répondre au milieu : ce qui a été lu part quand même */
    rd_silent_after = 2;
    rd_calls = 0;
    m = make("muette", "Titre", &st, BUGCAT_PART0, BUGCAT_PARTN, BUGCAT_DOC_CAP, 16384, false);
    rd_silent_after = -1;
    CHECK(!m.complete && m.lines > 100);

    /* --- Tampon trop petit pour le morceau demandé : des lignes entières, les plus anciennes, et
     * le compte de celles qui n'ont pas tenu */
    journal_build(30000, 131056, 1, 5, false);
    st = sim_state();
    m = make("plein", "Titre", &st, 20000, 20000, 6000, 16384, false);
    CHECK(m.parts == 2 && m.dropped > 50 && m.lines > 10);

    /* --- Une ligne sans fin (zone abîmée) : coupée, rien ne déborde */
    journal_free();
    jr_cap = 131056;
    jr_first = 1;
    {
        char big[1500];
        memset(big, 'x', sizeof big);
        add_line(0, 0);
        add_raw(big, sizeof big, NULL);
        add_line(1, 0);
        st = sim_state();
        m = make("longue", "Titre", &st, BUGCAT_PART0, BUGCAT_PARTN, BUGCAT_DOC_CAP, 16384, false);
        CHECK(m.lines == 2 + 1);     /* 1 500 octets sans retour à la ligne : les 400 premiers seulement */
    }
    /* --- Un nom tout au bout d'une ligne pleine : retiré, sans rien écrire au-delà */
    journal_free();
    for (int pad = 360; pad < 400; pad++) {
        char big[420];
        memset(big, 'x', (size_t)pad);
        snprintf(big + pad, sizeof big - (size_t)pad, " bt: ← SINK NAME Dominique");
        add_raw(big, strlen(big) > 400 ? 400 : strlen(big), NULL);
    }
    st = sim_state();
    m = make("bord", "Titre", &st, BUGCAT_PART0, BUGCAT_PARTN, BUGCAT_DOC_CAP, 16384, false);
    CHECK(m.lines == 40);
    /* --- Rien que des octets de flash effacée */
    journal_free();
    {
        char ff[4000];
        memset(ff, 0xFF, sizeof ff);
        add_raw(ff, sizeof ff, NULL);
        st = sim_state();
        m = make("effacee", "Titre", &st, BUGCAT_PART0, BUGCAT_PARTN, BUGCAT_DOC_CAP, 16384, false);
        CHECK(m.lines == 0 && m.parts == 1);
    }
    /* --- Pas de journal du tout */
    journal_free();
    st = sim_state();
    m = make("vide", "Titre", &st, BUGCAT_PART0, BUGCAT_PARTN, BUGCAT_DOC_CAP, 16384, false);
    CHECK(m.parts == 1 && m.lines == 0);

    /* --- État du poste : valeurs relues, noms d'appareils hors du ticket */
    char v[64];
    CHECK(bugcat_etat_value(ETAT, "telephone", v, sizeof v) && !strcmp(v, "iPhone de Camille"));
    CHECK(bugcat_etat_value(ETAT, "enceinte", v, sizeof v) && !strcmp(v, "Enceinte \"du salon\" \\ JBL"));
    CHECK(bugcat_etat_value(ETAT, "version", v, sizeof v) && !strcmp(v, "0.16.0"));
    CHECK(!bugcat_etat_value(ETAT, "absente", v, sizeof v) && !v[0]);
    CHECK(!bugcat_etat_value("pas du JSON", "version", v, sizeof v));
    CHECK(!bugcat_etat_value("{\"version\":\"sans fin", "version", v, sizeof v));

    /* --- Document qui ne tient pas dans son tampon : dit, jamais envoyé à moitié */
    char tiny[200];
    bugcat_doc_t d;
    bugcat_doc_begin(&d, tiny, sizeof tiny);
    bugcat_issue_begin(&d, "Titre", ETAT, MODULE, "Note");
    CHECK(!bugcat_doc_end(&d, NULL) && d.over && d.len < sizeof tiny);
    bugcat_doc_begin(&d, tiny, 0);
    bugcat_doc_text(&d, "rien");
    CHECK(d.over);
    journal_free();
}

int main(int argc, char **argv)
{
    out_dir = argc > 1 ? argv[1] : ".";
    title_tests();
    ticket_tests();
    printf("déclaration d'un bug : %d contrôles, %d échec(s)\n", checks, fails);
    return fails != 0;
}
