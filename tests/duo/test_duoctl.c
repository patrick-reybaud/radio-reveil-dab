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

#define MIC_HOLD_MAX 45000u       /* garde-fou de duoctl.c (MIC_HOLD_MAX_MS) */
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
static char mic_msg[64];        /* dernière demande d'écoute aux micros du module */
static int n_mic;
static uint32_t ask_at;         /* et son heure */
bool btlink_send(const char *text)
{
    CHECK(!stub_critical);
    if (link_full)
        return false;
    snprintf(sent[n_sent % 16], sizeof sent[0], "%s", text);
    n_sent++;
    if (!strncmp(text, "MIC ", 4)) {
        snprintf(mic_msg, sizeof mic_msg, "%s", text);
        n_mic++;
        ask_at = platform_millis();
    }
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
/* silence et bip éclair, pour la mesure par les micros du module */
static struct { int calls, l, r, mutes, need, tap, loc, rate; bool mute, refuse, refuse_mute, ready; } fl = {.ready = true, .tap = -100, .loc = -100, .rate = 48000};
static uint32_t mute_at, fire_at;
static int delay_at_unmute = -1;        /* retard du poste au moment où le programme reprend */
bool audio_out_flash_mute(bool on)
{
    CHECK(!stub_critical);
    if (on && fl.refuse_mute)
        return false;
    if (on && !fl.mute) {
        fl.mutes++;
        mute_at = now_ms;
    }
    if (!on && fl.mute)
        delay_at_unmute = out.delay;
    fl.mute = on;
    return true;
}
bool audio_out_flash_muted(void) { return fl.mute; }
/* l'enceinte qui attend sa première mesure : rien d'autre que les bips ; et le son qui la tient éveillée */
static struct { bool on, loud; int ons, offs, louds; } hold;
static uint32_t hold_on_at, hold_off_at, loud_on_at;
static bool loud_at_fire;       /* le son de recours jouait quand le dernier bip est parti */
void audio_out_tap_hold(bool on)
{
    CHECK(!stub_critical);
    if (on && !hold.on) {
        hold.ons++;
        hold_on_at = now_ms;
    }
    if (!on && hold.on) {
        hold.offs++;
        hold_off_at = now_ms;
    }
    hold.on = on;
}
void audio_out_hold_loud(bool loud)
{
    if (loud && !hold.loud) {
        hold.louds++;
        loud_on_at = now_ms;
    }
    hold.loud = loud;
}
bool audio_out_flash_fire(int16_t l, int16_t r)
{
    CHECK(!stub_critical);
    if (fl.refuse || !fl.mute)
        return false;
    fl.calls++;
    fl.l = l;
    fl.r = r;
    fire_at = now_ms;
    loud_at_fire = hold.loud;
    return true;
}
int16_t audio_out_tap_level(void) { return (int16_t)fl.tap; }
int16_t audio_out_local_level(void) { return (int16_t)fl.loc; }
uint32_t audio_out_rate(void) { return (uint32_t)fl.rate; }
void audio_out_amp_need(uint32_t ms) { (void)ms; fl.need++; }
bool audio_out_amp_ready(void) { return fl.ready; }
static uint8_t vol_floor = 1;   /* volume sous lequel l'ampli du poste est coupé */
uint8_t settings_volume_floor(const settings_t *st) { (void)st; return vol_floor; }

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

/* `ms` de la tâche de liaison */
static void run(unsigned ms, bool on, const char *addr, bool ringing)
{
    for (unsigned i = 0; i < ms / 10; i++) {
        now_ms += 10;
        duoctl_tick(on, addr, ringing, awake);
    }
    duoctl_get(&s);
}

/* attend la demande d'écoute qui suit la `base`-ième, `max` ms au plus */
static bool wait_ask(int base, unsigned max, const char *addr)
{
    for (unsigned t = 0; t < max && n_mic == base; t += 10)
        run(10, true, addr, false);
    return n_mic == base + 1;
}

/* Radio 0.20.2 : une mesure d'office qui a changé le retard de plus de 10 ms est contrôlée trente secondes plus
 * tard. Joue ce contrôle, auquel le module répond `ok`. */
#define CHECK_MS 30000u
#define REDO_EVERY 60000u       /* espacement le plus court des mesures refaites après une interruption */
static void confirm(const char *addr, const char *ok)
{
    int base = n_mic;
    CHECK(wait_ask(base, CHECK_MS + 2000, addr));
    CHECK(duoctl_event("MIC PRET 20"));
    CHECK(duoctl_event(ok));
    run(30, true, addr, false);
}

/* l'enceinte s'en va et revient ; trois secondes après, la mesure d'office est demandée */
static void again(const char *addr)
{
    run(50, false, addr, false);
    run(DUOCTL_MIC_SETTLE_MS + 100, true, addr, false);
}

int main(void)
{
    set.volume = 53;            /* comme au poste, le jour où la mesure n'a pas abouti */
    set.volume_max = 90;
    set.spk_mic = 0x80;         /* d'abord sans la mesure par les micros du module, essayée à la fin */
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

    /* ================= Mesure par les micros du module, refaite à chaque connexion (radio 0.19.0) ; depuis la
     * radio 0.20.0 : dans un silence tenu d'un bout à l'autre, bip de 20 ms, celui de l'enceinte à fond */
    {
        static const char *C = "AA:BB:CC:00:11:22";
        uint8_t a[6];
        int base;
        spkprof_addr(C, a);
        tick(false, "", false);
        set.spk_duo = DUO_BOTH;
        set.spk_mic = 0;
        /* --- Une enceinte jamais vue se relie : rien pendant trois secondes, puis l'ampli du poste et le
         * silence. L'écoute n'est demandée que lorsque l'enceinte aura fini de jouer le programme d'avant : son
         * retard, inconnu, peut aller jusqu'à 1000 ms ; le module met 450 ms au moins à dire « MIC PRET ». */
        run(2900, true, C, false);
        CHECK(n_mic == 0 && s.mic == DUOCTL_MIC_NONE && !fl.mute && s.mic_auto);
        /* (radio 0.20.1 : d'ici la fin de sa mesure, elle ne reçoit rien d'autre que les bips ; le poste, lui, joue) */
        CHECK(hold.on && hold.ons == 1 && !hold.loud);
        fl.ready = false;
        run(200, true, C, false);
        CHECK(n_mic == 0 && fl.need == 1 && fl.mute && fl.mutes == 1 && s.mic == DUOCTL_MIC_RUNNING && s.mic_try == 1 && !s.mic_asked);
        fl.ready = true;
        run(400, true, C, false);
        CHECK(n_mic == 0 && fl.mute);
        run(300, true, C, false);
        CHECK(n_mic == 1 && !strcmp(mic_msg, "MIC ECOUTE 1410 100 1000 20") && fl.calls == 0);
        CHECK(ask_at - mute_at >= 700 && ask_at - mute_at <= 720);
        /* le module enregistre : le bip part, celui du poste à son niveau d'origine, celui de l'enceinte à fond */
        run(450, true, C, false);
        CHECK(duoctl_event("MIC PRET 20"));
        CHECK(fl.calls == 1 && fl.l == DUOCTL_MIC_LOCAL && fl.r == 0 && fire_at - mute_at >= 1150);
        run(500, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_RUNNING && s.delay_ms == 300 && fl.mute);    /* (300 : le retard général, réglé plus haut) */
        /* sa mesure : appliquée à la milliseconde pendant que tout se tait encore, puis le programme reprend */
        CHECK(hold.on && !loud_at_fire);
        CHECK(duoctl_event("MIC OK 3412 -280 -450 820 700 -700"));
        CHECK(!fl.mute && delay_at_unmute == 341 && out.delay == 341);
        CHECK(!hold.on && hold.offs == 1 && hold_off_at == now_ms);        /* le son lui revient avec le programme */
        run(30, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_OK && s.mic_ms == 341 && s.delay_ms == 341 && out.delay == 341 && fl.mutes == 1);
        /* gardés : le retard par pas de 5 ms, la marque « déjà mesurée par les micros » (le bip de l'enceinte
         * repart à fond à chaque fois), sans la dire « mesurée au téléphone » ; le bip du poste, entendu 2 dB
         * trop fort, baissé de 1 dB (-31 dB : 62 pas) */
        CHECK(set.spk_mic == 62);
        /* Radio 0.20.2 : cette mesure a changé le retard de 41 ms. Le profil ne le garde pas encore (il garde
         * déjà le niveau du bip) : trente secondes plus tard, programme revenu, un contrôle, écoute courte autour
         * d'elle, sans que l'enceinte se taise d'ici là. */
        now_ms += 3000;
        duoctl_poll();
        {
            const spkprof_t *p = spkprof_find(a, false);
            CHECK(p && duo_delay_ms(p->delay) == 300 && SPKPROF_BIP(p) == 1);
        }
        run(CHECK_MS - 3500, true, C, false);
        CHECK(n_mic == 1 && s.mic == DUOCTL_MIC_OK && !fl.mute && !hold.on);
        CHECK(wait_ask(1, 1500, C) && !strcmp(mic_msg, "MIC ECOUTE 931 221 521 20") && fl.mute && fl.mutes == 2 && !hold.on);
        CHECK(duoctl_event("MIC PRET 20"));
        CHECK(duoctl_event("MIC OK 3440 -300 -450 820 700 -700"));
        run(30, true, C, false);
        /* d'accord à 3 ms près : c'est lui qui sert, et que le profil garde ; rien de plus pour cette connexion */
        CHECK(s.mic == DUOCTL_MIC_OK && s.delay_ms == 344 && out.delay == 344 && !fl.mute && fl.mutes == 2);
        now_ms += 3000;
        duoctl_poll();
        {
            const spkprof_t *p = spkprof_find(a, false);
            CHECK(p && duo_delay_ms(p->delay) == 345 && SPKPROF_BIP(p) == 1 && !SPKPROF_MEASURED(p) && p->vol_local == DUOCTL_LOCAL_DEFAULT);
        }
        run(60000, true, C, false);
        CHECK(n_mic == 2 && s.mic == DUOCTL_MIC_OK && fl.mutes == 2);
        /* (la suite du banc part d'un profil à 340 ms) */
        duoctl_set_delay(340);
        now_ms += 3000;
        duoctl_poll();
        n_mic = 1, fl.mutes = 1, fl.calls = 1;

        /* --- Elle se relie : écoute courte, autour du retard gardé (340 ms : de 220 à 520). Le silence avant
         * la demande est plus court : 520 ms de retard au plus, 150 de marge, moins les 450 du module. */
        again(C);
        CHECK(fl.mute && fl.mutes == 2 && n_mic == 1);
        run(200, true, C, false);
        CHECK(n_mic == 2 && !strcmp(mic_msg, "MIC ECOUTE 930 220 520 20") && s.delay_ms == 340);
        CHECK(ask_at - mute_at >= 220 && ask_at - mute_at <= 240);
        CHECK(duoctl_event("MIC PRET 20"));
        CHECK(fl.calls == 2 && fl.l == -310 && fl.r == 0);
        /* pas entendue là : second essai dans le même silence, écoute longue ; son bip ne peut pas être plus fort.
         * Elle dormait peut-être, malgré le son qu'on n'entend pas : celui qui s'entend la tient éveillée dès
         * maintenant, jusqu'à la fin de cette mesure. */
        CHECK(!loud_at_fire && !hold.loud);
        CHECK(duoctl_event("MIC ERR ENCEINTE -300 800 150 0"));
        CHECK(hold.loud && hold.louds == 1 && loud_on_at == now_ms && hold.on);
        run(30, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_RUNNING && n_mic == 2 && fl.mute && fl.mutes == 2);
        run(900, true, C, false);
        CHECK(n_mic == 3 && !strcmp(mic_msg, "MIC ECOUTE 1410 100 1000 20") && s.mic_try == 2 && fl.mute && fl.mutes == 2);
        CHECK(duoctl_event("MIC PRET 20"));
        CHECK(fl.calls == 3 && fl.r == 0 && loud_at_fire && fire_at - loud_on_at >= 300);
        CHECK(duoctl_event("MIC OK 6100 -300 -400 800 600 -700"));
        CHECK(!fl.mute && delay_at_unmute == 610 && !hold.loud && !hold.on);
        run(30, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_OK && s.delay_ms == 610 && out.delay == 610);
        /* (270 ms de plus que le retard gardé : contrôlé trente secondes plus tard, puis gardé) */
        confirm(C, "MIC OK 6100 -300 -400 800 600 -700");
        CHECK(s.delay_ms == 610 && !fl.mute);
        n_mic = 3, fl.mutes = 2, fl.calls = 3;

        /* --- Deux essais manqués : on en reste là, le retard gardé ne bouge pas, le programme reprend, plus rien
         * n'est demandé */
        again(C);
        run(500, true, C, false);
        CHECK(n_mic == 4);
        duoctl_event("MIC PRET 20");
        duoctl_event("MIC ERR ENCEINTE -300 800 150 0");
        run(900, true, C, false);
        CHECK(n_mic == 5 && fl.mute);
        duoctl_event("MIC PRET 20");
        CHECK(loud_at_fire && hold.on);
        duoctl_event("MIC ERR ENCEINTE -300 800 150 0");
        CHECK(!hold.on && !hold.loud);          /* manquée : elle joue quand même, avec le retard gardé */
        run(30, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_FAILED && s.mic_why == DUOCTL_WHY_REMOTE && s.delay_ms == 610 && !fl.mute);
        run(10000, true, C, false);
        CHECK(n_mic == 5);

        /* --- Écoute à bas volume (programme à -40 dB vers l'enceinte) : son bip part quand même à fond */
        fl.tap = -400;
        again(C);
        run(500, true, C, false);
        duoctl_event("MIC PRET 20");
        CHECK(n_mic == 6 && fl.r == 0);
        duoctl_event("MIC OK 6100 -300 -400 800 600 -700 0");
        run(30, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_OK);
        fl.tap = -100;

        /* --- Bip du poste pas entendu : il est monté de 6 dB. Trop fort pour les micros : le retard trouvé sert
         * quand même, et il est baissé de 12 dB pour la fois suivante. */
        again(C);
        run(500, true, C, false);
        duoctl_event("MIC PRET 20");
        CHECK(n_mic == 7 && fl.l == -310);
        duoctl_event("MIC ERR POSTE -900 120 0 0");
        run(900, true, C, false);
        duoctl_event("MIC PRET 20");
        CHECK(n_mic == 8 && fl.l == -250);
        duoctl_event("MIC OK 6080 -10 -400 900 800 -700 1");
        run(30, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_OK && s.delay_ms == 608);
        again(C);
        run(500, true, C, false);
        duoctl_event("MIC PRET 20");
        CHECK(n_mic == 9 && fl.l == -370);
        duoctl_event("MIC OK 6100 -300 -400 800 600 -700 0");
        run(30, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_OK);

        /* --- Les micros ne donnent rien : un bip plus fort n'y ferait rien, il ne bouge pas */
        again(C);
        run(500, true, C, false);
        duoctl_event("MIC PRET 20");
        int lvl = fl.l;
        duoctl_event("MIC ERR MUET -1200 0 0 0");
        run(900, true, C, false);
        duoctl_event("MIC PRET 20");
        CHECK(fl.l == lvl);
        duoctl_event("MIC OK 6100 -300 -400 800 600 -700 0");
        run(30, true, C, false);

        /* --- Écoute à bas volume au poste : son bip ne dépasse pas de plus de 6 dB le gain du programme, et
         * pas entendu, il n'est pas monté pour autant */
        fl.loc = -450;
        again(C);
        run(500, true, C, false);
        duoctl_event("MIC PRET 20");
        CHECK(fl.l == -390);
        duoctl_event("MIC ERR POSTE -900 120 0 0");
        run(900, true, C, false);
        duoctl_event("MIC PRET 20");
        CHECK(fl.l == -390);
        duoctl_event("MIC OK 6100 -350 -400 800 600 -700 0");
        run(30, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_OK);
        fl.loc = -100;

        /* --- Bip de l'enceinte trop fort pour les micros, pas reconnu : baissé de 12 dB pour l'essai suivant, et
         * c'est dit si cela dure. À la connexion suivante il repart à fond. */
        again(C);
        run(500, true, C, false);
        duoctl_event("MIC PRET 20");
        CHECK(fl.r == 0);
        duoctl_event("MIC ERR ENCEINTE -300 800 0 2");
        run(900, true, C, false);
        duoctl_event("MIC PRET 20");
        CHECK(fl.r == -120);
        duoctl_event("MIC ERR ENCEINTE -300 800 0 2");
        run(30, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_FAILED && s.mic_why == DUOCTL_WHY_LOUD && !fl.mute);
        again(C);
        run(500, true, C, false);
        duoctl_event("MIC PRET 20");
        CHECK(fl.r == 0);
        /* trop fort mais reconnu : le retard sert, et le bip est baissé si une autre mesure suit */
        duoctl_event("MIC OK 6100 -300 -30 800 600 -700 2");
        run(30, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_OK);

        /* --- Du son perdu par le module pendant l'écoute : un autre essai */
        again(C);
        run(500, true, C, false);
        base = n_mic;
        duoctl_event("MIC PRET 20");
        duoctl_event("MIC ERR TROU 0 0 0 0");
        run(900, true, C, false);
        CHECK(n_mic == base + 1 && s.mic == DUOCTL_MIC_RUNNING && s.mic_try == 2);
        duoctl_event("MIC PRET 20");
        duoctl_event("MIC OK 6100 -300 -400 800 600 -700 0");
        run(30, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_OK);

        /* --- Demandée à l'écran : écoute longue ; la première mesure sert déjà, la seconde, autour d'elle, doit
         * tomber d'accord ; le retard gardé est leur moyenne. Un seul silence pour les deux. */
        base = n_mic;
        int mutes = fl.mutes;
        CHECK(duoctl_mic_start() == DUOCTL_WHY_NONE);
        run(800, true, C, false);
        CHECK(n_mic == base + 1 && !strcmp(mic_msg, "MIC ECOUTE 1410 100 1000 20") && s.mic == DUOCTL_MIC_RUNNING && s.mic_asked);
        duoctl_event("MIC PRET 20");
        duoctl_event("MIC OK 3400 -300 -400 800 700 -700");
        CHECK(fl.mute && out.delay == 340);
        run(30, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_RUNNING && s.delay_ms == 340 && out.delay == 340);
        run(400, true, C, false);
        CHECK(n_mic == base + 2 && !strcmp(mic_msg, "MIC ECOUTE 930 220 520 20") && s.mic_try == 2);
        duoctl_event("MIC PRET 20");
        duoctl_event("MIC OK 3425 -300 -400 800 700 -700");
        run(30, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_OK && s.mic_ms == 342 && s.delay_ms == 342 && !s.mic_asked && !fl.mute && fl.mutes == mutes + 1);
        CHECK(strcmp(mic_msg, "MIC ANNULE") != 0);     /* il a répondu : rien à lui annuler */
        /* jamais d'accord : cinq essais dans le même silence, puis c'est dit */
        base = n_mic;
        mutes = fl.mutes;
        CHECK(duoctl_mic_start() == DUOCTL_WHY_NONE);
        for (int k = 0; k < DUOCTL_MIC_TRIES_ASKED; k++) {
            char m[48];
            run(k ? 400 : 800, true, C, false);
            CHECK(n_mic == base + k + 1 && s.mic == DUOCTL_MIC_RUNNING && fl.mute);
            duoctl_event("MIC PRET 20");
            snprintf(m, sizeof m, "MIC OK %d -300 -400 800 700 -700", 3000 + 300 * k);
            duoctl_event(m);
        }
        run(30, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_FAILED && s.mic_why == DUOCTL_WHY_UNSTABLE && n_mic == base + DUOCTL_MIC_TRIES_ASKED);
        CHECK(s.delay_ms == 342 && out.delay == 342 && !fl.mute && fl.mutes == mutes + 1);    /* aucune n'a été confirmée : le retard d'avant revient */

        /* --- Enceinte reliée pendant que la station s'accroche : le fondu d'allumage tient le volume à zéro, le
         * bip du poste serait muet. La mesure attend le son, et vient trois secondes après son retour. */
        fl.tap = fl.loc = -900;
        CHECK(duoctl_mic_start() == DUOCTL_WHY_SOUND);
        again(C);
        base = n_mic;
        mutes = fl.mutes;
        run(8000, true, C, false);
        CHECK(n_mic == base && s.mic == DUOCTL_MIC_NONE && fl.mutes == mutes);
        fl.tap = fl.loc = -100;
        run(2900, true, C, false);
        CHECK(n_mic == base && fl.mutes == mutes);
        run(800, true, C, false);
        CHECK(n_mic == base + 1);
        duoctl_event("MIC PRET 20");
        CHECK(fl.l > -840 && fl.r == 0);
        duoctl_event("MIC OK 3420 -300 -400 800 700 -700 0");
        run(30, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_OK);
        /* le son coupé pendant la mesure (pause, sourdine) : elle s'arrête, le programme revient */
        CHECK(duoctl_mic_start() == DUOCTL_WHY_NONE);
        run(800, true, C, false);
        duoctl_event("MIC PRET 20");
        CHECK(fl.mute);
        fl.loc = -900;
        run(30, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_FAILED && s.mic_why == DUOCTL_WHY_SOUND && !fl.mute);
        fl.loc = -100;

        /* --- Module à court de mémoire interne : il refuse, c'est dit tel quel, sans insister */
        again(C);
        run(500, true, C, false);
        base = n_mic;
        duoctl_event("MIC ERR MEMOIRE 0 0 0 0");
        run(3000, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_FAILED && s.mic_why == DUOCTL_WHY_BUSY && n_mic == base && !fl.mute);
        again(C);
        run(500, true, C, false);
        duoctl_event("MIC PRET 20");
        duoctl_event("MIC OK 3420 -300 -400 800 700 -700 0");
        run(30, true, C, false);

        /* --- Station qui n'est pas à 48 kHz : la mesure attend, et vient quand on en change */
        fl.rate = 32000;
        CHECK(duoctl_mic_start() == DUOCTL_WHY_SOUND);
        again(C);
        base = n_mic;
        run(5000, true, C, false);
        CHECK(n_mic == base && s.mic == DUOCTL_MIC_NONE && !fl.mute);
        fl.rate = 48000;
        run(DUOCTL_MIC_SETTLE_MS + 600, true, C, false);
        CHECK(n_mic == base + 1);
        duoctl_event("MIC PRET 20");
        duoctl_event("MIC OK 3420 -300 -400 800 700 -700 0");
        run(30, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_OK && s.delay_ms == 342);

        /* --- Refusée à l'écran quand le poste ne peut pas, avec la raison */
        awake = false;
        tick(true, C, false);
        CHECK(duoctl_mic_start() == DUOCTL_WHY_STANDBY);
        awake = true;
        tick(true, C, true);
        CHECK(duoctl_mic_start() == DUOCTL_WHY_RINGING);
        tick(true, C, false);
        set.volume = 0;
        CHECK(duoctl_mic_start() == DUOCTL_WHY_SOUND);
        set.volume = 53;
        set.spk_duo = DUO_OFF;
        CHECK(duoctl_mic_start() == DUOCTL_WHY_SOUND);
        set.spk_duo = DUO_BOTH;
        tick(false, C, false);
        CHECK(duoctl_mic_start() == DUOCTL_WHY_SPEAKER);
        run(4000, true, C, false);      /* (la mesure d'office de cette connexion) */
        duoctl_event("MIC PRET 20");
        duoctl_event("MIC OK 3400 -300 -400 800 700 -700");
        run(30, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_OK);

        /* --- Abandon à l'écran pendant le bip : le programme reprend aussitôt */
        CHECK(duoctl_mic_start() == DUOCTL_WHY_NONE);
        run(800, true, C, false);
        duoctl_event("MIC PRET 20");
        base = n_mic;
        duoctl_mic_cancel();
        run(30, true, C, false);
        CHECK(!fl.mute && s.mic == DUOCTL_MIC_NONE);
        /* le module, qui écoute encore, est prévenu : il n'en tirera rien */
        CHECK(n_mic == base + 1 && !strcmp(mic_msg, "MIC ANNULE"));
        /* la réponse du module, arrivée après : sans effet */
        duoctl_event("MIC OK 9000 -300 -400 800 700 -700");
        run(30, true, C, false);
        CHECK(s.delay_ms == 340 && s.mic == DUOCTL_MIC_NONE);
        /* abandon pendant le silence, avant même la demande d'écoute : rien à annuler chez le module */
        CHECK(duoctl_mic_start() == DUOCTL_WHY_NONE);
        run(100, true, C, false);
        base = n_mic;
        CHECK(fl.mute);
        duoctl_mic_cancel();
        run(30, true, C, false);
        CHECK(!fl.mute && s.mic == DUOCTL_MIC_NONE && n_mic == base);
        /* l'enceinte s'en va pendant le bip */
        CHECK(duoctl_mic_start() == DUOCTL_WHY_NONE);
        run(800, true, C, false);
        duoctl_event("MIC PRET 20");
        run(30, false, C, false);
        CHECK(!fl.mute && s.mic == DUOCTL_MIC_NONE);
        /* Un réveil sonne pendant le bip d'une mesure d'office : il passe devant, le silence est levé. Ce n'est pas
         * l'enceinte qui a manqué : la mesure reste à faire, et repart trois secondes après la fin de la sonnerie. */
        again(C);
        run(500, true, C, false);
        duoctl_event("MIC PRET 20");
        base = n_mic;
        mutes = fl.mutes;
        run(30, true, C, true);
        CHECK(!fl.mute && s.mic == DUOCTL_MIC_NONE && !strcmp(mic_msg, "MIC ANNULE"));
        run(5000, true, C, true);
        CHECK(!fl.mute && fl.mutes == mutes);
        run(2900, true, C, false);
        CHECK(fl.mutes == mutes);
        run(300, true, C, false);
        CHECK(fl.mute && fl.mutes == mutes + 1 && s.mic == DUOCTL_MIC_RUNNING);
        /* de même pour une pause pendant le silence (on touche volontiers l'écran à ce moment-là) ; à la
         * troisième coupure on n'insiste plus, et c'est dit */
        fl.loc = -900;
        run(30, true, C, false);
        CHECK(!fl.mute && s.mic == DUOCTL_MIC_NONE);
        fl.loc = -100;
        run(DUOCTL_MIC_SETTLE_MS + 200, true, C, false);
        CHECK(fl.mute && fl.mutes == mutes + 2);
        fl.loc = -900;
        run(30, true, C, false);
        CHECK(!fl.mute && s.mic == DUOCTL_MIC_FAILED && s.mic_why == DUOCTL_WHY_SOUND);
        fl.loc = -100;
        run(10000, true, C, false);
        CHECK(fl.mutes == mutes + 2);
        /* reprise menée à son terme : la mesure vaut, et les mesures refaites à la demande du module restent
         * permises (le compte des reprises est reparti aussi) */
        again(C);
        run(500, true, C, false);
        duoctl_event("MIC PRET 20");
        run(30, true, C, true);
        CHECK(s.mic == DUOCTL_MIC_NONE);
        run(DUOCTL_MIC_SETTLE_MS + 600, true, C, false);
        duoctl_event("MIC PRET 20");
        duoctl_event("MIC OK 3400 -300 -400 800 700 -700");
        run(30, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_OK && !fl.mute);
        base = n_mic;
        duoctl_event("MIC REFAIRE 300");
        run(REDO_EVERY + 1000, true, C, false);
        CHECK(n_mic == base + 1);
        duoctl_event("MIC PRET 20");
        duoctl_event("MIC OK 3400 -300 -400 800 700 -700");
        run(30, true, C, false);
        /* demandée à l'écran, elle : coupée par un réveil, c'est dit tout de suite */
        CHECK(duoctl_mic_start() == DUOCTL_WHY_NONE);
        run(800, true, C, false);
        duoctl_event("MIC PRET 20");
        run(30, true, C, true);
        CHECK(!fl.mute && s.mic == DUOCTL_MIC_FAILED && s.mic_why == DUOCTL_WHY_RINGING);
        run(30, true, C, false);

        /* --- La sortie audio refuse le silence (station qui n'est plus à 48 kHz), ou le bip */
        fl.refuse_mute = true;
        again(C);
        run(30, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_FAILED && s.mic_why == DUOCTL_WHY_SOUND && !fl.mute);
        fl.refuse_mute = false;
        again(C);
        run(500, true, C, false);
        fl.refuse = true;
        duoctl_event("MIC PRET 20");
        run(30, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_FAILED && s.mic_why == DUOCTL_WHY_SOUND && !fl.mute && !strcmp(mic_msg, "MIC ANNULE"));
        fl.refuse = false;

        /* --- Module qui ne dit rien ; module qui ne rend pas sa mesure ; module qui n'a pas de codec */
        again(C);
        run(500, true, C, false);
        base = n_mic;
        run(2100, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_FAILED && s.mic_why == DUOCTL_WHY_MODULE && n_mic == base + 1 && !strcmp(mic_msg, "MIC ANNULE") && !fl.mute);
        again(C);
        run(500, true, C, false);
        duoctl_event("MIC PRET 20");
        run(930 + 4100, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_FAILED && s.mic_why == DUOCTL_WHY_MODULE && !fl.mute && !strcmp(mic_msg, "MIC ANNULE"));
        again(C);
        run(500, true, C, false);
        base = n_mic;
        duoctl_event("MIC ERR CODEC 0 0 0 0");
        run(3000, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_FAILED && s.mic_why == DUOCTL_WHY_CODEC && n_mic == base && !fl.mute);

        /* --- Module 0.18 : il connaît la demande mais cherche un bip de 80 ms, et dit « MIC PRET » sans durée.
         * Le bip ne part pas, il est prévenu, et on ne lui redemande rien jusqu'à ce que la liaison reparte. */
        again(C);
        run(500, true, C, false);
        base = fl.calls;
        duoctl_event("MIC PRET");
        run(30, true, C, false);
        CHECK(fl.calls == base && s.mic == DUOCTL_MIC_FAILED && s.mic_why == DUOCTL_WHY_MODULE && !fl.mute && !strcmp(mic_msg, "MIC ANNULE"));
        again(C);
        run(1000, true, C, false);
        CHECK(!fl.mute && duoctl_mic_start() == DUOCTL_WHY_MODULE);
        duoctl_link(true);

        /* --- Module d'avant la version 0.18.0 : il ne connaît pas la demande ; on ne la lui refait pas, jusqu'à
         * ce que la liaison reparte (il a pu être mis à jour) */
        again(C);
        run(500, true, C, false);
        base = n_mic;
        CHECK(!duoctl_event("ERR commande inconnue"));
        run(30, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_FAILED && s.mic_why == DUOCTL_WHY_MODULE && !fl.mute);
        again(C);
        run(1000, true, C, false);
        CHECK(n_mic == base && duoctl_mic_start() == DUOCTL_WHY_MODULE);
        duoctl_link(true);
        again(C);
        run(500, true, C, false);
        CHECK(n_mic == base + 1);
        duoctl_event("MIC PRET 20");
        duoctl_event("MIC OK 3400 -300 -400 800 700 -700");
        run(30, true, C, false);

        /* --- Poste en veille quand elle se relie, ou volume à zéro : la mesure attend, puis vient 3 s après */
        awake = false;
        again(C);
        base = n_mic;
        run(5000, true, C, false);
        CHECK(n_mic == base && s.mic == DUOCTL_MIC_NONE && !fl.mute);
        awake = true;
        run(2900, true, C, false);
        CHECK(n_mic == base && !fl.mute);
        run(600, true, C, false);
        CHECK(n_mic == base + 1);
        duoctl_event("MIC PRET 20");
        duoctl_event("MIC OK 3400 -300 -400 800 700 -700");
        run(30, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_OK);

        /* --- Le module signale que le son vers l'enceinte a été interrompu (liaison bloquée, téléphone qui se
         * relie) : son retard a pu changer. Mesure refaite, écoute longue, cinq secondes après la dernière
         * interruption, et pas avant une minute après la mesure précédente (deux minutes jusqu'à la radio
         * 0.20.1 : l'enceinte restait décalée tout ce temps). */
        base = n_mic;
        mutes = fl.mutes;
        CHECK(duoctl_event("MIC REFAIRE 320"));
        run(6000, true, C, false);
        CHECK(n_mic == base && fl.mutes == mutes && s.mic == DUOCTL_MIC_OK);        /* trop tôt après la mesure d'avant */
        run(REDO_EVERY - 6500, true, C, false);
        CHECK(n_mic == base && fl.mutes == mutes);
        run(2000, true, C, false);
        CHECK(n_mic == base + 1 && fl.mutes == mutes + 1 && !strcmp(mic_msg, "MIC ECOUTE 1410 100 1000 20"));
        duoctl_event("MIC PRET 20");
        duoctl_event("MIC OK 2810 -300 -400 800 700 -700");
        run(30, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_OK && s.delay_ms == 281 && out.delay == 281 && !fl.mute);
        /* (59 ms de moins : contrôlée trente secondes plus tard, sans attendre l'espacement des mesures refaites) */
        confirm(C, "MIC OK 2810 -300 -400 800 700 -700");
        CHECK(s.delay_ms == 281 && !fl.mute && fl.mutes == mutes + 2);
        /* une série d'interruptions : une seule mesure, cinq secondes après la dernière. La mesure refaite
         * d'avant a servi (59 ms de changés, gardés au contrôle) : l'espacement est resté d'une minute, et
         * celle-ci n'attend pas deux minutes. */
        run(REDO_EVERY, true, C, false);
        base = n_mic;
        mutes = fl.mutes;
        for (int k = 0; k < 4; k++) {
            duoctl_event("MIC REFAIRE 200");
            run(3000, true, C, false);
            CHECK(fl.mutes == mutes);
        }
        run(1500, true, C, false);
        CHECK(fl.mutes == mutes);              /* une demi-seconde avant l'échéance */
        run(700, true, C, false);
        CHECK(fl.mutes == mutes + 1);
        run(800, true, C, false);
        duoctl_event("MIC PRET 20");
        /* interruption pendant la mesure : elle ne vaut peut-être plus, une autre suivra. Celle-ci retrouve le
         * retard où il était, à 1 ms près : refaite pour rien, la suivante attend deux minutes. */
        duoctl_event("MIC REFAIRE 150");
        duoctl_event("MIC OK 2800 -300 -400 800 700 -700");
        run(30, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_OK && n_mic == base + 1);
        run(2 * REDO_EVERY - 3000, true, C, false);
        CHECK(n_mic == base + 1);
        run(4000, true, C, false);
        CHECK(n_mic == base + 2);
        duoctl_event("MIC PRET 20");
        duoctl_event("MIC OK 2800 -300 -400 800 700 -700");
        run(30, true, C, false);
        /* l'enceinte s'en va : la demande du module tombe avec elle, et l'espacement revient à une minute */
        run(120000, true, C, false);
        duoctl_event("MIC REFAIRE 300");
        run(50, false, C, false);
        base = n_mic;
        run(DUOCTL_MIC_SETTLE_MS + 700, true, C, false);       /* (la mesure d'office de cette connexion, sans attendre) */
        CHECK(n_mic == base + 1);
        duoctl_event("MIC PRET 20");
        duoctl_event("MIC OK 2800 -300 -400 800 700 -700");
        run(30, true, C, false);
        run(REDO_EVERY + 1000, true, C, false);
        base = n_mic;
        duoctl_event("MIC REFAIRE 300");
        run(6000, true, C, false);
        CHECK(n_mic == base + 1);
        /* Cette mesure refaite manque (enceinte emportée dans une autre pièce : son bip n'arrive plus aux
         * micros). Elle avait été entendue depuis sa connexion : la mesure est refaite deux minutes après, puis
         * quatre (radio 0.20.3 ; jusque-là une seule mesure manquée arrêtait tout). À la troisième manquée de
         * suite, on n'insiste plus : les interruptions suivantes ne font plus taire le poste, jusqu'à la
         * prochaine connexion de l'enceinte, ou un réglage réussi à l'écran. */
#define MISSED() \
    do { \
        duoctl_event("MIC PRET 20"); \
        duoctl_event("MIC ERR ENCEINTE -300 800 150 0"); \
        run(900, true, C, false); \
        duoctl_event("MIC PRET 20"); \
        duoctl_event("MIC ERR ENCEINTE -300 800 150 0"); \
        run(30, true, C, false); \
    } while (0)
        MISSED();
        CHECK(s.mic == DUOCTL_MIC_FAILED && s.mic_why == DUOCTL_WHY_REMOTE && !fl.mute);
        base = n_mic;
        run(2 * REDO_EVERY - 2000, true, C, false);
        CHECK(n_mic == base);                  /* pas avant deux minutes */
        CHECK(wait_ask(base, 4000, C));
        MISSED();
        CHECK(s.mic == DUOCTL_MIC_FAILED && !fl.mute);
        base = n_mic;
        run(4 * REDO_EVERY - 2000, true, C, false);
        CHECK(n_mic == base);                  /* puis quatre */
        CHECK(wait_ask(base, 4000, C));
        MISSED();
        CHECK(s.mic == DUOCTL_MIC_FAILED && !fl.mute);
#undef MISSED
        base = n_mic;
        mutes = fl.mutes;
        for (int k = 0; k < 20; k++) {
            duoctl_event("MIC REFAIRE 300");
            run(180000, true, C, false);
        }
        CHECK(n_mic == base && fl.mutes == mutes);
        CHECK(duoctl_mic_start() == DUOCTL_WHY_NONE);          /* à l'écran : tout de suite, et réussi */
        run(800, true, C, false);
        CHECK(n_mic == base + 1);
        duoctl_event("MIC PRET 20");
        duoctl_event("MIC OK 2800 -300 -400 800 700 -700");
        run(400, true, C, false);
        duoctl_event("MIC PRET 20");
        duoctl_event("MIC OK 2810 -300 -400 800 700 -700");
        run(30, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_OK);
        base = n_mic;
        duoctl_event("MIC REFAIRE 300");
        run(REDO_EVERY - 1000, true, C, false);
        CHECK(n_mic == base);
        run(2500, true, C, false);
        CHECK(n_mic == base + 1);              /* les mesures d'office ont repris, une minute après */
        duoctl_event("MIC PRET 20");
        duoctl_event("MIC OK 2800 -300 -400 800 700 -700");
        run(30, true, C, false);
        /* la mesure d'office de la connexion manque : pas de mesure refaite non plus */
        again(C);
        run(500, true, C, false);
        duoctl_event("MIC PRET 20");
        duoctl_event("MIC ERR ENCEINTE -300 800 150 0");
        run(900, true, C, false);
        duoctl_event("MIC PRET 20");
        duoctl_event("MIC ERR ENCEINTE -300 800 150 0");
        run(30, true, C, false);
        base = n_mic;
        duoctl_event("MIC REFAIRE 300");
        run(300000, true, C, false);
        CHECK(n_mic == base && s.mic == DUOCTL_MIC_FAILED);

        /* --- Le silence levé par la sortie audio elle-même entre deux essais (trente secondes passées, fréquence
         * du son changée un instant) : il est redemandé, et l'attente avant la demande d'écoute repart */
        again(C);
        run(500, true, C, false);
        duoctl_event("MIC PRET 20");
        duoctl_event("MIC ERR ENCEINTE -300 800 150 0");
        mutes = fl.mutes;
        base = n_mic;
        fl.mute = false;
        run(500, true, C, false);
        CHECK(fl.mute && fl.mutes == mutes + 1 && n_mic == base);
        run(600, true, C, false);
        CHECK(n_mic == base + 1 && ask_at - mute_at >= 700);
        duoctl_event("MIC PRET 20");
        CHECK(fl.calls > 0 && fl.r == 0);
        duoctl_event("MIC OK 2800 -300 -400 800 700 -700");
        run(30, true, C, false);
        CHECK(s.mic == DUOCTL_MIC_OK && !fl.mute);

        /* --- Réglage « à chaque connexion » retiré : plus rien d'office, ni à la demande du module ; le niveau
         * gardé reste, l'écran peut encore */
        uint8_t kept_level = set.spk_mic & 0x7F;
        duoctl_mic_auto(false);
        CHECK(set.spk_mic == (0x80 | kept_level));
        again(C);
        base = n_mic;
        run(5000, true, C, false);
        CHECK(n_mic == base && !s.mic_auto);
        duoctl_event("MIC REFAIRE 300");
        run(130000, true, C, false);
        CHECK(n_mic == base && !fl.mute);
        CHECK(duoctl_mic_start() == DUOCTL_WHY_NONE);
        run(800, true, C, false);
        CHECK(n_mic == base + 1);
        duoctl_mic_cancel();
        run(30, true, C, false);
        CHECK(!fl.mute);
        duoctl_mic_auto(true);
        CHECK(set.spk_mic == kept_level);
    }

    /* ================= Radio 0.20.1 : l'enceinte qui vient de se relier ne reçoit rien d'autre que les bips tant
     * que son retard n'est pas mesuré (audio_out_tap_hold). Demande du 28/12/2026. */
    {
        static const char *C = "AA:BB:CC:00:11:22";
        int base, ons, offs;
        uint32_t t0;
#define GONE() run(50, false, C, false)
#define DONE(reply) \
    do { \
        duoctl_event("MIC PRET 20"); \
        duoctl_event(reply); \
    } while (0)
        fl.tap = fl.loc = -100;
        fl.rate = 48000;
        fl.ready = true;
        fl.refuse = fl.refuse_mute = false;
        awake = true;
        vol_floor = 1;
        set.volume = 53;
        set.spk_duo = DUO_BOTH;
        set.spk_mic &= 0x7F;
        duoctl_link(false);
        duoctl_link(true);
        GONE();
        CHECK(!hold.on && !hold.loud && !fl.mute);

        /* --- Elle se relie : muette dès le premier tour, et le poste joue. Trois secondes, le silence, le bip ;
         * le son lui revient à l'instant où le programme reprend, le retard déjà corrigé. Une fois par connexion. */
        ons = hold.ons, offs = hold.offs, base = n_mic;
        t0 = now_ms;
        tick(true, C, false);
        CHECK(hold.on && hold.ons == ons + 1 && hold_on_at - t0 <= 10 && !fl.mute);
        run(DUOCTL_MIC_SETTLE_MS - 100, true, C, false);
        CHECK(hold.on && !fl.mute && n_mic == base);
        run(200, true, C, false);
        CHECK(hold.on && fl.mute);
        CHECK(wait_ask(base, 1500, C) && hold.on);
        duoctl_event("MIC PRET 20");
        CHECK(hold.on && !loud_at_fire && !hold.loud);
        duoctl_event("MIC OK 2950 -300 -400 800 700 -700");
        CHECK(!hold.on && !fl.mute && hold.offs == offs + 1 && hold_off_at == now_ms && delay_at_unmute == 295);
        run(10000, true, C, false);
        CHECK(!hold.on && hold.ons == ons + 1 && n_mic == base + 1 && s.mic == DUOCTL_MIC_OK);

        /* --- Mesure demandée ensuite à l'écran, ou refaite après une interruption : elle jouait déjà, elle ne se
         * tait que le temps du silence de la mesure, comme le poste */
        CHECK(duoctl_mic_start() == DUOCTL_WHY_NONE);
        run(300, true, C, false);       /* (demandée à l'écran, poste déjà en train de jouer : elle part aussitôt) */
        CHECK(fl.mute && !hold.on);
        duoctl_mic_cancel();
        run(30, true, C, false);
        CHECK(!fl.mute && !hold.on && hold.ons == ons + 1);
        base = n_mic;
        duoctl_event("MIC REFAIRE 300");
        run(REDO_EVERY - 5000, true, C, false);
        CHECK(!hold.on && !fl.mute && n_mic == base);
        CHECK(wait_ask(base, 8000, C) && !hold.on && fl.mute);
        DONE("MIC OK 2900 -300 -400 800 700 -700");
        CHECK(!fl.mute && hold.ons == ons + 1 && !hold.on);

        /* --- « Le poste se tait » : elle joue seule, il n'y a rien à accorder, elle n'attend rien. On demande
         * ensuite « le poste joue aussi » : elle se tait jusqu'à sa mesure. */
        GONE();
        set.spk_duo = DUO_OFF;
        ons = hold.ons, base = n_mic;
        run(10000, true, C, false);
        CHECK(hold.ons == ons && !hold.on && n_mic == base);
        set.spk_duo = DUO_BOTH;
        tick(true, C, false);
        CHECK(hold.on && hold.ons == ons + 1);
        run(DUOCTL_MIC_SETTLE_MS + 100, true, C, false);
        CHECK(fl.mute && wait_ask(base, 1500, C));
        DONE("MIC OK 2900 -300 -400 800 700 -700");
        CHECK(!hold.on && !fl.mute);

        /* --- Volume à zéro, ou sous le seuil où l'ampli du poste est coupé : de même, elle joue seule */
        GONE();
        set.volume = 0;
        ons = hold.ons, base = n_mic;
        run(5000, true, C, false);
        CHECK(hold.ons == ons && n_mic == base);
        vol_floor = 20;
        set.volume = 10;
        run(5000, true, C, false);
        CHECK(hold.ons == ons && n_mic == base);
        vol_floor = 1;
        set.volume = 53;
        tick(true, C, false);
        CHECK(hold.on);
        run(DUOCTL_MIC_SETTLE_MS + 100, true, C, false);
        CHECK(wait_ask(base, 1500, C));
        DONE("MIC OK 2900 -300 -400 800 700 -700");
        CHECK(!hold.on);

        /* --- Station qui n'est pas à 48 kHz : la mesure ne peut pas se faire, elle joue, avec le retard gardé.
         * On passe à une station à 48 kHz : elle se tait jusqu'à sa mesure. */
        GONE();
        fl.rate = 44100;
        ons = hold.ons, base = n_mic;
        run(8000, true, C, false);
        CHECK(hold.ons == ons && n_mic == base);
        fl.rate = 48000;
        tick(true, C, false);
        CHECK(hold.on);
        run(DUOCTL_MIC_SETTLE_MS + 100, true, C, false);
        CHECK(wait_ask(base, 1500, C));
        DONE("MIC OK 2900 -300 -400 800 700 -700");
        CHECK(!hold.on);

        /* --- Un réveil ou un minuteur sonne : il doit s'entendre partout, elle joue. Arrêté : elle attend. */
        GONE();
        ons = hold.ons, base = n_mic;
        run(2000, true, C, true);
        CHECK(hold.ons == ons && !hold.on);
        tick(true, C, false);
        CHECK(hold.on);
        run(1000, true, C, true);
        CHECK(!hold.on);
        tick(true, C, false);
        CHECK(hold.on && n_mic == base);
        run(DUOCTL_MIC_SETTLE_MS + 100, true, C, false);
        CHECK(wait_ask(base, 1500, C));
        DONE("MIC OK 2900 -300 -400 800 700 -700");
        CHECK(!hold.on);

        /* --- Poste en veille : rien ne joue, rien à tenir ; au réveil du poste elle attend sa mesure */
        GONE();
        awake = false;
        ons = hold.ons, base = n_mic;
        run(5000, true, C, false);
        CHECK(hold.ons == ons);
        awake = true;
        tick(true, C, false);
        CHECK(hold.on);
        run(DUOCTL_MIC_SETTLE_MS + 100, true, C, false);
        CHECK(wait_ask(base, 1500, C));
        DONE("MIC OK 2900 -300 -400 800 700 -700");
        CHECK(!hold.on);

        /* --- Reliée pendant une pause (rien ne joue) : elle attend, aussi longtemps que dure la pause, le
         * garde-fou ne compte pas ce temps-là ; le son revenu, trois secondes, la mesure, et elle joue */
        GONE();
        fl.tap = fl.loc = -900;
        ons = hold.ons, offs = hold.offs, base = n_mic;
        tick(true, C, false);
        CHECK(hold.on);
        run(120000, true, C, false);
        CHECK(hold.on && hold.offs == offs && n_mic == base && !fl.mute);
        fl.tap = fl.loc = -100;
        run(DUOCTL_MIC_SETTLE_MS - 100, true, C, false);
        CHECK(hold.on && !fl.mute);
        run(200, true, C, false);
        CHECK(fl.mute && wait_ask(base, 1500, C));
        DONE("MIC OK 2900 -300 -400 800 700 -700");
        CHECK(!hold.on && hold.offs == offs + 1 && hold.ons == ons + 1);

        /* --- Mesure coupée par le poste (pause pendant le silence) : le silence est levé, elle attend toujours ;
         * le son revenu, la mesure reprend, et elle joue à la fin */
        GONE();
        ons = hold.ons, offs = hold.offs, base = n_mic;
        run(DUOCTL_MIC_SETTLE_MS + 100, true, C, false);
        CHECK(fl.mute && hold.on);
        fl.tap = fl.loc = -900;
        run(30, true, C, false);
        CHECK(!fl.mute && hold.on && hold.offs == offs);
        fl.tap = fl.loc = -100;
        run(DUOCTL_MIC_SETTLE_MS - 100, true, C, false);
        CHECK(hold.on && !fl.mute);
        run(200, true, C, false);
        base = n_mic;
        CHECK(fl.mute && wait_ask(base, 1500, C));
        DONE("MIC OK 2900 -300 -400 800 700 -700");
        CHECK(!hold.on && hold.offs == offs + 1 && hold.ons == ons + 1);

        /* --- Le module signale une interruption pendant la mesure, puis le poste la coupe (pause) : c'est
         * toujours la première mesure de la connexion, pas une mesure « refaite » à deux minutes de là. Le son
         * revenu, elle part trois secondes après, écoute longue. (Relecture du 28/12/2026 : sans cela l'enceinte
         * restait muette jusqu'au garde-fou.) */
        GONE();
        ons = hold.ons, offs = hold.offs;
        run(DUOCTL_MIC_SETTLE_MS + 300, true, C, false);
        CHECK(fl.mute && hold.on);
        duoctl_event("MIC REFAIRE 300");
        fl.tap = fl.loc = -900;
        run(2000, true, C, false);
        CHECK(!fl.mute && hold.on && hold.offs == offs);
        fl.tap = fl.loc = -100;
        t0 = now_ms;
        run(DUOCTL_MIC_SETTLE_MS - 100, true, C, false);
        CHECK(hold.on && !fl.mute);
        run(200, true, C, false);
        base = n_mic;
        CHECK(fl.mute && wait_ask(base, 1500, C) && !strcmp(mic_msg, "MIC ECOUTE 1410 100 1000 20") && now_ms - t0 < 4000);
        DONE("MIC OK 2900 -300 -400 800 700 -700");
        CHECK(!hold.on && hold.offs == offs + 1 && hold.ons == ons + 1);

        /* --- Des bips de la page de mesure pendant l'attente : ce sont des sons de mesure, elle attend toujours */
        GONE();
        ons = hold.ons, offs = hold.offs, base = n_mic;
        run(500, true, C, false);
        CHECK(hold.on && duoctl_event("SYNC BIPS 2 -125 -125") && out.bips_left == 2);
        run(2000, true, C, false);
        CHECK(hold.on && hold.offs == offs && !fl.mute);
        out.bips_left = 0;
        run(DUOCTL_MIC_SETTLE_MS + 100, true, C, false);
        CHECK(hold.on && fl.mute && wait_ask(base, 1500, C));
        DONE("MIC OK 2900 -300 -400 800 700 -700");
        CHECK(!hold.on);

        /* --- Le son vers elle est interrompu pendant l'attente (« MIC REFAIRE ») : sa première mesure n'est pas
         * renvoyée à deux minutes de la précédente ; elle attend seulement trois secondes de plus, écoute longue */
        GONE();
        ons = hold.ons, base = n_mic;
        run(1000, true, C, false);
        CHECK(hold.on);
        duoctl_event("MIC REFAIRE 250");
        run(DUOCTL_MIC_SETTLE_MS - 100, true, C, false);
        CHECK(hold.on && !fl.mute && n_mic == base);
        run(200, true, C, false);
        CHECK(fl.mute && wait_ask(base, 1500, C) && !strcmp(mic_msg, "MIC ECOUTE 1410 100 1000 20"));
        DONE("MIC OK 2900 -300 -400 800 700 -700");
        CHECK(!hold.on && hold.ons == ons + 1);

        /* --- Garde-fou : une liaison qui coupe toutes les deux secondes repousse la mesure sans fin. Le poste
         * joue depuis 45 s et elle attend encore : le son lui est rendu. La mesure se fera sans la faire taire
         * d'avance. */
        GONE();
        ons = hold.ons, offs = hold.offs, base = n_mic;
        t0 = now_ms;
        tick(true, C, false);
        for (int k = 0; k < 22; k++) {
            run(k ? 2000 : 1970, true, C, false);
            CHECK(hold.on && n_mic == base && !fl.mute);
            duoctl_event("MIC REFAIRE 200");
        }
        run(1100, true, C, false);
        CHECK(!hold.on && hold.offs == offs + 1 && hold_off_at - t0 >= MIC_HOLD_MAX && hold_off_at - t0 <= MIC_HOLD_MAX + 30);
        CHECK(n_mic == base && !fl.mute);
        run(DUOCTL_MIC_SETTLE_MS, true, C, false);
        CHECK(fl.mute && !hold.on && wait_ask(base, 1500, C));
        DONE("MIC OK 2900 -300 -400 800 700 -700");
        CHECK(!hold.on && hold.ons == ons + 1 && !fl.mute);

        /* de même par morceaux : des pauses toutes les 2,5 s repoussent la mesure à chaque fois (il lui faut
         * trois secondes de son). Le temps où le poste a joué sans elle s'additionne : 45 s, et elle joue. */
        GONE();
        ons = hold.ons, offs = hold.offs, base = n_mic;
        t0 = 0;
        for (int k = 0; k < 18; k++) {
            fl.tap = fl.loc = -100;
            run(2500, true, C, false);
            CHECK(hold.on == (k < 17) && n_mic == base && !fl.mute);
            fl.tap = fl.loc = -900;
            run(500, true, C, false);
        }
        CHECK(!hold.on && hold.offs == offs + 1 && hold.ons == ons + 1);
        fl.tap = fl.loc = -100;
        run(DUOCTL_MIC_SETTLE_MS + 100, true, C, false);
        CHECK(fl.mute && !hold.on && wait_ask(base, 1500, C));
        DONE("MIC OK 2900 -300 -400 800 700 -700");
        CHECK(!hold.on && hold.ons == ons + 1);

        /* --- Abandon à l'écran, réglage « à chaque connexion » retiré, enceinte qui s'en va : elle n'attend plus */
        GONE();
        ons = hold.ons, base = n_mic;
        run(500, true, C, false);
        CHECK(hold.on && duoctl_mic_start() == DUOCTL_WHY_NONE);
        run(500, true, C, false);
        duoctl_mic_cancel();
        run(30, true, C, false);
        CHECK(!hold.on && !fl.mute);
        run(10000, true, C, false);
        CHECK(!hold.on && hold.ons == ons + 1 && n_mic == base);
        GONE();
        run(500, true, C, false);
        CHECK(hold.on);
        duoctl_mic_auto(false);
        run(30, true, C, false);
        CHECK(!hold.on);
        duoctl_mic_auto(true);
        run(10000, true, C, false);
        CHECK(!hold.on && n_mic == base);
        /* (le réglage remis, une interruption du son fait refaire la mesure plus tard : elle n'attend pas pour autant) */
        duoctl_event("MIC REFAIRE 300");
        run(4000, true, C, false);
        CHECK(!hold.on && hold.ons == ons + 2);
        GONE();
        run(500, true, C, false);
        CHECK(hold.on);
        run(30, false, C, false);
        CHECK(!hold.on);

        /* --- Le module ne répond pas : la mesure est manquée en quelques secondes, et elle joue */
        ons = hold.ons, base = n_mic;
        run(DUOCTL_MIC_SETTLE_MS + 100, true, C, false);
        CHECK(hold.on && wait_ask(base, 1500, C));
        run(2100, true, C, false);
        CHECK(!hold.on && !fl.mute && s.mic == DUOCTL_MIC_FAILED && hold_off_at - hold_on_at < 7000);

        /* --- Bip du poste pas entendu : ce n'est pas l'enceinte qui dort, le son de recours ne vient pas */
        GONE();
        base = n_mic;
        run(DUOCTL_MIC_SETTLE_MS + 100, true, C, false);
        CHECK(wait_ask(base, 1500, C));
        DONE("MIC ERR POSTE -600 100 0 0");
        CHECK(!hold.loud && hold.on && fl.mute);
        base = n_mic;
        CHECK(wait_ask(base, 1500, C));
        DONE("MIC OK 2900 -300 -400 800 700 -700");
        CHECK(!hold.on && !hold.loud);

        /* --- Module d'une version antérieure (« MIC PRET » sans durée) : il ne mesurera pas, elle joue, et à la
         * connexion suivante elle n'attend rien */
        GONE();
        base = n_mic;
        run(DUOCTL_MIC_SETTLE_MS + 100, true, C, false);
        CHECK(hold.on && wait_ask(base, 1500, C));
        duoctl_event("MIC PRET");
        CHECK(!hold.on && !fl.mute);
        GONE();
        ons = hold.ons;
        run(8000, true, C, false);
        CHECK(hold.ons == ons && !hold.on);
        duoctl_link(false);
        duoctl_link(true);
        GONE();
        tick(false, "", false);
        CHECK(!hold.on && !hold.loud && !fl.mute);
#undef GONE
#undef DONE
    }

    /* ================= Radio 0.20.2 : contrôle trente secondes après une mesure d'office qui change le retard, mesure
     * refaite quand la radio voit que le module a manqué de son (duoctl_disturbed). Poste du 29/12/2026 : JBL
     * Flip 3 mesurée à 405 ms quatre secondes après sa connexion, à 445 ms une demi-minute plus tard ; décalée
     * de nouveau à l'allumage du Wi-Fi, et rien ne l'a remesurée. */
    {
        static const char *D = "AA:BB:CC:00:11:33";
        uint8_t da[6];
        int base, mutes;
        spkprof_addr(D, da);
#define GONE() run(50, false, D, false)
#define ASKED(n) wait_ask(n, 1500, D)
#define DONE(reply) \
    do { \
        duoctl_event("MIC PRET 20"); \
        duoctl_event(reply); \
        run(30, true, D, false); \
    } while (0)
#define KEPT() (now_ms += 3000, duoctl_poll(), spkprof_find(da, false) ? (int)duo_delay_ms(spkprof_find(da, false)->delay) : -1)
        fl.tap = fl.loc = -100;
        fl.rate = 48000;
        fl.ready = true;
        fl.refuse = fl.refuse_mute = false;
        awake = true;
        vol_floor = 1;
        set.volume = 53;
        set.spk_duo = DUO_BOTH;
        set.spk_mic &= 0x7F;
        duoctl_link(false);
        duoctl_link(true);
        tick(false, "", false);

        /* --- Enceinte jamais vue : sa première mesure est contrôlée, d'accord, gardée. Une mesure de plus, pas deux. */
        base = n_mic, mutes = fl.mutes;
        run(DUOCTL_MIC_SETTLE_MS + 100, true, D, false);
        CHECK(ASKED(base));
        DONE("MIC OK 4450 -300 -200 800 700 -700");
        CHECK(s.delay_ms == 445 && out.delay == 445 && KEPT() != 445);
        run(CHECK_MS - 4000, true, D, false);
        CHECK(n_mic == base + 1 && !fl.mute);
        CHECK(wait_ask(base + 1, 2500, D) && !strcmp(mic_msg, "MIC ECOUTE 1035 325 625 20"));
        DONE("MIC OK 4447 -300 -200 800 700 -700");
        CHECK(s.delay_ms == 445 && KEPT() == 445 && s.mic == DUOCTL_MIC_OK);
        run(120000, true, D, false);
        CHECK(n_mic == base + 2 && fl.mutes == mutes + 2);

        /* --- Le poste du 29/12 : elle se relie, 405 ms mesurés quatre secondes après (40 de moins que le retard
         * gardé). Appliqués tout de suite, pas gardés ; le contrôle retrouve 445 : c'était passager, la série
         * s'arrête là, sans troisième mesure. */
        GONE();
        base = n_mic;
        run(DUOCTL_MIC_SETTLE_MS + 100, true, D, false);
        CHECK(ASKED(base) && !strcmp(mic_msg, "MIC ECOUTE 1035 325 625 20"));
        DONE("MIC OK 4046 -242 -215 713 396 -698");
        CHECK(s.delay_ms == 405 && out.delay == 405 && KEPT() == 445);
        /* (l'équilibre des volumes retouché à l'écran entre-temps s'enregistre, lui ; le retard gardé ne bouge pas) */
        duoctl_set_volumes(100, 0);
        CHECK(KEPT() == 445 && spkprof_find(da, false)->vol_local == 100 && s.delay_ms == 405);
        CHECK(wait_ask(base + 1, CHECK_MS + 2000, D) && !strcmp(mic_msg, "MIC ECOUTE 995 285 585 20"));
        DONE("MIC OK 4447 -304 -140 713 469 -724");
        CHECK(s.delay_ms == 445 && out.delay == 445 && KEPT() == 445);
        run(120000, true, D, false);
        CHECK(n_mic == base + 2);

        /* --- Elle se relie et donne le retard gardé, à 10 ms près : aucun contrôle */
        GONE();
        base = n_mic;
        run(DUOCTL_MIC_SETTLE_MS + 100, true, D, false);
        CHECK(ASKED(base));
        DONE("MIC OK 4380 -300 -200 800 700 -700");
        CHECK(s.delay_ms == 438 && KEPT() == 440);
        run(120000, true, D, false);
        CHECK(n_mic == base + 1);
        duoctl_set_delay(445);

        /* --- Son retard a vraiment changé (enceinte déplacée) : le contrôle le confirme, il est gardé */
        GONE();
        base = n_mic;
        run(DUOCTL_MIC_SETTLE_MS + 100, true, D, false);
        CHECK(ASKED(base));
        DONE("MIC OK 4750 -300 -200 800 700 -700");
        CHECK(s.delay_ms == 475 && KEPT() == 445);
        CHECK(wait_ask(base + 1, CHECK_MS + 2000, D));
        DONE("MIC OK 4760 -300 -200 800 700 -700");
        CHECK(s.delay_ms == 476 && KEPT() == 475);
        run(120000, true, D, false);
        CHECK(n_mic == base + 2);
        duoctl_set_delay(445);

        /* --- Le contrôle attend que le poste puisse mesurer (pause), reprend quand il est coupé, et reste un
         * contrôle : sans l'espacement des mesures refaites, et le profil ne garde toujours rien avant lui */
        GONE();
        base = n_mic;
        run(DUOCTL_MIC_SETTLE_MS + 100, true, D, false);
        CHECK(ASKED(base));
        DONE("MIC OK 4050 -300 -200 800 700 -700");
        fl.loc = -900;                                  /* pause */
        run(CHECK_MS + 5000, true, D, false);
        CHECK(n_mic == base + 1 && !fl.mute);
        fl.loc = -100;
        run(DUOCTL_MIC_SETTLE_MS - 200, true, D, false);
        CHECK(n_mic == base + 1 && !fl.mute);
        CHECK(wait_ask(base + 1, 1500, D));
        fl.loc = -900;                                  /* coupé par une pause pendant son silence */
        run(30, true, D, false);
        CHECK(!fl.mute && s.delay_ms == 405 && KEPT() == 445);
        fl.loc = -100;
        base = n_mic;                                   /* (« MIC ANNULE » est parti) */
        CHECK(wait_ask(base, DUOCTL_MIC_SETTLE_MS + 1500, D) && !strcmp(mic_msg, "MIC ECOUTE 995 285 585 20"));
        DONE("MIC OK 4450 -300 -200 800 700 -700");
        CHECK(s.delay_ms == 445 && KEPT() == 445);
        run(120000, true, D, false);
        CHECK(n_mic == base + 1);

        /* --- Le contrôle manque (enceinte emportée) : le retard mesuré reste en service, le profil garde l'ancien.
         * Elle avait été entendue : la mesure est refaite deux minutes après, puis quatre ; à la troisième manquée
         * de suite, plus rien n'est mesuré d'office */
        GONE();
        base = n_mic;
        run(DUOCTL_MIC_SETTLE_MS + 100, true, D, false);
        CHECK(ASKED(base));
        DONE("MIC OK 4050 -300 -200 800 700 -700");
        CHECK(wait_ask(base + 1, CHECK_MS + 2000, D));
        DONE("MIC ERR ENCEINTE -300 800 150 0");
        CHECK(wait_ask(base + 2, 1500, D));
        DONE("MIC ERR ENCEINTE -300 800 150 0");
        CHECK(s.mic == DUOCTL_MIC_FAILED && s.delay_ms == 405 && KEPT() == 445 && !fl.mute);
        run(2 * REDO_EVERY - 5000, true, D, false);     /* (KEPT() vient d'avancer l'heure de trois secondes) */
        CHECK(n_mic == base + 3);
        CHECK(wait_ask(base + 3, 4000, D) && !strcmp(mic_msg, "MIC ECOUTE 1410 100 1000 20"));
        DONE("MIC ERR ENCEINTE -300 800 150 0");
        CHECK(wait_ask(base + 4, 1500, D));
        DONE("MIC ERR ENCEINTE -300 800 150 0");
        CHECK(s.mic == DUOCTL_MIC_FAILED && !fl.mute);
        run(4 * REDO_EVERY - 2000, true, D, false);
        CHECK(n_mic == base + 5);
        CHECK(wait_ask(base + 5, 4000, D));
        DONE("MIC ERR ENCEINTE -300 800 150 0");
        CHECK(wait_ask(base + 6, 1500, D));
        DONE("MIC ERR ENCEINTE -300 800 150 0");
        CHECK(s.mic == DUOCTL_MIC_FAILED && s.delay_ms == 405 && KEPT() == 445 && !fl.mute);
        duoctl_disturbed(300, "essai");
        run(32 * REDO_EVERY, true, D, false);
        CHECK(n_mic == base + 7);

        /* --- Un retard qui ne se pose pas : trois contrôles, pas un de plus ; le dernier est gardé. (Juste après un
         * contrôle manqué : la série repart bien de zéro.) */
        GONE();
        base = n_mic;
        run(DUOCTL_MIC_SETTLE_MS + 100, true, D, false);
        CHECK(ASKED(base));
        DONE("MIC OK 4300 -300 -200 800 700 -700");
        CHECK(wait_ask(base + 1, CHECK_MS + 2000, D));
        DONE("MIC OK 4100 -300 -200 800 700 -700");
        CHECK(wait_ask(base + 2, CHECK_MS + 2000, D));
        DONE("MIC OK 4600 -300 -200 800 700 -700");   /* (à 15 ms du retard gardé : pas « retrouvé ») */
        CHECK(KEPT() == 445);
        CHECK(wait_ask(base + 3, CHECK_MS + 2000, D));
        DONE("MIC OK 4250 -300 -200 800 700 -700");
        CHECK(s.delay_ms == 425 && KEPT() == 425);
        run(120000, true, D, false);
        CHECK(n_mic == base + 4);
        duoctl_set_delay(445);

        /* --- Réglé à la main pendant qu'un contrôle attend : le contrôle tombe, le réglage reste */
        GONE();
        base = n_mic;
        run(DUOCTL_MIC_SETTLE_MS + 100, true, D, false);
        CHECK(ASKED(base));
        DONE("MIC OK 4050 -300 -200 800 700 -700");
        run(5000, true, D, false);
        duoctl_set_delay(430);
        run(60000, true, D, false);
        CHECK(n_mic == base + 1 && s.delay_ms == 430 && KEPT() == 430);
        duoctl_set_delay(445);

        /* --- Réglé à la main pendant qu'un contrôle est en cours (silence posé, écoute demandée) : il est
         * abandonné, le silence levé, et sa réponse, si elle arrive, ne remplace pas le réglage */
        GONE();
        base = n_mic;
        run(DUOCTL_MIC_SETTLE_MS + 100, true, D, false);
        CHECK(ASKED(base));
        DONE("MIC OK 4050 -300 -200 800 700 -700");
        CHECK(wait_ask(base + 1, CHECK_MS + 2000, D) && fl.mute);
        duoctl_set_delay(430);
        run(30, true, D, false);
        CHECK(!fl.mute && s.delay_ms == 430);
        DONE("MIC OK 4450 -300 -200 800 700 -700");
        run(120000, true, D, false);
        CHECK(s.delay_ms == 430 && out.delay == 430 && KEPT() == 430 && !fl.mute);
        duoctl_set_delay(445);

        /* --- Demandée à l'écran pendant qu'un contrôle attend : ses deux mesures d'accord en tiennent lieu */
        GONE();
        base = n_mic;
        run(DUOCTL_MIC_SETTLE_MS + 100, true, D, false);
        CHECK(ASKED(base));
        DONE("MIC OK 4050 -300 -200 800 700 -700");
        run(5000, true, D, false);
        CHECK(duoctl_mic_start() == DUOCTL_WHY_NONE);
        CHECK(ASKED(base + 1));
        DONE("MIC OK 4600 -300 -200 800 700 -700");
        CHECK(ASKED(base + 2));
        DONE("MIC OK 4604 -300 -200 800 700 -700");
        CHECK(s.mic == DUOCTL_MIC_OK && s.delay_ms == 460 && KEPT() == 460);
        run(120000, true, D, false);
        CHECK(n_mic == base + 3);
        duoctl_set_delay(445);

        /* --- « À chaque connexion » décoché pendant qu'un contrôle attend : il tombe */
        GONE();
        base = n_mic;
        run(DUOCTL_MIC_SETTLE_MS + 100, true, D, false);
        CHECK(ASKED(base));
        DONE("MIC OK 4050 -300 -200 800 700 -700");
        duoctl_mic_auto(false);
        run(60000, true, D, false);
        CHECK(n_mic == base + 1 && KEPT() == 445);
        duoctl_mic_auto(true);

        /* --- Elle s'en va avant son contrôle : rien n'est gardé de la mesure passagère, la connexion suivante
         * repart du retard gardé */
        GONE();
        base = n_mic;
        run(DUOCTL_MIC_SETTLE_MS + 100, true, D, false);
        CHECK(ASKED(base));
        DONE("MIC OK 4050 -300 -200 800 700 -700");
        run(8000, true, D, false);
        GONE();
        CHECK(KEPT() == 445);
        run(DUOCTL_MIC_SETTLE_MS + 100, true, D, false);
        CHECK(ASKED(base + 1) && !strcmp(mic_msg, "MIC ECOUTE 1035 325 625 20") && s.delay_ms == 445);
        DONE("MIC OK 4450 -300 -200 800 700 -700");
        run(REDO_EVERY + 5000, true, D, false);
        CHECK(n_mic == base + 2);

        /* --- La radio voit que le module a manqué de son (duoctl_disturbed) : mesure refaite cinq secondes après,
         * écoute longue, comme à la demande du module ; une minute au moins après la mesure précédente */
        base = n_mic, mutes = fl.mutes;
        duoctl_disturbed(63, "le module a manqué de son");
        run(4500, true, D, false);
        CHECK(n_mic == base && fl.mutes == mutes);
        CHECK(wait_ask(base, 2000, D) && !strcmp(mic_msg, "MIC ECOUTE 1410 100 1000 20"));
        /* elle a bougé de 30 ms : appliqué, contrôlé trente secondes plus tard ; elle est revenue : gardé tel quel */
        DONE("MIC OK 4750 -300 -200 800 700 -700");
        CHECK(s.delay_ms == 475 && KEPT() == 445);
        CHECK(wait_ask(base + 1, CHECK_MS + 2000, D));
        DONE("MIC OK 4450 -300 -200 800 700 -700");
        CHECK(s.delay_ms == 445 && KEPT() == 445);
        /* une autre interruption aussitôt : pas avant deux minutes après la dernière mesure (l'espacement a doublé ;
         * le contrôle, lui, ne compte pas). (KEPT() vient d'avancer l'heure de trois secondes.) */
        base = n_mic;
        duoctl_disturbed(63, "le module a manqué de son");
        run(2 * REDO_EVERY - 4500, true, D, false);
        CHECK(n_mic == base);
        CHECK(wait_ask(base, 3000, D));
        DONE("MIC OK 4450 -300 -200 800 700 -700");
        /* l'espacement est à quatre minutes. Une interruption huit minutes après : mesurée cinq secondes plus
         * tard, mais la suivante attendra huit minutes, pas deux */
        run(8 * REDO_EVERY, true, D, false);
        base = n_mic;
        duoctl_disturbed(63, "le module a manqué de son");
        CHECK(wait_ask(base, 7000, D));
        DONE("MIC OK 4450 -300 -200 800 700 -700");
        duoctl_disturbed(63, "le module a manqué de son");
        run(8 * REDO_EVERY - 1500, true, D, false);
        CHECK(n_mic == base + 1);
        CHECK(wait_ask(base + 1, 3000, D));
        DONE("MIC OK 4450 -300 -200 800 700 -700");
        /* après un long calme (quatre fois l'espacement atteint : seize minutes, soit soixante-quatre), il repart
         * du plus court : la mesure vient cinq secondes après l'interruption, et la suivante deux minutes après
         * elle, pas trente-deux */
        run(64 * REDO_EVERY + 1000, true, D, false);
        base = n_mic;
        duoctl_disturbed(63, "le module a manqué de son");
        CHECK(wait_ask(base, 7000, D));
        DONE("MIC OK 4450 -300 -200 800 700 -700");
        duoctl_disturbed(63, "le module a manqué de son");
        run(2 * REDO_EVERY - 1500, true, D, false);
        CHECK(n_mic == base + 1);
        CHECK(wait_ask(base + 1, 3000, D));
        DONE("MIC OK 4450 -300 -200 800 700 -700");

        /* --- Radio 0.20.3 : seules les mesures refaites pour rien s'espacent. Une enceinte que chaque trou de la
         * liaison décale est remesurée après chacun, une minute au moins après la mesure d'avant. */
        GONE();
        base = n_mic;
        run(DUOCTL_MIC_SETTLE_MS + 100, true, D, false);
        CHECK(ASKED(base));
        DONE("MIC OK 4450 -300 -200 800 700 -700");
        run(REDO_EVERY, true, D, false);
        /* premier trou : le retard a changé pour de bon (445 → 520 ms, gardé au contrôle) */
        base = n_mic;
        duoctl_event("MIC REFAIRE 230");
        CHECK(wait_ask(base, 7000, D));
        DONE("MIC OK 5200 -300 -200 800 700 -700");
        CHECK(s.delay_ms == 520 && KEPT() == 445);
        CHECK(wait_ask(base + 1, CHECK_MS + 2000, D));
        DONE("MIC OK 5200 -300 -200 800 700 -700");
        CHECK(s.delay_ms == 520 && KEPT() == 520);
        /* deuxième trou aussitôt : mesuré une minute après la dernière mesure, pas deux. (KEPT() vient
         * d'avancer l'heure de trois secondes.) */
        base = n_mic;
        duoctl_event("MIC REFAIRE 230");
        run(REDO_EVERY - 4500, true, D, false);
        CHECK(n_mic == base);
        CHECK(wait_ask(base, 3000, D));
        DONE("MIC OK 5900 -300 -200 800 700 -700");
        CHECK(wait_ask(base + 1, CHECK_MS + 2000, D));
        DONE("MIC OK 5900 -300 -200 800 700 -700");
        CHECK(s.delay_ms == 590 && KEPT() == 590);
        /* troisième, et l'enceinte bouge encore entre les contrôles, sans revenir où elle était : trois
         * contrôles au plus, le dernier est gardé. Aucun n'a confirmé la mesure d'avant : mesurer plus souvent
         * n'y changerait rien, et la suivante attend deux minutes. */
        base = n_mic;
        duoctl_event("MIC REFAIRE 230");
        run(REDO_EVERY - 4500, true, D, false);
        CHECK(n_mic == base);
        CHECK(wait_ask(base, 3000, D));
        DONE("MIC OK 6300 -300 -200 800 700 -700");
        CHECK(wait_ask(base + 1, CHECK_MS + 2000, D));
        DONE("MIC OK 6500 -300 -200 800 700 -700");
        CHECK(wait_ask(base + 2, CHECK_MS + 2000, D));
        DONE("MIC OK 6700 -300 -200 800 700 -700");
        CHECK(wait_ask(base + 3, CHECK_MS + 2000, D));
        DONE("MIC OK 6900 -300 -200 800 700 -700");
        CHECK(s.delay_ms == 690 && KEPT() == 690);
        base = n_mic;
        duoctl_event("MIC REFAIRE 230");
        run(2 * REDO_EVERY - 4500, true, D, false);
        CHECK(n_mic == base);
        CHECK(wait_ask(base, 3000, D));
        /* quatrième : le retard n'a pas bougé (692 pour 690). Refaite pour rien : la suivante attend quatre minutes */
        DONE("MIC OK 6920 -300 -200 800 700 -700");
        CHECK(s.delay_ms == 692);
        base = n_mic;
        duoctl_event("MIC REFAIRE 230");
        run(4 * REDO_EVERY - 1500, true, D, false);
        CHECK(n_mic == base);
        CHECK(wait_ask(base, 3000, D));
        /* cinquième : 750 ms cinq secondes après le trou, et de nouveau 692 au contrôle : l'enceinte s'était
         * remise d'elle-même. Refaite pour rien aussi : la suivante attend huit minutes après le contrôle. */
        DONE("MIC OK 7500 -300 -200 800 700 -700");
        CHECK(s.delay_ms == 750);
        CHECK(wait_ask(base + 1, CHECK_MS + 2000, D));
        DONE("MIC OK 6920 -300 -200 800 700 -700");
        CHECK(s.delay_ms == 692);
        base = n_mic;
        duoctl_event("MIC REFAIRE 230");
        run(8 * REDO_EVERY - 1500, true, D, false);
        CHECK(n_mic == base);
        CHECK(wait_ask(base, 3000, D));
        /* sixième : il a changé pour de bon. La mesure a servi : l'espacement repart du plus court, une minute */
        DONE("MIC OK 6000 -300 -200 800 700 -700");
        CHECK(wait_ask(base + 1, CHECK_MS + 2000, D));
        DONE("MIC OK 6000 -300 -200 800 700 -700");
        CHECK(s.delay_ms == 600);
        base = n_mic;
        duoctl_event("MIC REFAIRE 230");
        run(REDO_EVERY - 1500, true, D, false);
        CHECK(n_mic == base);
        CHECK(wait_ask(base, 3000, D));
        /* septième : 618 ms, puis 609 au contrôle. Ce contrôle confirme la mesure (9 ms d'écart), mais c'est le
         * retard d'avant qui est retrouvé (600, à 9 ms près) : pour rien, la suivante attend deux minutes. La
         * huitième, pour rien aussi : quatre. */
        DONE("MIC OK 6180 -300 -200 800 700 -700");
        CHECK(s.delay_ms == 618);
        CHECK(wait_ask(base + 1, CHECK_MS + 2000, D));
        DONE("MIC OK 6090 -300 -200 800 700 -700");
        CHECK(s.delay_ms == 609);
        base = n_mic;
        duoctl_event("MIC REFAIRE 230");
        run(2 * REDO_EVERY - 1500, true, D, false);
        CHECK(n_mic == base);
        CHECK(wait_ask(base, 3000, D));
        DONE("MIC OK 6000 -300 -200 800 700 -700");
        /* une mesure demandée à l'écran, réussie : l'espacement repart du plus court lui aussi */
        base = n_mic;
        CHECK(duoctl_mic_start() == DUOCTL_WHY_NONE);
        run(800, true, D, false);
        CHECK(n_mic == base + 1);
        duoctl_event("MIC PRET 20");
        duoctl_event("MIC OK 6000 -300 -200 800 700 -700");
        run(400, true, D, false);
        duoctl_event("MIC PRET 20");
        duoctl_event("MIC OK 6010 -300 -200 800 700 -700");
        run(30, true, D, false);
        CHECK(s.mic == DUOCTL_MIC_OK);
        base = n_mic;
        duoctl_event("MIC REFAIRE 230");
        run(REDO_EVERY - 1500, true, D, false);
        CHECK(n_mic == base);
        CHECK(wait_ask(base, 3000, D));
        DONE("MIC OK 6000 -300 -200 800 700 -700");
        /* Une écoute manquée parmi des mesures réussies ne compte pas avec les suivantes : manquée, réussie,
         * manquée, manquée, et la mesure est toujours refaite (trois manquées DE SUITE l'arrêteraient) */
#define MISSED(n) \
    do { \
        DONE("MIC ERR ENCEINTE -300 800 150 0"); \
        CHECK(wait_ask(n, 1500, D)); \
        DONE("MIC ERR ENCEINTE -300 800 150 0"); \
        CHECK(s.mic == DUOCTL_MIC_FAILED && !fl.mute); \
    } while (0)
        base = n_mic;
        duoctl_event("MIC REFAIRE 230");
        CHECK(wait_ask(base, 2 * REDO_EVERY + 6000, D));
        MISSED(base + 1);
        CHECK(wait_ask(base + 2, 4 * REDO_EVERY + 6000, D));
        DONE("MIC OK 6000 -300 -200 800 700 -700");
        CHECK(s.mic == DUOCTL_MIC_OK);
        duoctl_event("MIC REFAIRE 230");
        CHECK(wait_ask(base + 3, 8 * REDO_EVERY + 6000, D));
        MISSED(base + 4);
        CHECK(wait_ask(base + 5, 16 * REDO_EVERY + 6000, D));
        MISSED(base + 6);
        CHECK(wait_ask(base + 7, 32 * REDO_EVERY + 6000, D));
        DONE("MIC OK 6000 -300 -200 800 700 -700");
        CHECK(s.mic == DUOCTL_MIC_OK && s.delay_ms == 600);
        /* Un contrôle manqué après une mesure qui a changé le retard : il est refait comme contrôle. La série
         * avait servi : l'espacement revient à une minute, pas à huit fois ce qu'il était. */
        /* (l'espacement est à son plus long, trente-deux minutes : après un calme de quatre fois autant, il
         * repart du plus court) */
        run(130 * REDO_EVERY, true, D, false);
        base = n_mic;
        duoctl_event("MIC REFAIRE 230");
        CHECK(wait_ask(base, 7000, D));
        DONE("MIC OK 6600 -300 -200 800 700 -700");
        CHECK(s.delay_ms == 660);
        CHECK(wait_ask(base + 1, CHECK_MS + 2000, D));
        MISSED(base + 2);
        CHECK(s.delay_ms == 660);
        /* (la mesure refaite a doublé l'espacement, le contrôle manqué aussi : il est refait quatre minutes après) */
        run(4 * REDO_EVERY - 2000, true, D, false);
        CHECK(n_mic == base + 3);
        CHECK(wait_ask(base + 3, 4000, D));
        DONE("MIC OK 6600 -300 -200 800 700 -700");
        CHECK(s.mic == DUOCTL_MIC_OK && s.delay_ms == 660 && KEPT() == 660);
        base = n_mic;
        duoctl_event("MIC REFAIRE 230");
        run(REDO_EVERY - 4500, true, D, false);
        CHECK(n_mic == base);
        CHECK(wait_ask(base, 3000, D));                 /* une minute après, pas huit */
        DONE("MIC OK 6600 -300 -200 800 700 -700");
        /* Un retard réglé à la main après une mesure manquée : la mesure à refaire tombe, le réglage reste */
        base = n_mic;
        duoctl_event("MIC REFAIRE 230");
        CHECK(wait_ask(base, 2 * REDO_EVERY + 6000, D));
        MISSED(base + 1);
        duoctl_set_delay(400);
        run(16 * REDO_EVERY, true, D, false);
        CHECK(n_mic == base + 2 && s.delay_ms == 400);
        /* Une mesure demandée à l'écran pendant qu'une mesure manquée attend d'être refaite, puis un réglage à
         * la main avant qu'elle parte : c'est la mesure demandée qui reste, elle se fait (troisième relecture :
         * elle était retirée comme la mesure à refaire, et l'écran disait « mesure en cours » sans fin) */
        duoctl_event("MIC REFAIRE 230");
        CHECK(wait_ask(base + 2, 7000, D));
        MISSED(base + 3);
        /* (une pause vient d'être levée : la mesure demandée attend trois secondes avant de partir) */
        fl.loc = -900;
        run(30, true, D, false);
        fl.loc = -100;
        run(200, true, D, false);
        base = n_mic;
        CHECK(duoctl_mic_start() == DUOCTL_WHY_NONE);
        run(500, true, D, false);
        CHECK(n_mic == base);
        duoctl_set_delay(400);
        CHECK(wait_ask(base, 5000, D));
        duoctl_event("MIC PRET 20");
        duoctl_event("MIC OK 6000 -300 -200 800 700 -700");
        run(400, true, D, false);
        duoctl_event("MIC PRET 20");
        duoctl_event("MIC OK 6010 -300 -200 800 700 -700");
        run(30, true, D, false);
        CHECK(s.mic == DUOCTL_MIC_OK && s.delay_ms == 601);        /* (moyenne de ses deux mesures) */
        base = n_mic - 2;
        duoctl_set_delay(400);
        run(130 * REDO_EVERY, true, D, false);
        CHECK(n_mic == base + 2 && s.delay_ms == 400);
        /* Une interruption arrivée pendant que la mesure manquée attend d'être refaite : la mesure est alors due
         * à l'interruption, et un réglage à la main ne la fait pas tomber (comme toute mesure refaite) */
        duoctl_event("MIC REFAIRE 230");
        CHECK(wait_ask(base + 2, 7000, D));
        MISSED(base + 3);
        run(10000, true, D, false);
        duoctl_event("MIC REFAIRE 230");
        duoctl_set_delay(400);
        CHECK(wait_ask(base + 4, 64 * REDO_EVERY, D));
        DONE("MIC OK 4000 -300 -200 800 700 -700");
        CHECK(s.mic == DUOCTL_MIC_OK && s.delay_ms == 400);
        base += 3;
        run(130 * REDO_EVERY, true, D, false);
        /* … et une interruption ensuite est mesurée comme les autres */
        duoctl_event("MIC REFAIRE 230");
        CHECK(wait_ask(base + 2, 7000, D));
        DONE("MIC OK 6000 -300 -200 800 700 -700");
        CHECK(wait_ask(base + 3, CHECK_MS + 2000, D));
        DONE("MIC OK 6000 -300 -200 800 700 -700");
        CHECK(s.delay_ms == 600);
#undef MISSED
        /* (elle s'en va et revient à 445 ms, gardés au contrôle : le profil est de nouveau celui de la suite) */
        GONE();
        base = n_mic;
        run(DUOCTL_MIC_SETTLE_MS + 100, true, D, false);
        CHECK(ASKED(base));
        DONE("MIC OK 4450 -300 -200 800 700 -700");
        CHECK(wait_ask(base + 1, CHECK_MS + 2000, D));
        DONE("MIC OK 4450 -300 -200 800 700 -700");
        CHECK(s.delay_ms == 445 && KEPT() == 445);

        /* --- Interruption pendant qu'un contrôle attend : pas de mesure de plus, le contrôle se fait une fois le
         * son revenu pour de bon (cinq secondes après), écoute longue */
        GONE();
        base = n_mic;
        run(DUOCTL_MIC_SETTLE_MS + 100, true, D, false);
        CHECK(ASKED(base));
        DONE("MIC OK 4050 -300 -200 800 700 -700");
        run(CHECK_MS - 2000, true, D, false);
        duoctl_disturbed(200, "le module a manqué de son");
        run(4500, true, D, false);
        CHECK(n_mic == base + 1);
        CHECK(wait_ask(base + 1, 2500, D) && !strcmp(mic_msg, "MIC ECOUTE 1410 100 1000 20"));
        DONE("MIC OK 4450 -300 -200 800 700 -700");
        CHECK(s.delay_ms == 445 && KEPT() == 445);
        run(120000, true, D, false);
        CHECK(n_mic == base + 2);

        /* --- Contrôle en cours, le module manque de son, puis une pause le coupe : il reprend trois secondes après
         * la fin de la pause, sans attendre l'espacement des mesures refaites */
        GONE();
        base = n_mic;
        run(DUOCTL_MIC_SETTLE_MS + 100, true, D, false);
        CHECK(ASKED(base));
        DONE("MIC OK 4050 -300 -200 800 700 -700");
        CHECK(wait_ask(base + 1, CHECK_MS + 2000, D));
        duoctl_disturbed(200, "le module a manqué de son");
        fl.loc = -900;
        run(30, true, D, false);
        CHECK(!fl.mute);
        fl.loc = -100;
        base = n_mic;
        CHECK(wait_ask(base, DUOCTL_MIC_SETTLE_MS + 1500, D));
        DONE("MIC OK 4450 -300 -200 800 700 -700");
        CHECK(s.delay_ms == 445 && KEPT() == 445);

        /* --- Interruption pendant la mesure, et la mesure change le retard : un contrôle, écoute longue, pas une
         * mesure refaite en plus */
        GONE();
        base = n_mic;
        run(DUOCTL_MIC_SETTLE_MS + 100, true, D, false);
        CHECK(ASKED(base));
        duoctl_event("MIC PRET 20");
        duoctl_disturbed(200, "le module a manqué de son");
        duoctl_event("MIC OK 4050 -300 -200 800 700 -700");
        run(30, true, D, false);
        CHECK(wait_ask(base + 1, CHECK_MS + 2000, D) && !strcmp(mic_msg, "MIC ECOUTE 1410 100 1000 20"));
        DONE("MIC OK 4450 -300 -200 800 700 -700");
        run(120000, true, D, false);
        CHECK(n_mic == base + 2 && s.delay_ms == 445);

        /* --- Enceinte absente, mesure d'office décochée, mesure demandée à l'écran en cours : une interruption
         * signalée par la radio ne demande rien */
        GONE();
        tick(false, "", false);
        base = n_mic;
        duoctl_disturbed(500, "le module a manqué de son");
        run(60000, false, "", false);
        CHECK(n_mic == base && !fl.mute);
#undef GONE
#undef ASKED
#undef DONE
#undef KEPT
    }

    printf("profil de l'enceinte et page de mesure : %d contrôles, %d échec(s)\n", checks, fails);
    return fails != 0;
}
