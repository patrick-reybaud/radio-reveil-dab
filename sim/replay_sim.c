/* Replay simulé : le vrai catalogue (App/replay/rpcat.c) face à un faux modem qui répond en texte,
 * comme l'ESP32, et un lecteur dont la position avance avec le temps.
 *
 * SIM_REPLAY=play | pause | load : une émission déjà en écoute, en pause ou en chargement.
 * SIM_REPLAY_FAIL=WIFI (ou API, NOKEY…) : les listes échouent.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "clock.h"
#include "platform.h"
#include "rpcat.h"
#include "sim.h"

/* ---------------------------------------------------------------- faux modem */

static const struct { uint8_t h, m; uint16_t dur; const char *show, *title; } prog[] = {
    {5, 0, 7130, "Les matinaux", "L'émission du jour : lever de rideau sur les marchés de gros"},
    {6, 0, 806, "Le journal de 6h", "Le journal de 06h00"},
    {7, 0, 7276, "La grande matinale", "Le 7/9"},
    {7, 42, 178, "L'édito politique", "Budget : ce que disent les chiffres"},
    {8, 0, 1142, "Le journal de 8h", "Le journal de 08h00"},
    {8, 20, 1310, "L'invité de 8h20", "« La mer monte, et après ? » : une océanographe répond aux auditeurs"},
    {8, 46, 363, "La revue de presse", "Ce que racontent les régions"},
    {10, 5, 3106, "Grand bien vous fasse", "Faut-il vraiment dormir huit heures ?"},
    {12, 45, 821, "Le jeu de midi", "En public à Niort"},
    {13, 0, 1626, "Le journal de 13h", "Le journal de 13h00"},
    {14, 4, 2878, "La Terre en questions", "Les champignons, ces inconnus : enquête dans les sous-bois avec trois mycologues et un cuisinier"},
    {15, 4, 3240, "Histoires vraies", "Le phare d'Ar-Men, une construction impossible"},
    {18, 0, 846, "Le journal de 18h", "Le journal de 18h00"},
    {19, 19, 2328, "Le téléphone du soir", "Vos questions sur les trains de nuit"},
    {21, 4, 3499, "Le bon voyage", "Voix oubliées de l'année"},
    {23, 0, 685, "Le journal de 23h", "Le journal de 23h00"},
};
#define N_PROG (int)(sizeof prog / sizeof prog[0])

static char text[16384];
static uint32_t text_len, due;
static uint32_t next_id = 1000;

void rp_lock(void) {}
void rp_unlock(void) {}

uint8_t rp_list_open(void)
{
    static uint8_t gen;
    return gen = (uint8_t)(gen % 127 + 1);
}

void rp_list_close(void)
{
    text_len = 0;
}

static void add(const char *line)
{
    size_t n = strlen(line);
    if (text_len + n < sizeof text) {
        memcpy(text + text_len, line, n);
        text_len += (uint32_t)n;
    }
}

bool rp_send(const char *cmd)
{
    char station[32], cursor[24], l[320];
    unsigned long start, id;
    unsigned hours, gen;
    const char *fail = getenv("SIM_REPLAY_FAIL");
    text_len = 0;
    due = platform_millis() + (getenv("SIM_REPLAY_SLOW") ? 60000 : 250);
    if (fail) {
        snprintf(l, sizeof l, "E\t%s\n", fail);
        add(l);
    } else if (sscanf(cmd, "RP DAY %31s %lu %u %u", station, &start, &hours, &gen) == 4) {
        for (int i = 0; i < N_PROG; i++) {
            struct tm t;
            clock_local((int64_t)start, &t);
            t.tm_hour = prog[i].h, t.tm_min = prog[i].m, t.tm_sec = 0;
            uint32_t at = (uint32_t)tz_paris_to_utc(&t);
            if (at < start || at >= start + hours * 3600u || at > clock_utc())
                continue;
            snprintf(l, sizeof l, "I\t%u\t%lu\t%u\t1\t%s\t%s\n", (unsigned)next_id++, (unsigned long)at, prog[i].dur,
                     prog[i].show, prog[i].title);
            add(l);
        }
        add("N\t6\t\n");
    } else if (sscanf(cmd, "RP SHOW %lu %23s %u", &id, cursor, &gen) == 3) {
        int page = strcmp(cursor, "-") ? 1 : 0;
        uint32_t day0 = replay_day_start(1);
        for (int i = 0; i < 20; i++) {
            const int k = (i * 5 + page) % N_PROG;
            snprintf(l, sizeof l, "I\t%u\t%lu\t%u\t1\t\t%s\n", (unsigned)next_id++,
                     (unsigned long)(day0 + 5 * 3600 - 86400u * (unsigned)(page * 20 + i)), 2700 + i * 31, prog[k].title);
            add(l);
        }
        add(page ? "N\t2\t\n" : "N\t2\tMjA=\n");
    }
    return true;
}

static void modem_tick(void)
{
    if (text_len && (int32_t)(platform_millis() - due) >= 0) {
        uint32_t n = text_len;
        text_len = 0;
        static char copy[sizeof text];
        memcpy(copy, text, n);
        rpcat_data((uint8_t *)copy, n);
        rpcat_end();
    }
    rpcat_poll();
}

/* ---------------------------------------------------------------- lecteur */

static replay_status_t st;
static uint32_t ready_at, last_ms, frac_ms;
static void advance(void)
{
    uint32_t now = platform_millis(), el = now - last_ms;
    last_ms = now;
    if (st.state == REPLAY_STARTING && (int32_t)(now - ready_at) >= 0)
        st.state = REPLAY_PLAYING;
    if (st.state != REPLAY_PLAYING)
        return;
    frac_ms += el;
    st.pos_s += frac_ms / 1000;
    frac_ms %= 1000;
    if (st.pos_s >= st.dur_s) {
        st.state = REPLAY_OFF;
        st.end_seq++;
    }
}

void replay_sim_start(void)
{
    const char *m = getenv("SIM_REPLAY");
    if (!m)
        return;
    replay_item_t it = {.id = 1, .dur_s = 2878, .has_show = true, .start = replay_day_start(1) + 9 * 3600 + 240};
    snprintf(it.show, sizeof it.show, "%s", prog[10].show);
    snprintf(it.title, sizeof it.title, "%s", prog[10].title);
    replay_play(&it, "FRANCE INTER");
    st.pos_s = strcmp(m, "load") ? 754 : 0;
    ready_at = platform_millis() + (strcmp(m, "load") ? 0 : 3600000);
    if (!strcmp(m, "pause"))
        st.state = REPLAY_PAUSED;
}

void replay_get(replay_status_t *out)
{
    modem_tick();
    advance();
    *out = st;
}

bool replay_active(void)
{
    return st.state != REPLAY_OFF;
}

void replay_play(const replay_item_t *it, const char *station)
{
    st.item = *it;
    snprintf(st.station, sizeof st.station, "%s", station);
    st.pos_s = 0;
    st.dur_s = it->dur_s;
    st.ahead_s = 60;
    st.state = REPLAY_STARTING;
    ready_at = platform_millis() + 1200;
}

void replay_pause(bool pause)
{
    if (st.state != REPLAY_OFF)
        st.state = pause ? REPLAY_PAUSED : REPLAY_PLAYING;
}

void replay_seek(uint32_t s)
{
    if (st.state != REPLAY_OFF)
        st.pos_s = s < st.dur_s ? s : st.dur_s - 2;
}

void replay_stop(void)
{
    st.state = REPLAY_OFF;
}

void replay_off(void)
{
    replay_stop();
}
