/* Replay simulé : le vrai catalogue (App/replay/rpcat.c) face à un faux modem qui répond en texte,
 * comme l'ESP32 (journées, épisodes, recherche par mots), et un lecteur dont la position avance
 * avec le temps.
 *
 * SIM_REPLAY=play | pause | load : une émission déjà en écoute, en pause ou en chargement.
 * SIM_REPLAY_FAIL=WIFI (ou API, NOKEY…) : les listes échouent.
 *
 * Radios en ligne : le vrai annuaire côté radio (App/replay/wrcat.c) face au même faux modem, qui
 * connaît une vingtaine de stations ; l'écoute d'un direct, avec pause et retard.
 * SIM_REPLAY=web | web_pause | web_load : une radio en ligne déjà en écoute, en retard ou en connexion.
 * SIM_WEB_FAIL=WIFI (ou FILE, FORMAT…) : la radio en ligne demandée ne vient pas (réveil qui sonne).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "clock.h"
#include "platform.h"
#include "rpcat.h"
#include "sim.h"
#include "wrcat.h"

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

/* Émissions de la station, pour la recherche par mots (comparaison simple, sans les accents du
 * vrai modem : esp32/main/rpapi.c) */
static const char *const shows[] = {
    "Affaires sensibles", "Histoires vraies", "Le Vif de l'histoire", "Une histoire intime", "Histoire et politique",
    "Les femmes, toute une histoire", "L'étonnante histoire des Jeux", "Histoire secrète de la French Touch",
    "Naufragés - une histoire vraie", "Le Masque et la Plume", "La Terre au carré", "Grand bien vous fasse !",
    "Le téléphone du soir", "Les Odyssées", "Bestioles", "Le jeu de midi", "La grande matinale",
};
#define N_SHOWS (int)(sizeof shows / sizeof shows[0])
static char find_query[48];

static char text[16384];
static uint32_t text_len, due;
static uint32_t next_id = 1000;
/* Émission de chaque numéro annoncé, comme le vrai modem garde l'adresse de la sienne */
#define IDS 4096
static const char *id_show[IDS];
static char url_in[REPLAY_URL_MAX];     /* adresse reçue par morceaux (« RP U= », « RP U+ ») */

static unsigned new_id(const char *show)
{
    id_show[next_id % IDS] = show;
    return (unsigned)next_id++;
}

