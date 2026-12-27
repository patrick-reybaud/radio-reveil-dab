/* Télécommande, côté radio : le vrai telctl.c face à une radio simulée (application, tuner, replay,
 * Bluetooth, liaison). Les ordres de la page sont exécutés comme un geste à l'écran, et l'état renvoyé
 * est celui que montre l'écran.   make -C tests/tel */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "btctl.h"
#include "btlink.h"
#include "platform.h"
#include "radio.h"
#include "replay.h"
#include "stations.h"
#include "telctl.h"

static int fails, checks;
#define CHECK(c) \
    do { \
        checks++; \
        if (!(c)) { \
            if (fails++ < 30) \
                printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); \
        } \
    } while (0)

/* --- la radio simulée */
static uint32_t now_ms = 1000;
uint32_t platform_millis(void) { return now_ms; }

static settings_t set = {.volume = 30, .volume_max = 90, .last_sid = 0xF201};
settings_t *settings_get(void) { return &set; }

static app_mode_t mode = APP_RADIO;
static int activity, played_preset = -1, played_sid;
app_mode_t app_mode(void) { return mode; }
void app_radio_on(void) { mode = APP_RADIO; }
void app_standby(void) { mode = APP_STANDBY; }
/* le volume, comme app.c : entre zéro et le seuil de coupure de l'ampli il n'y a pas de volume */
static uint8_t vol_floor;
void app_set_volume(uint8_t volume)
{
    if (volume > set.volume_max)
        volume = set.volume_max;
    if (volume && volume < vol_floor)
        volume = volume * 2 >= vol_floor ? vol_floor : 0;
    set.volume = volume;
}
bool app_volume_step(int delta)
{
    int v = set.volume + delta;
    if (v < vol_floor)
        v = delta > 0 || set.volume > vol_floor ? vol_floor : 0;
    v = v < 0 ? 0 : v > set.volume_max ? set.volume_max : v;
    bool moved = v != set.volume;
    app_set_volume((uint8_t)v);
    return moved;
}
void app_play_preset(int n) { played_preset = n; }
void app_play_station(uint16_t sid) { played_sid = sid; }
void app_user_activity(void) { activity++; }
static bool timer_rings;
static int stopped, snoozed, dismissed;
void app_alarm_stop(void) { stopped++; mode = APP_STANDBY; }
void app_snooze(void) { snoozed++; mode = APP_STANDBY; }
bool app_timer_ringing(void) { return timer_rings; }
void app_timer_dismiss(void) { dismissed++; timer_rings = false; }
static const char *preset_name[PRESETS_MAX] = {"FRANCE INTER", "", "FIP", "Radio Meuh"};
app_preset_kind_t app_preset_get(int n, char *name, size_t size)
{
    snprintf(name, size, "%s", preset_name[n] ? preset_name[n] : "");
    return !name[0] ? APP_PRESET_EMPTY : n == 3 ? APP_PRESET_WEB : APP_PRESET_DAB;
}

static station_t st[5] = {{.sid = 0xF224, .label = "FIP"}, {.sid = 0xF202, .label = "FRANCE CULTURE"}, {.sid = 0xF201, .label = "FRANCE INTER"},
                          {.sid = 0xF203, .label = "FRANCE MUSIQUE"}, {.sid = 0x1234, .label = "Une station au nom vraiment interminable, voyez"}};
static int n_st = 5;
static int st_hole = -1;                /* la liste change pendant qu'on la lit : cette station n'y est plus */
int stations_count(void) { return n_st; }
const station_t *stations_get(int i) { return i < 0 || i >= n_st || i == st_hole ? NULL : &st[i]; }
const station_t *stations_find(uint16_t sid)
{
    for (int i = 0; i < n_st; i++)
        if (st[i].sid == sid)
            return &st[i];
    return NULL;
}

static radio_status_t rs;
void radio_get_status(radio_status_t *out) { *out = rs; }
static replay_status_t rp;
void replay_get(replay_status_t *out) { *out = rp; }
static btctl_status_t bt;
void btctl_get(btctl_status_t *out) { *out = bt; }

