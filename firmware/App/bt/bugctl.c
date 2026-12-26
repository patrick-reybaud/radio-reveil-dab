#include "bugctl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "FreeRTOS.h"
#include "btlink.h"
#include "btlink_proto.h"
#include "journal.h"
#include "log.h"
#include "platform.h"
#include "task.h"

#define PART_MAX 40              /* octets du titre par message (BUGCAT_PART_MAX du module) */
#define SEND_TRIES 3
#define SEND_MS 3000             /* sans réponse à l'envoi du titre : on recommence */
#define RESEND_MS 600            /* après un refus : le temps que les messages déjà partis soient passés */
#define WORK_MS 100000           /* sans nouvelle du module aussi longtemps : il a renoncé, ou redémarré */
#define SYNC_MS 500              /* le journal est rangé en flash avant que le module le lise */
#define LINK_MS 10000            /* liaison absente aussi longtemps : le module ne reviendra pas à temps */
#define LINK_SHOWN_MS 1500       /* coupure assez longue pour être dite à l'écran */
#define LINK_DROPS 4             /* coupures supportées pendant une déclaration */
#define RESYNC_MS 300            /* au retour de la liaison, après ce que la radio redit à chaque fois */
#define ASK_MS 15000             /* module au travail et muet aussi longtemps : la radio lui renvoie le titre */

/* État écrit par la tâche de liaison (événements du module) et par la tâche de l'interface (nouvelle
 * déclaration), lu par l'interface : copié sous section critique. */
static bugctl_status_t st;
static bool linked;
static bool send_due;
static int tries;
static uint32_t stamp_ms;        /* dernier progrès */
static uint32_t resend_ms;       /* heure du nouvel envoi après un refus, 0 s'il n'y en a pas */
/* Coupure de la liaison pendant une déclaration. Elle saute un instant quand le module démarre son
 * Wi-Fi (0,2 s relevé sur le poste) : le module n'a pas redémarré et poursuit son travail. La radio
 * attend donc son retour, puis lui renvoie le titre, car ce qu'il a dit entre-temps est perdu : au
 * travail sur ce titre il répond « BUG OK », le ticket créé pendant la coupure il le redit (« BUG
 * DONE »), et s'il a redémarré il recommence.
 * Le titre est renvoyé de la même façon au module resté muet un quart de minute : son dernier message
 * (« BUG DONE », « BUG ERR ») a pu se perdre sans coupure, comme n'importe quel message. */
static uint32_t down_ms;         /* heure de la coupure */
static int drops;                /* coupures depuis le début de la déclaration */
static bool resyncing;           /* titre renvoyé au module au travail, réponse attendue */
static int resync_left;          /* renvois encore permis */
static uint32_t resync_ms;       /* heure du prochain, 0 s'il n'y en a pas */
static const char *held_step;    /* étape que l'annonce de la coupure remplace à l'écran */
static uint32_t heard_ms;        /* dernière nouvelle du module au travail, ou dernier renvoi du titre */

#define LOCK() taskENTER_CRITICAL()
#define UNLOCK() taskEXIT_CRITICAL()

void bugctl_get(bugctl_status_t *out)
{
    LOCK();
    *out = st;
    UNLOCK();
}

static bool busy(void)
{
    return st.phase == BUGCTL_SENDING || st.phase == BUGCTL_WORKING;
}

bool bugctl_hold(void)
{
    return busy();
}

/* Le module a répondu : il a le titre */
static void resync_end(void)
{
    resyncing = false;
    resync_left = 0;
    resync_ms = 0;
}

static void work(const char *step, uint8_t percent)
{
    resync_end();
    LOCK();
    st.phase = BUGCTL_WORKING;
    st.step = step;
    if (percent > st.percent)
        st.percent = percent;
    st.seq++;
    UNLOCK();
    stamp_ms = heard_ms = platform_millis();
}

static void fail(const char *text)
{
    LOCK();
    st.phase = BUGCTL_FAILED;
    snprintf(st.error, sizeof st.error, "%s", text);
    st.seq++;
    UNLOCK();
    send_due = false;
    resend_ms = 0;
    held_step = NULL;
    resync_end();
    LOGW("bug", "non déclaré : %s", text);
}

