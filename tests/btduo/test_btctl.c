/* Côté radio : ce que btctl.c tire des événements du module à propos de l'enceinte. Les deux
 * générations de module doivent être comprises : avant la version 0.12.0 l'échec vient sans
 * cause (« SPK FAIL »), depuis avec (« SPK FAIL 04 »).   make -C tests/btduo */
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "audio_out.h"
#include "btaudio.h"
#include "btctl.h"
#include "btlink.h"
#include "blob.h"
#include "btspk.h"
#include "duoctl.h"
#include "platform.h"
#include "settings.h"

static char sent[8][48];
static int n_sent;

bool btlink_send(const char *msg)
{
    if (n_sent < 8)
        snprintf(sent[n_sent++], sizeof sent[0], "%s", msg);
    return true;
}

bool btaudio_active(void)
{
    return false;
}

void btaudio_phone_paused(bool paused)
{
    (void)paused;
}

static app_mode_t mode_now = APP_RADIO;
app_mode_t app_mode(void)
{
    return mode_now;
}
static bool timer_rings;
bool app_timer_ringing(void)
{
    return timer_rings;
}

/* Ce que btctl_tick() commande à la sortie audio */
static bool out_muted, spk_fed;
static duo_mode_t out_duo;
static uint16_t out_delay;
static int duo_calls;

void audio_out_mute_internal(bool mute)
{
    out_muted = mute;
}

void audio_out_duo(duo_mode_t mode, uint16_t delay_ms)
{
    out_duo = mode;
    out_delay = delay_ms;
    duo_calls++;
}

void btspk_enable(bool en)
{
    spk_fed = en;
}

/* la télécommande de la page, que btctl.c prévient des coupures de la liaison : son banc est tests/tel */
void telctl_link(bool up) { (void)up; }

/* le reste de ce que demande duoctl.c, à qui btctl.c confie la décision : volumes par côté, bips,
 * profils gardés (aucun ici), heure */
void audio_out_duo_volumes(uint8_t l, uint8_t r, bool ringing) { (void)l, (void)r, (void)ringing; }
void audio_out_bips_level(int16_t l, int16_t r) { (void)l, (void)r; }
bool audio_out_bips(uint8_t cycles, int16_t l, int16_t r, bool ear) { (void)cycles, (void)l, (void)r, (void)ear; return true; }
static bool tap_full;
void audio_out_tap_full(bool full) { tap_full = full; }
uint8_t audio_out_bips_left(void) { return 0; }
/* mesure par les micros du module (duoctl.c, radio 0.19.0) : hors de ce banc, dont l'horloge ne tourne pas */
bool audio_out_flash_mute(bool on) { (void)on; return true; }
bool audio_out_flash_muted(void) { return true; }
void audio_out_tap_hold(bool on) { (void)on; }
void audio_out_hold_loud(bool loud) { (void)loud; }
bool audio_out_flash_fire(int16_t l, int16_t r) { (void)l, (void)r; return true; }
int16_t audio_out_tap_level(void) { return -150; }
int16_t audio_out_local_level(void) { return -150; }
uint32_t audio_out_rate(void) { return 48000; }
void audio_out_amp_need(uint32_t ms) { (void)ms; }
bool audio_out_amp_ready(void) { return true; }
uint8_t settings_volume_floor(const settings_t *s) { (void)s; return 1; }
size_t blob_load_max(store_key_t key, uint16_t ver, void *data, size_t max) { (void)key, (void)ver, (void)data, (void)max; return 0; }
bool blob_save(store_key_t key, uint16_t ver, const void *data, size_t len) { (void)key, (void)ver, (void)data, (void)len; return true; }
uint32_t platform_millis(void) { return 0; }
void settings_save(void) {}

static settings_t settings;
settings_t *settings_get(void)
{
    return &settings;
}

static int fails;
#define CHECK(cond, text) \
    do { \
        bool ok_ = (cond); \
        printf("    %s %s\n", ok_ ? "bon  " : "ÉCHEC", text); \
        fails += !ok_; \
    } while (0)

static btctl_status_t s;

static void ev(const char *m)
{
    btctl_event(m);
    btctl_get(&s);
}