/* liaison : ce que la radio envoie au module */
static char sent[80][48];
static int n_sent, room = 1000;
bool btlink_send(const char *text)
{
    if (strlen(text) > 47)
        CHECK(!"message trop long pour la liaison");
    if (room <= 0)
        return false;
    room--;
    if (n_sent < 80)
        snprintf(sent[n_sent], sizeof sent[0], "%s", text);
    n_sent++;
    return true;
}
static const char *find(const char *head)
{
    for (int i = n_sent < 80 ? n_sent - 1 : 79; i >= 0; i--)
        if (!strncmp(sent[i], head, strlen(head)))
            return sent[i];
    return "";
}

/* « TEL E … » : ce début, puis la signature de la liste */
static bool e_is(const char *msg, const char *head)
{
    size_t n = strlen(head);
    return !strncmp(msg, head, n) && msg[n] == ' ' && strlen(msg + n + 1) >= 1 && strlen(msg + n + 1) <= 4;
}
static unsigned sig_of(const char *msg)
{
    const char *sp = strrchr(msg, ' ');
    return sp ? (unsigned)strtoul(sp + 1, NULL, 16) : 0;
}

static void poll(int n)
{
    while (n--) {
        now_ms += 20;
        telctl_poll();
    }
}

int main(void)
{
    rs.sid = 0xF201;
    snprintf(rs.label, sizeof rs.label, "FRANCE INTER");
    snprintf(rs.dls, sizeof rs.dls, "Le 7/9.30 avec les invités de la matinale et le journal");

    /* --- Rien n'est dit tant que la page n'a rien demandé ; les messages des autres ne sont pas pris */
    poll(10);
    CHECK(n_sent == 0);
    CHECK(!telctl_event("SYNC ?") && !telctl_event("TELE") && !telctl_event("") && telctl_event("TEL ?"));

    /* --- L'état : marche, volume, station DAB+, son nom, son texte en deux messages */
    poll(1);
    CHECK(n_sent == 4 && e_is(sent[0], "TEL E 1 30 90 D F201 5") && !strcmp(sent[1], "TEL N FRANCE INTER"));
    /* (coupé entre deux mots : « matinale » ne tenait pas dans les 41 octets du premier message) */
    CHECK(!strcmp(sent[2], "TEL T Le 7/9.30 avec les invités de la") && !strcmp(sent[3], "TEL U matinale et le journal"));
    poll(20);
    CHECK(n_sent == 4);                     /* rien n'a changé : rien de plus */
    /* le texte change : lui seul est redit ; puis la page cesse de regarder, la radio se tait */
    snprintf(rs.dls, sizeof rs.dls, "Nouveau texte");
    poll(1);
    CHECK(n_sent == 6 && !strcmp(sent[4], "TEL T Nouveau texte") && !strcmp(sent[5], "TEL U "));
    /* la page regarde toujours (« TEL W » toutes les deux secondes) : rien n'est redit, les changements passent */
    for (int k = 0; k < 5; k++) {
        now_ms += 2000;
        telctl_event("TEL W");
        poll(2);
    }
    CHECK(n_sent == 6);
    snprintf(rs.dls, sizeof rs.dls, "Elle regarde encore");
    poll(1);
    CHECK(n_sent == 7 && !strcmp(sent[6], "TEL T Elle regarde encore"));     /* la suite, vide, n'a pas changé */
    now_ms += 6000;
    snprintf(rs.dls, sizeof rs.dls, "Personne ne regarde");
    poll(5);
    CHECK(n_sent == 7);
    telctl_event("TEL ?");
    poll(1);
    CHECK(n_sent == 11 && !strcmp(find("TEL T"), "TEL T Personne ne regarde"));
    /* titre et artiste, quand la station les donne */
    snprintf(rs.title, sizeof rs.title, "So What");
    snprintf(rs.artist, sizeof rs.artist, "Miles Davis");
    poll(1);
    CHECK(!strcmp(find("TEL T"), "TEL T So What · Miles Davis"));
    rs.title[0] = rs.artist[0] = 0;

    /* --- Les ordres : exécutés par la tâche de l'interface, comme un geste, et l'état suit */
    n_sent = 0;
    CHECK(telctl_event("TEL VOL 55"));
    CHECK(set.volume == 30);                /* pas dans la tâche de liaison */
    poll(1);
    CHECK(set.volume == 55 && activity == 1 && e_is(find("TEL E"), "TEL E 1 55 90 D F201 5"));
    telctl_event("TEL VOL 100");            /* borné par le volume maximal */
    poll(1);
    CHECK(set.volume == 90);
    telctl_event("TEL P 3");
    telctl_event("TEL SID F203");
    poll(1);
    CHECK(played_preset == 2 && played_sid == 0xF203);
    telctl_event("TEL NEXT");               /* FRANCE INTER est la troisième : la suivante, puis la précédente */
    poll(1);
    CHECK(played_sid == 0xF203);
    telctl_event("TEL PREV");
    poll(1);
    CHECK(played_sid == 0xF202);
    rs.sid = 0xF224;                        /* la première : la précédente est la dernière */
    telctl_event("TEL PREV");
    poll(1);
    CHECK(played_sid == 0x1234);
    rs.sid = 0;                             /* rien d'accordé : à partir de la dernière écoutée */
    telctl_event("TEL NEXT");
    poll(1);
    CHECK(played_sid == 0xF203);
    rs.sid = 0xF201;
    played_sid = 0;
    telctl_event("TEL SID ABCD");           /* station inconnue : rien */
    poll(1);
    CHECK(played_sid == 0);
    telctl_event("TEL OFF");
    poll(1);
    CHECK(mode == APP_STANDBY && e_is(find("TEL E"), "TEL E 0 90 90 - 0 5") && !strcmp(find("TEL N"), "TEL N "));
    telctl_event("TEL OFF");                /* déjà en veille : sans effet */
    telctl_event("TEL ON");
    poll(1);
    CHECK(mode == APP_RADIO && e_is(find("TEL E"), "TEL E 1 90 90 D F201 5"));
    mode = APP_RINGING;                     /* un réveil sonne : la page le voit, « veille » ne l'arrête pas */
    telctl_event("TEL OFF");
    poll(1);
    CHECK(mode == APP_RINGING && !strncmp(find("TEL E"), "TEL E 2 ", 8));
    /* ni une station, ni une touche, ni « marche » ne le font taire ; et le volume de l'écoute, qui ne
     * s'entendrait pas (le réveil a le sien), n'est pas changé pour la suite */
    played_sid = 0;
    played_preset = -1;
    telctl_event("TEL SID F203");
    telctl_event("TEL P 1");
    telctl_event("TEL NEXT");
    telctl_event("TEL ON");
    telctl_event("TEL VOL 0");
    telctl_event("TEL VOL-");
    poll(1);
    CHECK(mode == APP_RINGING && played_sid == 0 && played_preset == -1 && set.volume == 90);
    /* le rappel, puis l'arrêt : comme les deux boutons de l'écran qui sonne */
    telctl_event("TEL SNOOZE");
    poll(1);
    CHECK(snoozed == 1 && stopped == 0 && mode == APP_STANDBY && !strncmp(find("TEL E"), "TEL E 0 ", 8));
    mode = APP_RINGING;
    telctl_event("TEL STOP");
    poll(1);
    CHECK(snoozed == 1 && stopped == 1 && mode == APP_STANDBY);
    /* rien ne sonne : ces deux ordres ne font rien */
    mode = APP_RADIO;
    telctl_event("TEL STOP");
    telctl_event("TEL SNOOZE");
    poll(1);
    CHECK(snoozed == 1 && stopped == 1 && dismissed == 0 && mode == APP_RADIO);
    /* le minuteur sonne par-dessus la radio : la page le voit, « STOP » l'arrête, la radio continue */
    timer_rings = true;
    poll(1);
    CHECK(!strncmp(find("TEL E"), "TEL E 3 ", 8));
    telctl_event("TEL SNOOZE");
    poll(1);
    CHECK(timer_rings && snoozed == 1);
    telctl_event("TEL STOP");
    poll(1);
    CHECK(!timer_rings && dismissed == 1 && stopped == 1 && mode == APP_RADIO && !strncmp(find("TEL E"), "TEL E 1 ", 8));

    /* --- Le volume par crans (boutons − et + de la page) : comme la molette. Avec un seuil de coupure de
     * l'ampli, le seuil est un cran : on y arrive en montant de zéro, on le quitte pour zéro en descendant. */
    telctl_event("TEL VOL 30");
    telctl_event("TEL VOL+");
    poll(1);
    CHECK(set.volume == 32);
    telctl_event("TEL VOL-");
    telctl_event("TEL VOL-");
    poll(1);
    CHECK(set.volume == 28 && e_is(find("TEL E"), "TEL E 1 28 90 D F201 5"));
    telctl_event("TEL VOL 90");
    telctl_event("TEL VOL+");
    poll(1);
    CHECK(set.volume == 90);
    vol_floor = 10;
    telctl_event("TEL VOL 0");
    telctl_event("TEL VOL+");               /* de zéro, un cran : le seuil, pas 2 que la radio ramènerait à zéro */
    poll(1);
    CHECK(set.volume == 10);
    telctl_event("TEL VOL+");
    poll(1);
    CHECK(set.volume == 12);
    telctl_event("TEL VOL-");
    poll(1);
    CHECK(set.volume == 10);
    telctl_event("TEL VOL-");               /* du seuil, un cran : zéro, ampli coupé */
    poll(1);
    CHECK(set.volume == 0);
    telctl_event("TEL VOL-");
    poll(1);
    CHECK(set.volume == 0);
    telctl_event("TEL VOL 3");              /* au curseur, sous le seuil : le plus proche des deux */
    poll(1);
    CHECK(set.volume == 0);
    telctl_event("TEL VOL 6");
    poll(1);
    CHECK(set.volume == 10 && e_is(find("TEL E"), "TEL E 1 10 90 D F201 5"));
    vol_floor = 0;
    telctl_event("TEL VOL 90");
    poll(1);
    {
        static const char *const bad[] = {"TEL VOL+ ", "TEL VOL++", "TEL VOL+1", "TEL VOL -", "TEL VOL*"};
        for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
            n_sent = 0;
            telctl_event(bad[i]);
            poll(1);
            CHECK(!strcmp(find("TEL ERR"), "TEL ERR ARG") && set.volume == 90);
        }
    }

    /* --- Ordres illisibles : dits, sans rien faire */
    {
        static const char *const bad[] = {"TEL", "TEL VOL", "TEL VOL 101", "TEL VOL -1", "TEL VOL 5 5", "TEL VOL x", "TEL P 0", "TEL P 9",
                                          "TEL SID 0", "TEL SID 10000", "TEL SID G1", "TEL AUTRE", "TEL ON 1", "TEL VOL +5"};
        int v = set.volume;
        for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
            n_sent = 0;
            activity = 0;
            CHECK(telctl_event(bad[i]));
            poll(1);
            CHECK(!strcmp(find("TEL ERR"), "TEL ERR ARG") && activity == 0 && set.volume == v);
        }
    }

    /* --- Ce qui s'écoute d'autre : radio en ligne, replay, téléphone */
    rp.state = REPLAY_PLAYING;
    rp.live = true;
    snprintf(rp.web.name, sizeof rp.web.name, "Radio Meuh");
    snprintf(rp.now, sizeof rp.now, "Un titre");
    poll(1);
    CHECK(e_is(find("TEL E"), "TEL E 1 90 90 W 0 5") && !strcmp(find("TEL N"), "TEL N Radio Meuh") && !strcmp(find("TEL T"), "TEL T Un titre"));
    rp.live = false;
    snprintf(rp.station, sizeof rp.station, "France Inter");
    snprintf(rp.item.title, sizeof rp.item.title, "Affaires sensibles");
    poll(1);
    CHECK(!strncmp(find("TEL E"), "TEL E 1 90 90 R ", 16) && !strcmp(find("TEL N"), "TEL N France Inter") && !strcmp(find("TEL T"), "TEL T Affaires sensibles"));
    bt.phone_playing = true;
    snprintf(bt.phone_name, sizeof bt.phone_name, "Pixel 8");
    snprintf(bt.title, sizeof bt.title, "Blue in Green");
    poll(1);
    CHECK(!strncmp(find("TEL E"), "TEL E 1 90 90 T ", 16) && !strcmp(find("TEL N"), "TEL N Pixel 8") && !strcmp(find("TEL T"), "TEL T Blue in Green"));
    /* le téléphone joue aussi poste en veille (la veille ne coupe pas la musique) : la page le montre */
    mode = APP_STANDBY;
    poll(1);
    CHECK(!strncmp(find("TEL E"), "TEL E 0 90 90 T ", 16) && !strcmp(find("TEL N"), "TEL N Pixel 8") && !strcmp(find("TEL T"), "TEL T Blue in Green"));
    bt.phone_playing = false;
    poll(1);
    CHECK(!strncmp(find("TEL E"), "TEL E 0 90 90 - ", 16) && !strcmp(find("TEL N"), "TEL N ") && !strcmp(find("TEL T"), "TEL T "));
    mode = APP_RADIO;
    rp.state = REPLAY_OFF;

    /* --- Textes longs, accents, caractères de commande : jamais plus de 47 octets, jamais un caractère coupé */
    snprintf(rs.label, sizeof rs.label, "Éééééééééééééééééééééééé");                /* 24 « é » : 48 octets */
    snprintf(rs.dls, sizeof rs.dls, "àâäéèêëîïôöùûüç àâäéèêëîïôöùûüç àâäéèêëîïôöùûüç àâäéèêëîïôöùûüç\tfin\n");
    poll(1);
    {
        const char *n = find("TEL N"), *t = find("TEL T"), *u = find("TEL U");
        CHECK(strlen(n) <= 47 && strlen(t) <= 47 && strlen(u) <= 47);
        CHECK(strlen(n) == 6 + 40 && ((unsigned char)n[strlen(n) - 1] & 0xC0) == 0x80);     /* vingt « é » entiers */
        CHECK(strlen(t) > 6 && strlen(u) > 6 && !strchr(t, '\t') && !strchr(u, '\t') && !strchr(u, '\n'));
        /* ni l'un ni l'autre ne finit au milieu d'un caractère */
        CHECK(((unsigned char)t[strlen(t) - 1] & 0xC0) != 0xC0 && ((unsigned char)u[strlen(u) - 1] & 0xC0) != 0xC0);
    }
    snprintf(rs.label, sizeof rs.label, "FRANCE INTER");
    snprintf(rs.dls, sizeof rs.dls, "court");

    /* --- La liste : huit présélections, les stations, la fin ; par petits paquets, sans rien perdre quand
     *     la file de la liaison est pleine */
    poll(2);
    n_sent = 0;
    telctl_event("TEL LIST");
    poll(1);
    CHECK(n_sent == 4 && !strcmp(sent[0], "TEL K 1 D FRANCE INTER") && !strcmp(sent[1], "TEL K 2 - ") && !strcmp(sent[3], "TEL K 4 W Radio Meuh"));
    room = 1;
    poll(3);                                /* une place, puis plus aucune */
    CHECK(n_sent == 5);
    room = 1000;
    poll(10);
    CHECK(n_sent == 8 + 5 + 1 && !strcmp(sent[8], "TEL S 0 F224 FIP") && !strcmp(sent[10], "TEL S 2 F201 FRANCE INTER"));
    CHECK(!strncmp(sent[12], "TEL S 4 1234 Une station au nom vraiment", 40) && strlen(sent[12]) <= 47 && !strcmp(sent[13], "TEL L 5"));
    poll(5);
    CHECK(n_sent == 14);
    /* redemandée pendant l'envoi : elle repart du début */
    n_sent = 0;
    telctl_event("TEL LIST");
    poll(1);
    telctl_event("TEL LIST");
    poll(10);
    CHECK(!strcmp(sent[4], "TEL K 1 D FRANCE INTER") && !strcmp(find("TEL L"), "TEL L 5"));
    /* aucune station (poste jamais réglé) : la liste est vide, les voisines ne font rien */
    n_st = 0;
    n_sent = 0;
    played_sid = 0;
    telctl_event("TEL LIST");
    telctl_event("TEL NEXT");
    poll(10);
    CHECK(!strcmp(find("TEL L"), "TEL L 0") && !strcmp(find("TEL K 8"), "TEL K 8 - ") && !find("TEL S")[0] && played_sid == 0);
    n_st = 5;

    /* --- La liste change pendant qu'on la lit (une recherche se termine) : la station visée n'y est plus.
     * Rien ne plante ; la liste s'arrête là, et le module, à qui il en manque, la redemandera. */
    poll(8);
    n_sent = 0;
    st_hole = 2;
    telctl_event("TEL LIST");
    poll(8);
    CHECK(!strcmp(find("TEL S"), "TEL S 1 F202 FRANCE CULTURE") && !strcmp(find("TEL L"), "TEL L 5") && n_sent == 8 + 2 + 1);
    played_sid = 0;
    rs.sid = 0xF202;
    telctl_event("TEL NEXT");               /* la suivante est justement celle qui manque */
    telctl_event("TEL ?");
    poll(1);
    CHECK(played_sid == 0);
    st_hole = -1;
    rs.sid = 0xF201;
    poll(2);

    /* --- La signature de la liste : la même tant que rien ne change ; une présélection ou une station qui
     * change la change, au plus tard quand la page redemande tout (toutes les dix secondes) */
    {
        telctl_event("TEL ?");
        poll(1);
        unsigned a = sig_of(find("TEL E"));
        CHECK(a != 0);
        telctl_event("TEL ?");
        poll(1);
        CHECK(sig_of(find("TEL E")) == a);
        preset_name[1] = "FRANCE CULTURE";      /* une touche de plus */
        poll(3);
        CHECK(sig_of(find("TEL E")) == a);      /* pas recalculée à chaque tour */
        telctl_event("TEL ?");
        poll(1);
        unsigned b = sig_of(find("TEL E"));
        CHECK(b != a && b != 0);
        snprintf(st[0].label, sizeof st[0].label, "FIP NOVA");     /* une station renommée */
        telctl_event("TEL ?");
        poll(1);
        unsigned c = sig_of(find("TEL E"));
        CHECK(c != b && c != a);
        n_st = 4;                               /* une recherche : tout de suite, sans attendre */
        poll(1);
        CHECK(sig_of(find("TEL E")) != c && strstr(find("TEL E"), " 4 "));
        n_st = 5;
        preset_name[1] = "";
        snprintf(st[0].label, sizeof st[0].label, "FIP");
        telctl_event("TEL ?");
        poll(1);
        CHECK(sig_of(find("TEL E")) == a);      /* revenue à l'état de départ : la même signature */
    }

    /* --- File pleine au moment de dire l'état : il repart au tour suivant, entier */
    telctl_event("TEL ?");
    room = 2;
    n_sent = 0;
    poll(1);
    CHECK(n_sent == 2);
    room = 1000;
    poll(1);
    CHECK(n_sent == 6 && !strncmp(sent[2], "TEL E", 5) && !strncmp(sent[5], "TEL U", 5));

    /* --- Plus d'ordres que la file n'en tient : les premiers passent, le surplus est refusé et dit */
    n_sent = 0;
    for (int i = 0; i < 12; i++)
        telctl_event("TEL VOL 40");
    poll(1);
    CHECK(set.volume == 40 && !strcmp(find("TEL ERR"), "TEL ERR ARG"));

    /* --- Liaison perdue : les ordres en attente ne valent plus, et la radio attend qu'on lui redemande */
    telctl_event("TEL VOL 10");
    telctl_link(false);
    telctl_link(true);
    n_sent = 0;
    poll(5);
    CHECK(set.volume == 40 && n_sent == 0);

    /* --- Page ouverte : le module est gardé allumé en veille, vingt secondes après son dernier message ;
     * une coupure de la liaison ne lâche pas la garde, deux messages perdus non plus */
    CHECK(telctl_hold());                   /* (le « TEL VOL 10 » d'il y a un instant) */
    now_ms += 25000;
    poll(1);
    CHECK(!telctl_hold());
    telctl_event("TEL W");
    CHECK(telctl_hold());
    for (int k = 0; k < 20; k++) {          /* la page regarde, un message sur trois arrive */
        now_ms += 2000;
        if (k % 3 == 0)
            telctl_event("TEL W");
        poll(1);
        CHECK(telctl_hold());
    }
    telctl_event("TEL W");
    telctl_link(false);
    telctl_link(true);
    poll(1);
    CHECK(telctl_hold());
    now_ms += 19000;
    poll(1);
    CHECK(telctl_hold());
    now_ms += 2000;
    poll(1);
    CHECK(!telctl_hold());
    n_sent = 0;

    /* --- Sept semaines plus tard, le compteur de temps a fait le tour et repasse à deux secondes après le
     * dernier message de la page. L'heure de ce message n'est plus comparée une fois échue : sans cela la
     * radio croirait que la page regarde encore, reparlerait dans le vide, et garderait le module allumé. */
    telctl_event("TEL ?");
    poll(1);
    now_ms += 30000;
    poll(1);
    CHECK(!telctl_hold());
    n_sent = 0;
    now_ms += 0u - 30000u - 20u + 2000u;    /* 2^32 ms après ce « TEL ? », plus deux secondes */
    snprintf(rs.dls, sizeof rs.dls, "bien plus tard");
    poll(5);
    CHECK(n_sent == 0 && !telctl_hold());
    telctl_event("TEL ?");
    poll(1);
    CHECK(n_sent == 4 && !strcmp(find("TEL T"), "TEL T bien plus tard") && telctl_hold());

    printf("télécommande, côté radio : %d contrôles, %d échec(s)\n", checks, fails);
    return fails != 0;
}
