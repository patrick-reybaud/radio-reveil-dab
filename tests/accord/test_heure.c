/* Remise à l'heure de nuit : le vrai do_time_sync() de radio.c et le vrai accord.c, récepteur simulé.
 *
 * Le récepteur est calé mais répond « non » aux ordres (journal du 26/12/2026) : il faut aller jusqu'à
 * l'écoute. Une recherche de stations annulée dans la journée laisse scan_cancel à vrai : la remise à
 * l'heure ne doit pas s'arrêter pour cela, seulement pour une commande. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "accord.h"
#include "c100.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); } } while (0)

typedef uint32_t TickType_t;
#define pdMS_TO_TICKS(ms) (ms)
typedef enum { RADIO_OFF, RADIO_TUNING } radio_state_t;
typedef struct { uint16_t last_sid; } settings_t;
typedef struct { uint32_t khz; uint16_t bitrate; uint8_t subch; } station_t;
#define LOG(tag, ...) (void)snprintf(last, sizeof last, __VA_ARGS__)
#define LOGW LOG
static char last[256];

static uint32_t now, since, fic_at, last_time_seq, command_at;
static int64_t last_utc, synced;
static bool streaming, off, says_yes, locked;
static uint32_t fic_bytes;
static volatile bool scan_cancel;
static int cmdq, ens;

static void pass(uint32_t ms)
{
    now += ms;
    if (!(locked || (streaming && now - since >= 1850)))
        fic_at = now;
    for (; now - fic_at >= 96; fic_at += 96)
        if (fic_bytes < 4 * C100_FIC_LEN)
            fic_bytes += C100_FIC_LEN;
}
uint32_t platform_millis(void) { return now; }
static TickType_t xTaskGetTickCount(void) { return now; }
static void vTaskDelay(TickType_t t) { pass(t); }
static void usb_wait(uint32_t ms) { pass(ms); }
static unsigned uxQueueMessagesWaiting(int q) { (void)q; return command_at && now >= command_at; }
static const settings_t *settings_get(void) { static const settings_t s = {1}; return &s; }
static const station_t st0 = {197648, 88, 8};
static const station_t *stations_find(uint16_t sid) { (void)sid; return &st0; }
static const station_t *stations_get(int i) { (void)i; return &st0; }
static int stations_count(void) { return 1; }
static const char *dab_channel_name(uint32_t khz) { (void)khz; return "8B"; }
static bool dongle_on(void) { return true; }
static void dongle_off(void) { off = true; }
static void set_state(radio_state_t s) { (void)s; }
static void dab_fic_init(int *e) { (void)e; }
static int64_t clock_last_dab_sync(void) { return synced; }

bool c100_tune(uint32_t khz, int attempts)
{
    (void)khz, (void)attempts;
    streaming = false;
    pass(1000);
    return locked = says_yes;
}
void c100_tune_reply(uint8_t out[4]) { memset(out, 0, 4); }
bool c100_start_audio(uint32_t khz, uint16_t bitrate, uint8_t subch)
{
    (void)khz, (void)bitrate, (void)subch;
    streaming = true, since = now;
    return true;
}
bool c100_status(c100_status_t *st)
{
    pass(2);
    *st = (c100_status_t){.fic = (uint16_t)fic_bytes, .signal = 70};
    return true;
}
bool c100_read_fic(uint8_t *fic) { (void)fic; fic_bytes -= C100_FIC_LEN; return true; }
int c100_read_msc(uint8_t *out, uint16_t n) { (void)out, (void)n; return 0; }
/* l'heure passe une fois par minute dans le FIC */
static void read_fic_if_ready(const c100_status_t *cs)
{
    if (cs->fic >= C100_FIC_LEN)
        fic_bytes -= C100_FIC_LEN;
    if (now % 60000 < 200)
        synced++;
}

#include "heure.inc"

static void night(bool order_yes, bool cancelled, uint32_t cmd_ms)
{
    now = 1000, fic_at = now, synced = 0, fic_bytes = 0, streaming = locked = off = false;
    says_yes = order_yes, scan_cancel = cancelled, command_at = cmd_ms ? now + cmd_ms : 0;
    do_time_sync();
}

int main(void)
{
    night(true, false, 0);
    CHECK(synced && off && strstr(last, "faite"));
    night(false, false, 0);
    CHECK(synced && off && strstr(last, "faite"));
    night(false, true, 0);                      /* recherche annulée dans la journée */
    CHECK(synced && off && strstr(last, "faite"));
    night(false, false, 1500);                  /* une commande arrive : on lui laisse la place */
    CHECK(!synced && off && now < 3000);
    printf("remise à l'heure : %d contrôles, %d échec(s)\n", checks, fails);
    return fails != 0;
}