/* Adresse de la page d'une émission : son titre en minuscules, les autres signes en tirets */
static void show_url(char *buf, size_t n, const char *show)
{
    size_t k = (size_t)snprintf(buf, n, "https://www.radiofrance.fr/franceinter/podcasts/");
    for (const unsigned char *c = (const unsigned char *)show; *c && k + 1 < n; c++) {
        if ((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9'))
            buf[k++] = (char)*c;
        else if (*c >= 'A' && *c <= 'Z')
            buf[k++] = (char)(*c + 32);
        else if (*c < 0x80 && buf[k - 1] != '-')
            buf[k++] = '-';
    }
    buf[k] = 0;
}

/* Vingt épisodes d'une émission, précédés de son adresse */
static void add_episodes(const char *url, int page);

/* Stations de l'annuaire simulé : de vrais noms, des adresses de leur forme. Les deux dernières ne
 * sont pas de celles que le poste lit : elles sont comptées, pas rendues. */
static const struct { const char *name, *cc, *url; char codec; uint16_t kbps; } web[] = {
    {"France Inter", "FR", "https://icecast.radiofrance.fr/franceinter-midfi.mp3", 'M', 128},
    {"France Info", "FR", "https://icecast.radiofrance.fr/franceinfo-hifi.aac", 'A', 192},
    {"Europe 1", "FR", "https://europe1.lmn.fm/europe1.mp3", 'M', 128},
    {"France Culture", "FR", "https://icecast.radiofrance.fr/franceculture-hifi.aac", 'A', 192},
    {"FIP", "FR", "https://icecast.radiofrance.fr/fip-hifi.aac", 'A', 192},
    {"FIP Jazz", "FR", "https://icecast.radiofrance.fr/fipjazz-hifi.aac", 'A', 192},
    {"FIP Rock", "FR", "https://icecast.radiofrance.fr/fiprock-midfi.mp3", 'M', 128},
    {"FIP Groove", "FR", "https://icecast.radiofrance.fr/fipgroove-midfi.mp3", 'M', 128},
    {"FIP Reggae", "FR", "https://icecast.radiofrance.fr/fipreggae-midfi.mp3", 'M', 128},
    {"Mon petit France Inter", "FR", "https://icecast.radiofrance.fr/monpetitfranceinter-midfi.mp3", 'M', 128},
    {"France Musique", "FR", "https://icecast.radiofrance.fr/francemusique-hifi.aac", 'A', 192},
    {"France Musique : La Baroque", "FR", "https://icecast.radiofrance.fr/francemusiquebaroque-hifi.aac", 'A', 192},
    {"Radio Nova", "FR", "https://novazz.ice.infomaniak.ch/novazz-128.mp3", 'M', 128},
    {"TSF Jazz", "FR", "https://tsfjazz.ice.infomaniak.ch/tsfjazz-high.mp3", 'M', 128},
    {"Radio Classique", "FR", "https://radioclassique.ice.infomaniak.ch/radioclassique-high.mp3", 'M', 128},
    {"Nostalgie", "FR", "https://streaming.nrjaudio.fm/oua8a3w2dqao", 'A', 320},
    {"Skyrock", "FR", "https://icecast.skyrock.net/s/natio_mp3_128k", 'M', 128},
    {"RFI Monde", "FR", "https://rfiafrique64k.ice.infomaniak.ch/rfimonde-64.mp3", 'M', 64},
    {"BBC World Service", "GB", "https://stream.live.vc.bbcmedia.co.uk/bbc_world_service", 'M', 56},
    {"Radio Paradise Main Mix", "US", "https://stream.radioparadise.com/aac-128", 'A', 128},
    {"RTL", "FR", "", 0, 0},
    {"FIP (HLS)", "FR", "", 0, 0},
};
#define N_WEB (int)(sizeof web / sizeof web[0])
static char web_url_in[WEBRADIO_URL_MAX];   /* adresse d'un flux, reçue par morceaux (« RP W= », « RP W+ ») */
/* Le canal des listes sert tantôt au catalogue du replay, tantôt à l'annuaire, comme sur la carte */
static bool list_web;

void rp_lock(void) {}
void rp_unlock(void) {}

static uint8_t next_gen(void)
{
    static uint8_t gen;
    return gen = (uint8_t)(gen % 127 + 1);
}

uint8_t rp_list_open(void)
{
    if (list_web)
        wrcat_lost();
    list_web = false;
    return next_gen();
}

uint8_t wr_list_open(void)
{
    if (!list_web)
        rpcat_yield();
    list_web = true;
    return next_gen();
}

bool webradio_supported(void)
{
    return !getenv("SIM_WEB_OLD");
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
    if (!strncmp(cmd, "RP W= ", 6) || !strncmp(cmd, "RP W+ ", 6)) {
        size_t n = cmd[4] == '=' ? 0 : strlen(web_url_in);
        snprintf(web_url_in + n, sizeof web_url_in - n, "%s", cmd + 6);
        due = 0;
        return true;
    } else if (!strncmp(cmd, "RP WPLAY ", 9)) {
        due = 0;                /* l'écoute elle-même est simulée par le lecteur, plus bas */
        return true;
    } else if (fail) {
        snprintf(l, sizeof l, "E\t%s\n", fail);
        add(l);
    } else if (sscanf(cmd, "RP WFIND %u", &gen) == 1 || sscanf(cmd, "RP WTOP %31s %u", station, &gen) == 2) {
        /* annuaire : les stations dont le nom contient les mots, ou toutes (« les plus écoutées ») */
        bool top = cmd[4] == 'T';
        int hidden = 0;
        due = platform_millis() + (getenv("SIM_REPLAY_SLOW") ? 60000 : 400);
        for (int i = 0; i < N_WEB; i++) {
            if (!top && !strcasestr(web[i].name, find_query))
                continue;
            if (!web[i].codec) {
                hidden++;
                continue;
            }
            snprintf(l, sizeof l, "W\t%c\t%u\t%s\t%s\t%s\n", web[i].codec, web[i].kbps, web[i].cc, web[i].name, web[i].url);
            add(l);
        }
        snprintf(l, sizeof l, "N\t%d\t%s\n", hidden, top ? "+" : "");
        add(l);
    } else if (sscanf(cmd, "RP DAY %31s %lu %u %u", station, &start, &hours, &gen) == 4) {
        for (int i = 0; i < N_PROG; i++) {
            struct tm t;
            clock_local((int64_t)start, &t);
            t.tm_hour = prog[i].h, t.tm_min = prog[i].m, t.tm_sec = 0;
            uint32_t at = (uint32_t)tz_paris_to_utc(&t);
            if (at < start || at >= start + hours * 3600u || at > clock_utc())
                continue;
            snprintf(l, sizeof l, "I\t%u\t%lu\t%u\t1\t%s\t%s\n", new_id(prog[i].show), (unsigned long)at, prog[i].dur,
                     prog[i].show, prog[i].title);
            add(l);
        }
        add("N\t6\t\n");
    } else if (!strncmp(cmd, "RP FQ ", 6)) {
        snprintf(find_query, sizeof find_query, "%s", cmd + 6);
        due = 0;
        return true;
    } else if (sscanf(cmd, "RP FIND %31s %u", station, &gen) == 2) {
        /* le vrai modem lit d'abord la liste des émissions, page par page : ici, d'un coup */
        int found = 0;
        add("P\t800\n");
        for (int i = 0; i < N_SHOWS; i++) {
            if (!strcasestr(shows[i], find_query))
                continue;
            snprintf(l, sizeof l, "S\t%u\t%s\n", new_id(shows[i]), shows[i]);
            add(l);
            found++;
        }
        add("P\t1517\n");
        add("N\t0\t\n");
        (void)found;
    } else if (!strncmp(cmd, "RP U= ", 6) || !strncmp(cmd, "RP U+ ", 6)) {
        size_t n = cmd[4] == '=' ? 0 : strlen(url_in);
        snprintf(url_in + n, sizeof url_in - n, "%s", cmd + 6);
        due = 0;
        return true;
    } else if (sscanf(cmd, "RP SHOWU %u %23s %u", &hours, cursor, &gen) == 3) {
        /* émission favorite, désignée par son adresse ; `hours` en est ici la longueur */
        if (strlen(url_in) == hours)
            add_episodes(url_in, strcmp(cursor, "-") ? 1 : 0);
        else
            add("E\tGONE\n");
        url_in[0] = 0;          /* comme le vrai modem : l'adresse ne sert qu'une fois */
    } else if (sscanf(cmd, "RP SHOW %lu %23s %u", &id, cursor, &gen) == 3) {
        const char *show = id_show[id % IDS];
        show_url(l, sizeof l, show ? show : "inconnue");
        add_episodes(l, strcmp(cursor, "-") ? 1 : 0);
    }
    return true;
}

static void add_episodes(const char *url, int page)
{
    char l[320];
    uint32_t day0 = replay_day_start(1);
    snprintf(l, sizeof l, "U\t%s\n", url);
    add(l);
    for (int i = 0; i < 20; i++) {
        const int k = (i * 5 + page) % N_PROG;
        snprintf(l, sizeof l, "I\t%u\t%lu\t%u\t1\t\t%s\n", new_id(NULL),
                 (unsigned long)(day0 + 5 * 3600 - 86400u * (unsigned)(page * 20 + i)), 2700 + i * 31, prog[k].title);
        add(l);
    }
    add(page ? "N\t2\t\n" : "N\t2\tMjA=\n");
}

static void modem_tick(void)
{
    if (text_len && (int32_t)(platform_millis() - due) >= 0) {
        uint32_t n = text_len;
        text_len = 0;
        static char copy[sizeof text];
        memcpy(copy, text, n);
        if (list_web) {
            wrcat_data((uint8_t *)copy, n);
            wrcat_end();
        } else {
            rpcat_data((uint8_t *)copy, n);
            rpcat_end();
        }
    }
    rpcat_poll();
    wrcat_poll();
}

/* ---------------------------------------------------------------- lecteur */

static replay_status_t st;
static uint32_t ready_at, last_ms, frac_ms;
static bool hold_end;                   /* replay_hold_end : fin tenue pour l'épisode suivant */
static uint32_t ended_at;
static uint32_t live_ms, delay_ms;      /* radio en ligne : durée d'écoute, retard sur le direct */
#define LIVE_KEPT_S 180u                /* ce que le poste garde d'un direct pour y reculer */

/* Radio en ligne : pas de position. Le retard grandit pendant une pause ; ce qu'on peut reculer,
 * avec la durée d'écoute. */
static void advance_live(uint32_t now, uint32_t el)
{
    const char *fail = getenv("SIM_WEB_FAIL");
    if (st.state == REPLAY_STARTING && (int32_t)(now - ready_at) >= 0) {
        if (fail) {
            st.state = REPLAY_OFF;
            st.error = webradio_error_text(fail);
            st.fail_seq++;
            return;
        }
        st.state = REPLAY_PLAYING;
    }
    if (st.state == REPLAY_PAUSED)
        delay_ms += el;
    else if (st.state == REPLAY_PLAYING)
        live_ms += el;
    uint32_t kept = live_ms / 1000 < LIVE_KEPT_S ? live_ms / 1000 : LIVE_KEPT_S;
    if (delay_ms > 60000)
        delay_ms = 60000;               /* le tampon a une minute d'avance au plus */
    st.delay_s = delay_ms / 1000;
    st.back_s = kept;
    st.ahead_s = 4 + st.delay_s;
    /* le flux d'une station musicale donne le titre en cours, au bout de quelques secondes */
    if (st.state == REPLAY_PLAYING && live_ms > 3000 && !st.now[0] && !strncmp(st.web.name, "FIP", 3))
        snprintf(st.now, sizeof st.now, "Nina Simone - Sinnerman");
}

static void advance(void)
{
    uint32_t now = platform_millis(), el = now - last_ms;
    last_ms = now;
    if (st.live && st.state != REPLAY_OFF) {
        advance_live(now, el);
        return;
    }
    if (st.ended) {
        if (st.state != REPLAY_PAUSED && now - ended_at > 100000) {   /* comme le vrai lecteur */
            st.ended = hold_end = false;
            st.state = REPLAY_OFF;
        }
        return;
    }
    if (st.state == REPLAY_STARTING && (int32_t)(now - ready_at) >= 0)
        st.state = REPLAY_PLAYING;
    if (st.state != REPLAY_PLAYING)
        return;
    frac_ms += el;
    st.pos_s += frac_ms / 1000;
    frac_ms %= 1000;
    if (st.pos_s >= st.dur_s) {
        st.end_seq++;
        if (hold_end) {
            st.ended = true;            /* en silence, jusqu'à l'épisode suivant */
            st.state = REPLAY_STARTING;
            ended_at = now;
        } else {
            st.state = REPLAY_OFF;
        }
    }
}

void replay_sim_start(void)
{
    const char *m = getenv("SIM_REPLAY");
    if (!m)
        return;
    if (!strncmp(m, "web", 3)) {
        webradio_t w = {.codec = web[5].codec, .kbps = web[5].kbps};
        snprintf(w.name, sizeof w.name, "%s", web[5].name);
        snprintf(w.url, sizeof w.url, "%s", web[5].url);
        snprintf(w.country, sizeof w.country, "%s", web[5].cc);
        webradio_play(&w);
        if (strcmp(m, "web_load")) {
            ready_at = platform_millis();
            live_ms = 95000;
            snprintf(st.now, sizeof st.now, "Nina Simone - Sinnerman");
        } else {
            ready_at = platform_millis() + 3600000;
        }
        if (!strcmp(m, "web_pause"))
            delay_ms = 42000;
        return;
    }
    replay_item_t it = {.id = 1, .dur_s = 2878, .has_show = true, .start = replay_day_start(1) + 9 * 3600 + 240};
    snprintf(it.show, sizeof it.show, "%s", prog[10].show);
    snprintf(it.title, sizeof it.title, "%s", prog[10].title);
    replay_play(&it, "FRANCE INTER");
    st.pos_s = strcmp(m, "load") ? 754 : 0;
    ready_at = platform_millis() + (strcmp(m, "load") ? 0 : 3600000);
    if (!strcmp(m, "pause"))
        st.state = REPLAY_PAUSED;
}

void replay_sim_web_favs(void)
{
    static const int picks[] = {5, 9, 12, 18};      /* FIP Jazz, Mon petit France Inter, Radio Nova, BBC */
    for (unsigned i = 0; i < sizeof picks / sizeof picks[0]; i++) {
        webradio_t w = {.codec = web[picks[i]].codec, .kbps = web[picks[i]].kbps};
        snprintf(w.name, sizeof w.name, "%s", web[picks[i]].name);
        snprintf(w.url, sizeof w.url, "%s", web[picks[i]].url);
        snprintf(w.country, sizeof w.country, "%s", web[picks[i]].cc);
        webradio_fav_add(&w);
    }
}

/* Radios en ligne sur trois touches de présélection (2, 4 et 5), dont deux au nom long */
void replay_sim_web_presets(void)
{
    static const struct { int key, pick; } keys[] = {{1, 5}, {3, 11}, {4, 19}};
    for (unsigned i = 0; i < sizeof keys / sizeof keys[0]; i++) {
        webradio_t w = {.codec = web[keys[i].pick].codec, .kbps = web[keys[i].pick].kbps};
        snprintf(w.name, sizeof w.name, "%s", web[keys[i].pick].name);
        snprintf(w.url, sizeof w.url, "%s", web[keys[i].pick].url);
        snprintf(w.country, sizeof w.country, "%s", web[keys[i].pick].cc);
        app_preset_store_web(keys[i].key, &w);
    }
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

void webradio_play(const webradio_t *w)
{
    st.ended = hold_end = false;
    memset(&st.item, 0, sizeof st.item);
    snprintf(st.item.show, sizeof st.item.show, "%s", w->name);
    st.station[0] = 0;
    st.live = true;
    st.web = *w;
    st.now[0] = 0;
    st.pos_s = st.dur_s = st.delay_s = st.back_s = 0;
    live_ms = delay_ms = 0;
    st.state = REPLAY_STARTING;
    ready_at = platform_millis() + 1500;
}

void webradio_shift(int32_t seconds)
{
    if (st.state == REPLAY_OFF || !st.live)
        return;
    /* reculer : dans ce qui est gardé ; avancer : jusqu'au direct, pas au-delà */
    int64_t d = seconds == INT32_MAX ? 0 : (int64_t)delay_ms - (int64_t)seconds * 1000;
    int64_t max = (int64_t)st.back_s * 1000 + delay_ms;
    delay_ms = (uint32_t)(d < 0 ? 0 : d > max ? max : d);
    if (delay_ms > 60000)
        delay_ms = 60000;
}

void replay_play(const replay_item_t *it, const char *station)
{
    st.ended = hold_end = false;
    st.live = false;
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
    if (st.state != REPLAY_OFF && !st.live) {
        st.pos_s = s < st.dur_s ? s : st.dur_s - 2;
        if (st.ended) {             /* comme le vrai lecteur : l'émission reprend, sa fin reviendra */
            st.ended = false;
            st.state = REPLAY_PLAYING;
        }
    }
}

void replay_hold_end(bool hold)
{
    if (st.state != REPLAY_OFF && !st.live)
        hold_end = hold;
}

void replay_stop(void)
{
    st.state = REPLAY_OFF;
    st.ended = hold_end = false;
}

void replay_off(void)
{
    replay_stop();
}