int main(void)
{
    printf("radio : événements de l'enceinte\n");
    btctl_link(true);
    ev("HELLO bt_modem 0.12.0 cablage A");
    ev("MODE DUAL");
    ev("SPK WAIT F4:4E:FD:AA:BB:CC");
    ev("SPK NAME Enceinte du salon");
    CHECK(s.speaker == BTCTL_SPK_WAIT && !strcmp(s.speaker_addr, "F4:4E:FD:AA:BB:CC") && !s.fail_shown,
          "enceinte gardée absente : son adresse est retenue, pas d'échec affiché");

    uint32_t f0 = s.fail_seq;
    ev("SPK CONNECTING F4:4E:FD:AA:BB:CC");
    ev("SPK FAIL 04");
    ev("SPK WAIT F4:4E:FD:AA:BB:CC");
    CHECK(s.fail_seq == f0 + 1 && s.fail_code == 0x04 && !s.fail_busy && s.fail_shown && s.speaker == BTCTL_SPK_WAIT &&
          !strcmp(s.fail_name, "Enceinte du salon"), "« SPK FAIL 04 » : cause 0x04, nom de l'enceinte, échec affiché");

    n_sent = 0;
    btctl_speaker_retry();
    btctl_get(&s);
    CHECK(n_sent == 1 && !strcmp(sent[0], "SPK CONNECT F4:4E:FD:AA:BB:CC Enceinte du salon") && s.speaker == BTCTL_SPK_CONNECTING &&
          !s.fail_shown, "« Réessayer » : la même enceinte est redemandée, l'échec n'est plus affiché");

    ev("SPK FAIL A3");
    CHECK(s.fail_code == 0xA3 && s.fail_shown, "« SPK FAIL A3 » : cause 0xA3");
    ev("SPK FAIL BUSY");
    CHECK(s.fail_code == 0x67 && s.fail_busy && s.fail_shown, "« SPK FAIL BUSY » : occupée (0x67)");
    ev("SPK FAIL");
    CHECK(s.fail_code == 0 && !s.fail_busy && s.fail_shown, "« SPK FAIL » d'un module plus ancien : cause non dite");

    ev("SPK CONNECTING F4:4E:FD:AA:BB:CC");
    CHECK(s.fail_shown, "pendant un nouvel essai du module, le dernier échec reste affiché");
    ev("SPK ON F4:4E:FD:AA:BB:CC");
    CHECK(s.speaker == BTCTL_SPK_ON && !s.fail_shown, "« SPK ON » : l'échec n'est plus affiché");
    ev("SPK LOST");
    CHECK(s.speaker == BTCTL_SPK_CONNECTING && !strcmp(s.speaker_addr, "F4:4E:FD:AA:BB:CC"), "« SPK LOST » : l'adresse reste");

    ev("SPK FAIL 39");
    n_sent = 0;
    btctl_speaker_disconnect();
    btctl_get(&s);
    CHECK(n_sent == 1 && !strcmp(sent[0], "SPK OFF") && !s.fail_shown, "« Déconnecter » : l'échec n'est plus affiché");
    ev("SPK OFF");
    n_sent = 0;
    btctl_speaker_retry();
    CHECK(s.speaker == BTCTL_SPK_NONE && !s.speaker_addr[0] && n_sent == 0, "enceinte oubliée : plus d'adresse, rien à redemander");

    /* nom trop long pour un message : coupé, le module garde l'entier */
    btctl_speaker_connect("00:11:22:33:44:55", "Une enceinte au nom interminable");
    ev("SPK FAIL 04");
    ev("SPK WAIT 00:11:22:33:44:55");
    n_sent = 0;
    btctl_speaker_retry();
    CHECK(n_sent == 1 && strlen(sent[0]) <= 47 && !strncmp(sent[0], "SPK CONNECT 00:11:22:33:44:55 Une enceinte", 42),
          "nom long : la demande tient dans un message");

    /* --- Qui joue quand l'enceinte est en marche (Réglages › Bluetooth, « Poste et enceinte ») */
    printf("radio : poste et enceinte ensemble\n");
    ev("SPK OFF");
    btctl_tick();
    CHECK(!out_muted && !spk_fed && out_duo == DUO_OFF && out_delay == 0, "sans enceinte : le poste joue, sans retard");
    ev("SPK ON 00:11:22:33:44:55");
    btctl_tick();
    CHECK(out_muted && spk_fed && out_duo == DUO_OFF, "réglage d'origine : enceinte en marche, le poste se tait");
    mode_now = APP_RINGING;
    btctl_tick();
    CHECK(!out_muted && out_duo == DUO_OFF && out_delay == DUO_DELAY_DEFAULT_MS,
          "réveil : le poste sonne quand même, retardé pour tomber avec l'enceinte");
    mode_now = APP_RADIO;
    btctl_tick();
    CHECK(out_muted, "réveil fini : le poste se tait de nouveau");
    timer_rings = true;
    btctl_tick();
    CHECK(!out_muted && out_duo == DUO_OFF, "minuteur : le poste sonne quand même, comme pour un réveil");
    timer_rings = false;
    btctl_tick();
    CHECK(out_muted, "minuteur arrêté : le poste se tait de nouveau");
    settings.spk_duo = DUO_BOTH;
    btctl_tick();
    CHECK(!out_muted && spk_fed && out_duo == DUO_BOTH && out_delay == DUO_DELAY_DEFAULT_MS,
          "« le poste joue aussi » : les deux jouent, le poste retardé de la valeur d'origine");
    duoctl_set_delay(385);       /* comme le curseur de « Poste et enceinte » : va au profil de cette enceinte */
    btctl_tick();
    CHECK(out_delay == 385 && out_duo == DUO_BOTH, "le retard réglé à l'écran est appliqué aussitôt");
    int calls = duo_calls;
    for (int i = 0; i < 50; i++)
        btctl_tick();
    CHECK(duo_calls == calls, "rien n'est redit à la sortie audio tant que rien ne change");
    settings.spk_duo = DUO_LEFT;
    btctl_tick();
    CHECK(!out_muted && out_duo == DUO_LEFT && out_delay == 385, "stéréo, poste à gauche");
    settings.spk_duo = DUO_RIGHT;
    btctl_tick();
    CHECK(!out_muted && out_duo == DUO_RIGHT, "stéréo, poste à droite");
    ev("SPK LOST");
    btctl_tick();
    CHECK(!out_muted && !spk_fed && out_duo == DUO_OFF && out_delay == 0,
          "enceinte perdue : le poste joue seul, les deux voies, sans retard");
    ev("SPK ON 00:11:22:33:44:55");
    btctl_tick();
    CHECK(!out_muted && out_duo == DUO_RIGHT && out_delay == 385, "enceinte revenue : le partage et le retard reviennent");
    btctl_link(false);
    btctl_tick();
    CHECK(!out_muted && out_duo == DUO_OFF && out_delay == 0, "liaison avec le module perdue : le poste joue seul");

    /* --- Volume propre de l'enceinte, mis à son maximum par le module (0.17.1) */
    printf("radio : volume propre de l'enceinte\n");
    btctl_link(true);
    ev("MODE DUAL");
    ev("SPK ON 00:11:22:33:44:55");
    ev("SPK NAME Salon");
    btctl_tick();
    CHECK(!tap_full, "enceinte reliée, volume pas encore dit : inconnu");
    ev("SPK VOL 127");
    btctl_tick();
    CHECK(tap_full && s.speaker == BTCTL_SPK_ON, "« SPK VOL 127 » : elle est à son maximum");
    ev("MODE DUAL");
    ev("SPK ON 00:11:22:33:44:55");
    ev("SPK NAME Salon");
    btctl_tick();
    CHECK(!tap_full, "état redit sans volume (enceinte qui ne se règle pas) : inconnu");
    ev("SPK VOL 123");
    btctl_tick();
    CHECK(tap_full, "au cran près : 123 vaut le maximum");
    ev("SPK VOL 60");
    btctl_tick();
    CHECK(!tap_full, "elle n'a pris que 60 : pas son maximum");
    static const char *const gone[] = {"SPK LOST", "SPK WAIT 00:11:22:33:44:55", "SPK OFF", "SPK FAIL 04", "MODE OFF",
                                       "SPK CONNECTING 00:11:22:33:44:55"};
    for (unsigned i = 0; i < sizeof gone / sizeof gone[0]; i++) {
        ev("SPK ON 00:11:22:33:44:55");
        ev("SPK VOL 127");
        btctl_tick();
        bool was = tap_full;
        ev(gone[i]);
        btctl_tick();
        bool off = !tap_full;
        ev("SPK ON 00:11:22:33:44:55");
        btctl_tick();
        CHECK(was && off && !tap_full, gone[i]);
    }
    ev("SPK VOL 127");
    btctl_link(false);
    btctl_link(true);
    ev("SPK ON 00:11:22:33:44:55");
    btctl_tick();
    CHECK(!tap_full, "liaison avec le module perdue : à redire");

    printf("%s\n", fails ? "ÉCHEC" : "radio : tout passe");
    return fails ? 1 : 0;
}
