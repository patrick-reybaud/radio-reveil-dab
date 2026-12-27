/* Poste et enceinte ensemble : le vrai duoctl.c (profil de l'enceinte reliée, messages de la page de
 * mesure, bips) et le vrai spkprof.c, face à une sortie audio, une liaison et un stockage simulés.
 *   make -C tests/duo */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "FreeRTOS.h"
#include "audio_out.h"
#include "blob.h"
#include "btlink.h"
#include "duoctl.h"
#include "platform.h"
#include "settings.h"
#include "spkprof.h"

static int fails, checks;
#define CHECK(c) \
    do { \
        checks++; \
        if (!(c)) { \
            if (fails++ < 30) \
                printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); \
        } \
    } while (0)

/* --- le reste de la radio, simulé */
static uint32_t now_ms = 1000;
uint32_t platform_millis(void) { return now_ms; }

static settings_t set;
static int set_saves;
settings_t *settings_get(void) { return &set; }
void settings_save(void) { CHECK(!stub_critical); set_saves++; }

static uint8_t kept[256];
static size_t kept_len;
static int writes;
size_t blob_load_max(store_key_t key, uint16_t ver, void *data, size_t max)
{
    (void)key, (void)ver;
    CHECK(!stub_critical);      /* la vraie lecture prend le verrou du stockage */
    if (!kept_len || kept_len > max)
        return 0;
    memcpy(data, kept, kept_len);
    return kept_len;
}
bool blob_save(store_key_t key, uint16_t ver, const void *data, size_t len)
{
    (void)key, (void)ver;
    CHECK(!stub_critical);
    memcpy(kept, data, len);
    kept_len = len;
    writes++;
    return true;
}

/* liaison : ce que la radio envoie au module */
static char sent[16][64];
static int n_sent;
static bool link_full;
bool btlink_send(const char *text)
{
    CHECK(!stub_critical);
    if (link_full)
        return false;
    snprintf(sent[n_sent % 16], sizeof sent[0], "%s", text);
    n_sent++;
    return true;
}
static const char *last(void) { return n_sent ? sent[(n_sent - 1) % 16] : ""; }

/* sortie audio : ce que duoctl lui commande */
static struct { int mode, delay, local, remote, muted, bips_asked, bips_left, bips_calls, lvl_l, lvl_r; bool refuse, ringing, ear; } out = {.mode = -1};
void audio_out_duo(duo_mode_t mode, uint16_t delay_ms) { out.mode = mode; out.delay = delay_ms; }
void audio_out_duo_volumes(uint8_t l, uint8_t r, bool ringing) { out.local = l; out.remote = r; out.ringing = ringing; }
void audio_out_bips_level(int16_t l, int16_t r) { out.lvl_l = l; out.lvl_r = r; }
void audio_out_mute_internal(bool mute) { out.muted = mute; }
bool audio_out_bips(uint8_t cycles, int16_t l, int16_t r, bool ear)
{
    CHECK(!stub_critical);
    out.bips_calls++;
    if (cycles && out.refuse)
        return false;
    if (cycles) {
        out.lvl_l = l;
        out.lvl_r = r;
        out.ear = ear;
    }
    out.bips_asked = out.bips_left = cycles;
    return true;
}
uint8_t audio_out_bips_left(void) { return (uint8_t)out.bips_left; }

static const char *A = "47:48:1A:BB:91:D2", *B = "4c:87:5d:1a:22:31";
static duoctl_status_t s;

/* quelques tours de la tâche de liaison */
static bool awake = true;
static void tick(bool on, const char *addr, bool ringing)
{
    for (int i = 0; i < 3; i++) {
        now_ms += 10;
        duoctl_tick(on, addr, ringing, awake);
    }
    duoctl_get(&s);
}

