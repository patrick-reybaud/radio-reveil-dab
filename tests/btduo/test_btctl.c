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
#include "btspk.h"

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

app_mode_t app_mode(void)
{
    return APP_RADIO;
}

void audio_out_mute_internal(bool mute)
{
    (void)mute;
}

void btspk_enable(bool en)
{
    (void)en;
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

    printf("%s\n", fails ? "ÉCHEC" : "radio : tout passe");
    return fails ? 1 : 0;
}