void bugctl_report(const char *title)
{
    char t[BUGCTL_TITLE_MAX + 1];
    while (*title == ' ')
        title++;
    size_t n = strlen(title);
    if (n > BUGCTL_TITLE_MAX) {
        /* coupé sans couper un caractère en deux */
        n = BUGCTL_TITLE_MAX;
        while (n && ((unsigned char)title[n] & 0xC0) == 0x80)
            n--;
    }
    memcpy(t, title, n);
    while (n && t[n - 1] == ' ')
        n--;
    t[n] = 0;
    if (!n || busy())
        return;
    if (!linked) {
        LOCK();
        memcpy(st.title, t, n + 1);
        st.number = 0;
        UNLOCK();
        fail("Le module sans fil n'est pas relié à la radio.");
        return;
    }
    /* La déclaration est écrite dans le journal, et le journal rangé en flash : le module, qui le lit
     * dans un instant, y trouve tout ce qui précède, jusqu'à cette ligne */
    LOG("bug", "déclaré à l'écran : %s", t);
    journal_sync(SYNC_MS);
    LOCK();
    memset(&st.error, 0, sizeof st.error);
    memcpy(st.title, t, n + 1);
    st.phase = BUGCTL_SENDING;
    st.step = "Envoi du titre au module…";
    st.percent = 5;
    st.number = 0;
    st.parts = 0;
    st.seq++;
    tries = 0;
    drops = 0;
    send_due = true;             /* l'envoi part de la tâche de liaison, d'un seul tenant */
    UNLOCK();
    stamp_ms = platform_millis();
}

void bugctl_clear(void)
{
    LOCK();
    if (st.phase == BUGCTL_DONE || st.phase == BUGCTL_FAILED) {
        st.phase = BUGCTL_IDLE;
        st.seq++;
    }
    UNLOCK();
}

/* Le titre par morceaux, puis de quoi vérifier que tout est arrivé */
static bool send_title(void)
{
    char m[BL_MSG_MAX], title[sizeof st.title];
    LOCK();
    memcpy(title, st.title, sizeof title);
    UNLOCK();
    size_t len = strlen(title);
    bool ok = true;
    for (size_t at = 0; ok && at < len;) {
        size_t n = len - at < PART_MAX ? len - at : PART_MAX;
        while (n > 1 && at + n < len && ((unsigned char)title[at + n] & 0xC0) == 0x80)
            n--;                 /* pas au milieu d'un caractère : chaque message reste lisible */
        snprintf(m, sizeof m, "BUG %c %.*s", at ? '+' : 'T', (int)n, title + at);
        ok = btlink_send(m);
        at += n;
    }
    snprintf(m, sizeof m, "BUG GO %u %04x", (unsigned)len, bl_crc16((const uint8_t *)title, len));
    return ok && btlink_send(m);
}

static const char *cause_text(const char *cause, char *buf, size_t size)
{
    if (!strcmp(cause, "JETON"))
        return "Le module n'a pas de jeton GitHub. Il se colle dans la page de configuration, section Bugs : "
               "son adresse est dans Réglages, onglet Wi-Fi.";
    if (!strcmp(cause, "NOWIFI"))
        return "Aucun réseau Wi-Fi n'est réglé : Réglages, onglet Wi-Fi.";
    if (!strcmp(cause, "WIFI"))
        return "Le réseau Wi-Fi ne répond pas.";
    if (!strcmp(cause, "NET"))
        return "GitHub est injoignable pour l'instant.";
    if (!strcmp(cause, "REFUS"))
        return "GitHub refuse le jeton : faux, expiré ou révoqué. Il se remplace dans la page de configuration, "
               "section Bugs.";
    if (!strcmp(cause, "DROIT"))
        return "Le jeton GitHub n'a pas le droit de créer un ticket : il lui faut la permission « Issues » en "
               "écriture sur le dépôt.";
    if (!strcmp(cause, "BUSY"))
        return "Le module est pris par une recherche de mise à jour ou par un autre ticket. Réessayez dans un "
               "instant.";
    if (!strcmp(cause, "MEM"))
        return "Le module manque de mémoire pour l'instant. Réessayez dans un moment.";
    if (!strncmp(cause, "GITHUB", 6)) {
        snprintf(buf, size, "GitHub a refusé le ticket (réponse%.8s).", cause + 6);
        return buf;
    }
    snprintf(buf, size, "Le module n'a pas pu créer le ticket (%.24s).", cause);
    return buf;
}