int main(void)
{
    set.volume = 53;            /* comme au poste, le jour où la mesure n'a pas abouti */
    set.volume_max = 90;
    duoctl_init();
    /* --- Sans enceinte : le poste joue seul, et la radio ne dit rien au module qui n'a rien demandé */
    tick(false, "", false);
    CHECK(out.mode == DUO_OFF && out.delay == 0 && !out.muted && out.local == 0 && out.remote == 0 && n_sent == 0);
    CHECK(!s.speaker && !s.profile && s.delay_ms == DUO_DELAY_DEFAULT_MS && s.bips == 0);
    CHECK(!duoctl_event("SPK ON 47:48:1A:BB:91:D2") && !duoctl_event("SYNCHRO") && !duoctl_event(""));

    /* --- Le module demande où on en est : il a sa réponse, une fois */
    CHECK(duoctl_event("SYNC ?"));
    tick(false, "", false);
    CHECK(n_sent == 1 && !strcmp(last(), "SYNC ETAT 0 0 350 0 0 0 0 0"));
    tick(false, "", false);
    CHECK(n_sent == 1);

    /* --- Une enceinte jamais vue se relie : réglages d'origine, le poste se tait (mode 0) */
    tick(true, A, false);
    CHECK(s.speaker && s.profile && !s.measured && s.delay_ms == 350);
    /* le poste 12 dB en dessous, en attendant mieux : une petite enceinte ne s'entendrait pas à côté de lui */
    CHECK(out.muted && out.mode == DUO_OFF && out.delay == 350 && !strcmp(last(), "SYNC ETAT 1 0 350 -120 0 0 0 0") && out.local == 0);
    CHECK(spkprof_count() == 0);            /* pas de profil tant que rien n'est réglé */

    /* --- Réglage à l'écran : « le poste joue aussi », retard, volumes ; gardés dans le profil de l'enceinte */
    duoctl_set_mode(DUO_BOTH);
    tick(true, A, false);
    CHECK(!out.muted && out.mode == DUO_BOTH && set.spk_duo == DUO_BOTH && set_saves == 1);
    CHECK(!strcmp(last(), "SYNC ETAT 1 1 350 -120 0 0 0 0") && out.local == 120 && !out.ringing);
    duoctl_set_delay(243);                  /* par pas de 5 ms */
    duoctl_set_volumes(35, 10);
    tick(true, A, false);
    CHECK(out.delay == 245 && out.local == 35 && out.remote == 10 && !strcmp(last(), "SYNC ETAT 1 1 245 -35 -10 0 0 0"));
    CHECK(spkprof_count() == 1 && set.spk_delay == 0);      /* le retard d'origine n'a pas bougé */
    /* écrit deux secondes après le dernier geste, une seule fois, et pas dans la tâche de liaison */
    duoctl_poll();
    CHECK(writes == 0);
    now_ms += 2100;
    duoctl_poll();
    duoctl_poll();
    CHECK(writes == 1);

    /* --- La page de mesure : bips, puis réglage mesuré */
    n_sent = 0;
    CHECK(duoctl_event("SYNC BIPS 5 -200 -100"));
    CHECK(out.bips_asked == 5 && n_sent == 0 && !out.ear);
    CHECK(out.lvl_l == -200 && out.lvl_r == -100);  /* chaque côté à son niveau, où que soit le volume d'écoute */
    tick(true, A, false);
    CHECK(s.bips == 5 && !strcmp(last(), "SYNC ETAT 2 1 245 -35 -10 0 -200 -100"));
    out.bips_left = 2;
    tick(true, A, false);
    CHECK(s.bips == 2 && n_sent == 1);      /* la phase n'a pas changé : rien de plus à dire */
    out.bips_left = 0;
    tick(true, A, false);
    CHECK(s.bips == 0 && !strcmp(last(), "SYNC ETAT 1 1 245 -35 -10 0 0 0"));
    CHECK(duoctl_event("SYNC REGLE 187 -62 0 1"));
    tick(true, A, false);
    CHECK(s.measured && s.delay_ms == 185 && s.vol_local == 62 && s.vol_remote == 0);
    CHECK(out.delay == 185 && out.local == 62 && out.remote == 0 && !strcmp(last(), "SYNC ETAT 1 1 185 -62 0 1 0 0"));
    CHECK(duoctl_event("SYNC MODE 3"));
    tick(true, A, false);
    CHECK(set.spk_duo == DUO_RIGHT && out.mode == DUO_RIGHT && !strcmp(last(), "SYNC ETAT 1 3 185 -62 0 1 0 0"));
    /* retouché à la main ensuite : ce n'est plus une mesure */
    duoctl_set_delay(190);
    tick(true, A, false);
    CHECK(!s.measured && !strcmp(last(), "SYNC ETAT 1 3 190 -62 0 0 0 0"));
    /* de même quand c'est aux curseurs de la page */
    CHECK(duoctl_event("SYNC REGLE 200 -15 -5 0"));
    tick(true, A, false);
    CHECK(!s.measured && s.delay_ms == 200 && !strcmp(last(), "SYNC ETAT 1 3 200 -15 -5 0 0 0"));
    CHECK(duoctl_event("SYNC REGLE 187 -62 0 1"));
    tick(true, A, false);

    /* --- En mode « le poste se tait », le poste joue quand même ses bips, puis se tait de nouveau */
    duoctl_set_mode(DUO_OFF);
    tick(true, A, false);
    CHECK(out.muted && out.local == 0);     /* son volume propre n'a pas d'objet quand il se tait */
    duoctl_event("SYNC BIPS 3");
    tick(true, A, false);
    CHECK(!out.muted && s.bips == 3);
    duoctl_event("SYNC BIPS 0");
    CHECK(out.bips_asked == 0);
    tick(true, A, false);
    CHECK(out.muted && s.bips == 0 && !strcmp(last(), "SYNC ETAT 1 0 185 -62 0 1 0 0"));
    duoctl_set_mode(DUO_BOTH);
    tick(true, A, false);

    /* --- Niveau des bips : celui demandé, jamais plus que ce que donne le volume maximal réglé, de chaque côté ; la page
     * l'apprend. Sans niveaux (page du module 0.17.1) : le même des deux côtés */
    {
        static const struct { int vmax; const char *ask; int l, r; } v[] = {
            {100, "SYNC BIPS 2 0 0", 0, 0}, {90, "SYNC BIPS 2 0 0", -50, -25}, {90, "SYNC BIPS 2 -60 -10", -60, -25}, {90, "SYNC BIPS 2 -250 0", -250, -25},
            {60, "SYNC BIPS 2 -120 -30", -200, -100}, {90, "SYNC BIPS 2 -900 -900", -900, -900}, {90, "SYNC BIPS 2", DUOCTL_BIPS_LEVEL, DUOCTL_BIPS_LEVEL}};
        for (unsigned i = 0; i < sizeof v / sizeof v[0]; i++) {
            char want[64];
            set.volume_max = (uint8_t)v[i].vmax;
            duoctl_event(v[i].ask);
            CHECK(out.lvl_l == v[i].l && out.lvl_r == v[i].r && !out.ear);
            tick(true, A, false);
            snprintf(want, sizeof want, "SYNC ETAT 2 1 185 -62 0 1 %d %d", v[i].l, v[i].r);
            CHECK(!strcmp(last(), want) && strlen(want) < 56);
            duoctl_event("SYNC BIPS 0");
            tick(true, A, false);
        }
        set.volume_max = 100;
    }

    /* --- Essai à l'oreille : l'équilibre réglé, le poste à -12 dB au plus ; retouché, il s'entend aussitôt */
    CHECK(duoctl_event("SYNC ESSAI 2") && out.ear && out.bips_asked == 2);
    CHECK(out.lvl_l == -120 && out.lvl_r == -58);
    tick(true, A, false);
    CHECK(s.ear && s.bips == 2 && !strcmp(last(), "SYNC ETAT 2 1 185 -62 0 1 -120 -58"));
    duoctl_set_volumes(200, 0);
    tick(true, A, false);
    CHECK(out.lvl_l == -200 && out.lvl_r == 0);     /* l'enceinte ne peut pas plus : c'est le poste qui baisse */
    duoctl_set_volumes(0, 80);
    tick(true, A, false);
    CHECK(out.lvl_l == -120 && out.lvl_r == -200);
    set.volume_max = 60;                            /* volume maximal bas : tous deux baissés, l'écart reste */
    duoctl_set_volumes(100, 0);
    tick(true, A, false);
    CHECK(out.lvl_l == -200 && out.lvl_r == -100);
    set.volume_max = 90;
    duoctl_set_delay(300);                          /* le retard aussi, par la même ligne que le programme */
    tick(true, A, false);
    CHECK(out.delay == 300 && s.ear);
    CHECK(duoctl_ear(false));
    tick(true, A, false);
    CHECK(!s.ear && s.bips == 0 && out.bips_asked == 0);
    CHECK(duoctl_ear(true));                        /* depuis l'écran */
    tick(true, A, false);
    CHECK(s.ear && s.bips == DUOCTL_BIPS_MAX);
    CHECK(duoctl_event("SYNC BIPS 3 -200 -100"));   /* la page prend la suite : ses niveaux, pas ceux de l'essai */
    tick(true, A, false);
    CHECK(!s.ear && s.bips == 3 && !out.ear && out.lvl_l == -200 && out.lvl_r == -100);
    duoctl_event("SYNC BIPS 0");
    tick(true, A, true);
    CHECK(!duoctl_ear(true) && !duoctl_ear(true));  /* un réveil sonne */
    tick(false, A, false);
    CHECK(!duoctl_ear(true));                       /* plus d'enceinte */
    tick(true, A, false);
    CHECK(duoctl_event("SYNC REGLE 187 -62 0 1"));
    tick(true, A, false);

    /* --- Demandes refusées : dites, sans rien changer */
    {
        static const struct { const char *msg, *err; } bad[] = {
            {"SYNC", "ARG"}, {"SYNC BIPS", "ARG"}, {"SYNC BIPS 31", "ARG"}, {"SYNC BIPS -1", "ARG"}, {"SYNC BIPS 3 4", "ARG"}, {"SYNC BIPS 3 1 0", "ARG"}, {"SYNC BIPS 3 0 -901", "ARG"}, {"SYNC BIPS 3 -1 -1 0", "ARG"},
            {"SYNC ESSAI", "ARG"}, {"SYNC ESSAI 31", "ARG"}, {"SYNC ESSAI 2 -100 -100", "ARG"},
            {"SYNC BIPS x", "ARG"}, {"SYNC BIPS 3x", "ARG"}, {"SYNC REGLE 100 0", "ARG"}, {"SYNC REGLE 1001 0 0 1", "ARG"},
            {"SYNC REGLE -1 0 0 1", "ARG"}, {"SYNC REGLE 100 5 0 1", "ARG"}, {"SYNC REGLE 100 0 -251 1", "ARG"},
            {"SYNC REGLE 100 0 0", "ARG"}, {"SYNC REGLE 100 0 0 2", "ARG"}, {"SYNC REGLE 100 0 0 1 1", "ARG"}, {"SYNC MODE 4", "ARG"}, {"SYNC MODE", "ARG"}, {"SYNC AUTRE 1", "ARG"},
            {"SYNC REGLE 99999999999999999999 0 0 1", "ARG"},
        };
        for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
            char want[24];
            n_sent = 0;
            CHECK(duoctl_event(bad[i].msg));
            snprintf(want, sizeof want, "SYNC ERR %s", bad[i].err);
            CHECK(n_sent == 1 && !strcmp(sent[0], want));
            tick(true, A, false);
            CHECK(s.delay_ms == 185 && s.vol_local == 62 && s.vol_remote == 0 && s.mode == DUO_BOTH && s.bips == 0);
        }
    }
    /* un réveil sonne : pas de bips, et le poste sonne à plein volume */
    tick(true, A, true);
    CHECK(out.local == 62 && out.ringing && !out.muted);
    n_sent = 0;
    duoctl_event("SYNC BIPS 2");
    CHECK(!strcmp(sent[0], "SYNC ERR REVEIL") && out.bips_asked == 0);
    tick(true, A, false);
    CHECK(out.local == 62 && !out.ringing);
    /* poste en veille : son ampli est coupé, il ne jouerait pas ses bips ; refusés, et arrêtés s'ils étaient en cours */
    awake = false;
    tick(true, A, false);
    n_sent = 0;
    duoctl_event("SYNC BIPS 2");
    CHECK(!strcmp(sent[0], "SYNC ERR VEILLE") && out.bips_asked == 0);
    awake = true;
    tick(true, A, false);
    duoctl_event("SYNC BIPS 4");
    tick(true, A, false);
    CHECK(s.bips == 4);
    awake = false;
    tick(true, A, false);
    CHECK(out.bips_asked == 0 && s.bips == 0);
    awake = true;
    tick(true, A, false);
    /* la station écoutée n'est pas à 48 kHz : la sortie audio refuse */
    out.refuse = true;
    n_sent = 0;
    duoctl_event("SYNC BIPS 2");
    CHECK(!strcmp(sent[0], "SYNC ERR SON"));
    out.refuse = false;
    /* des bips en cours quand un réveil se met à sonner : arrêtés */
    duoctl_event("SYNC BIPS 4");
    tick(true, A, false);
    CHECK(s.bips == 4);
    tick(true, A, true);
    CHECK(out.bips_asked == 0 && s.bips == 0);
    tick(true, A, false);

    /* --- L'enceinte est perdue pendant des bips : arrêtés, le poste joue seul, le module le sait */
    duoctl_event("SYNC BIPS 4");
    tick(true, A, false);
    tick(false, A, false);
    CHECK(out.bips_asked == 0 && !s.speaker && s.profile && out.delay == 0 && out.local == 0 && out.remote == 0 && !out.muted);
    CHECK(!strcmp(last(), "SYNC ETAT 0 1 185 -62 0 1 0 0"));
    n_sent = 0;
    duoctl_event("SYNC BIPS 2");
    CHECK(!strcmp(sent[0], "SYNC ERR ENCEINTE"));
    /* absente mais gardée : son profil se règle encore, par la page comme à l'écran */
    duoctl_event("SYNC REGLE 200 -62 0 1");
    tick(false, A, false);
    CHECK(s.delay_ms == 200 && s.measured);

    /* --- Une autre enceinte : réglages d'origine ; la première revient : les siens */
    tick(true, B, false);
    CHECK(s.delay_ms == 350 && s.vol_local == DUOCTL_LOCAL_DEFAULT && !s.measured && out.delay == 350);
    duoctl_event("SYNC REGLE 410 0 -80 1");
    tick(true, B, false);
    CHECK(out.delay == 410 && out.remote == 80 && spkprof_count() == 2);
    tick(true, A, false);
    CHECK(s.delay_ms == 200 && s.vol_local == 62 && s.vol_remote == 0 && s.measured && out.delay == 200 && out.remote == 0);
    /* plus aucune enceinte gardée : retard d'origine, que l'écran règle alors pour toutes les nouvelles */
    tick(false, "", false);
    CHECK(!s.profile && s.delay_ms == 350);
    n_sent = 0;
    duoctl_event("SYNC REGLE 100 0 0 1");
    CHECK(!strcmp(sent[0], "SYNC ERR ENCEINTE"));
    duoctl_set_volumes(50, 50);             /* sans objet : ignoré */
    duoctl_set_delay(300);
    tick(false, "", false);
    CHECK(s.delay_ms == 300 && s.vol_local == 0 && set.spk_delay == duo_delay_store(300) && spkprof_count() == 2);
    tick(true, "00:11:22:33:44:55", false);
    CHECK(s.delay_ms == 300);
    tick(true, A, false);
    CHECK(s.delay_ms == 200);

    /* --- File de la liaison pleine : l'état repart au tour suivant */
    link_full = true;
    n_sent = 0;
    duoctl_set_delay(250);
    tick(true, A, false);
    CHECK(n_sent == 0);
    link_full = false;
    tick(true, A, false);
    CHECK(n_sent == 1 && !strcmp(last(), "SYNC ETAT 1 1 250 -62 0 0 0 0"));

    /* --- Liaison perdue puis revenue : le module doit redemander, la radio ne parle pas dans le vide */
    duoctl_event("SYNC BIPS 2");
    duoctl_link(false);
    CHECK(out.bips_asked == 0);
    duoctl_link(true);
    n_sent = 0;
    duoctl_set_delay(260);
    tick(true, A, false);
    CHECK(n_sent == 0);
    duoctl_event("SYNC ?");
    tick(true, A, false);
    CHECK(n_sent == 1 && !strcmp(last(), "SYNC ETAT 1 1 260 -62 0 0 0 0"));

    /* --- Adresse illisible : comme sans enceinte gardée, rien ne déborde */
    tick(true, "pas une adresse", false);
    CHECK(!s.profile && s.speaker);
    tick(true, NULL, false);
    CHECK(!s.profile);

    /* --- Tout ce qui a été réglé est gardé */
    now_ms += 3000;
    duoctl_poll();
    spkprof_init();
    {
        uint8_t a[6];
        spkprof_addr(A, a);
        const spkprof_t *p = spkprof_find(a, false);
        CHECK(p && duo_delay_ms(p->delay) == 260 && p->vol_local == 62 && p->measured == 0);
        spkprof_addr(B, a);
        p = spkprof_find(a, false);
        CHECK(p && duo_delay_ms(p->delay) == 410 && p->vol_remote == 80 && p->measured == 1);
    }

    printf("profil de l'enceinte et page de mesure : %d contrôles, %d échec(s)\n", checks, fails);
    return fails != 0;
}