void bugctl_event(const char *m)
{
    if (strncmp(m, "BUG ", 4))
        return;
    const char *a = m + 4;
    if (!busy())
        return;                  /* reste d'une déclaration abandonnée */
    if (!strcmp(a, "OK")) {
        if (st.phase == BUGCTL_SENDING) {
            work("Le module prépare le ticket…", 15);
        } else {
            /* Réponse au titre renvoyé : il y travaille toujours. Ce n'est pas un progrès : un module
             * qui ne saurait plus que répondre cela ne retient pas la radio au-delà de WORK_MS. */
            resync_end();
            heard_ms = platform_millis();
        }
    } else if (!strncmp(a, "P ", 2)) {
        const char *p = a + 2;
        if (!strcmp(p, "WIFI"))
            work("Connexion au réseau Wi-Fi…", 20);
        else if (!strcmp(p, "JOURNAL"))
            work("Lecture du journal du poste…", 40);
        else if (!strcmp(p, "ENVOI"))
            work("Envoi du ticket à GitHub…", 60);
        else if (!strncmp(p, "SUITE", 5))
            work("Envoi de la suite du journal…", 85);
        else
            work("Le module prépare le ticket…", 15);
    } else if (!strncmp(a, "DONE ", 5)) {
        char *end, *crc_end;
        unsigned long number = strtoul(a + 5, &end, 10), parts = strtoul(end, &end, 10);
        unsigned long crc = strtoul(end, &crc_end, 16);
        /* Issue d'une déclaration plus ancienne, que la radio n'attend plus : ce n'est pas celle-ci */
        if (crc_end != end && crc != bl_crc16((const uint8_t *)st.title, strlen(st.title)))
            return;
        held_step = NULL;
        resync_end();
        LOCK();
        st.phase = BUGCTL_DONE;
        st.number = (uint32_t)number;
        st.parts = (uint8_t)(parts > 255 ? 255 : parts);
        st.percent = 100;
        st.seq++;
        UNLOCK();
        LOG("bug", "ticket n° %lu créé sur GitHub, %lu message(s)", number, parts);
    } else if (!strncmp(a, "ERR ", 4)) {
        bool about_title = !strcmp(a + 4, "INCOMPLET") || !strcmp(a + 4, "TITRE") || !strcmp(a + 4, "COMMANDE");
        if (about_title && st.phase == BUGCTL_WORKING) {
            /* Le module a déjà pris le titre et travaille : ce refus répond à un second envoi du
             * titre, parti parce que sa première réponse tardait. Il ne change rien. Sauf après une
             * coupure : le titre renvoyé n'est pas arrivé entier, il repart. */
            if (resyncing && resync_left)
                resync_ms = (platform_millis() + RESEND_MS) | 1u;
        } else if (about_title) {
            /* Un message du titre s'est perdu en route (ou deux envois se sont mêlés chez le module) :
             * l'envoi sera refait. Pas tout de suite : la suite du premier arrive encore au module, qui
             * la refuse aussi. */
            resend_ms = (platform_millis() + RESEND_MS) | 1u;
        } else {
            char buf[96];
            fail(cause_text(a + 4, buf, sizeof buf));
        }
    }
}

void bugctl_link(bool up)
{
    linked = up;
    if (!busy())
        return;
    uint32_t now = platform_millis();
    if (!up) {
        if (++drops > LINK_DROPS) {
            fail("La liaison avec le module sans fil est instable.");
            return;
        }
        LOGW("bug", "liaison coupée pendant la déclaration : attente du module");
        down_ms = now;
        send_due = false;
        resend_ms = 0;
        resync_ms = 0;
        return;
    }
    if (held_step) {
        LOCK();
        st.step = held_step;
        st.seq++;
        UNLOCK();
        held_step = NULL;
    }
    stamp_ms = heard_ms = now;
    if (st.phase == BUGCTL_SENDING) {
        if (tries)
            tries--;             /* l'envoi que la coupure a emporté ne compte pas */
        send_due = true;
    } else {
        resyncing = true;
        resync_left = SEND_TRIES;
        resync_ms = (now + RESYNC_MS) | 1u;
    }
}

void bugctl_poll(void)
{
    uint32_t now = platform_millis();
    if (busy() && !linked) {
        /* Rien ne part et aucun délai ne court tant que la liaison est absente */
        if (now - down_ms > LINK_MS) {
            fail("La liaison avec le module sans fil a été perdue.");
        } else if (!held_step && now - down_ms > LINK_SHOWN_MS) {
            LOCK();
            held_step = st.step;
            st.step = "La liaison avec le module reprend…";
            st.seq++;
            UNLOCK();
        }
        return;
    }
    if (st.phase == BUGCTL_WORKING && !resync_ms && now - heard_ms > ASK_MS) {
        heard_ms = now;
        resyncing = true;
        resync_left = SEND_TRIES;
        resync_ms = now | 1u;
    }
    if (resync_ms && (int32_t)(now - resync_ms) >= 0) {
        resync_ms = 0;
        if (st.phase == BUGCTL_WORKING && resync_left) {
            resync_left--;
            send_title();        /* file pleine, message ou réponse perdus : le délai fera recommencer */
            if (resync_left)
                resync_ms = (now + SEND_MS) | 1u;
        }
    }
    if (resend_ms && (int32_t)(now - resend_ms) >= 0) {
        resend_ms = 0;
        if (st.phase == BUGCTL_SENDING) {
            if (tries < SEND_TRIES)
                send_due = true;
            else
                fail("Le module n'a pas reçu le titre en entier.");
        }
    }
    if (send_due && st.phase != BUGCTL_SENDING)
        send_due = false;
    if (send_due) {
        send_due = false;
        resend_ms = 0;
        tries++;
        stamp_ms = now;
        send_title();            /* file pleine ou message perdu : le délai ci-dessous fera recommencer */
    }
    if (st.phase == BUGCTL_SENDING && now - stamp_ms > SEND_MS) {
        if (tries < SEND_TRIES)
            send_due = true;
        else
            fail("Le module sans fil ne répond pas.");
    } else if (st.phase == BUGCTL_WORKING && now - stamp_ms > WORK_MS) {
        fail("Le module sans fil ne répond plus.");
    }
}
