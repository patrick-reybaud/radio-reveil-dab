/* Relance d'un récepteur absent du port USB : le vrai dongle_on() de radio.c, matériel simulé.
 *
 * Poste du 26/12/2026, 18:19 : la relance (5 V coupé, puis nouvel essai) s'arrêtait dès qu'une commande
 * attendait. L'utilisateur choisissait une autre station, donc elle n'allait jamais au bout. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); } } while (0)

typedef uint32_t TickType_t;
#define pdMS_TO_TICKS(ms) (ms)
typedef enum { RADIO_STARTING, RADIO_ERROR } radio_state_t;
static struct { uint8_t dongle_fw; char dongle_id[8]; } status;
#define LOCK()
#define UNLOCK()
#define LOG(tag, ...) (void)snprintf(last, sizeof last, __VA_ARGS__)
#define LOGW LOG
#define LOGE LOG
static char last[256];

static uint32_t now, on_since, stop_at, present_after;
static int needed, cuts;                /* mises sous tension nécessaires ; coupures faites */
static bool powered_, usb_started, dongle_ready, mute;
static radio_state_t state;

static TickType_t xTaskGetTickCount(void) { return now; }
static void set_state(radio_state_t s) { state = s; }
static void usb_host_init(void) { powered_ = true, on_since = now; }
static void usb_host_power(bool on) { powered_ = on; }
static void usb_host_shutdown(void) { powered_ = false, cuts++; }
static bool usb_host_attached(void) { return false; }
static void usb_host_diag(char *out, size_t n) { snprintf(out, n, "essai"); }
static bool c100_present(void) { return powered_ && cuts + 1 >= needed && now - on_since >= present_after; }
static bool c100_init(void) { return !mute; }
static uint8_t c100_fw(void) { return 10; }
static const char *c100_ident(void) { return "C2W"; }
static void pass(uint32_t ms);
static void vTaskDelay(TickType_t t) { pass(t); }
static void usb_wait(uint32_t ms) { pass(ms); }

#include "relance.inc"

static void pass(uint32_t ms)
{
    now += ms;
    if (stop_at && now >= stop_at)
        stop_asked = true;
}

static bool try_it(int power_ups, uint32_t after_ms, uint32_t stop_ms, bool silent)
{
    usb_started = dongle_ready = powered_ = stop_asked = false;
    needed = power_ups, present_after = after_ms, cuts = 0, mute = silent;
    stop_at = stop_ms ? now + stop_ms : 0;
    return dongle_on();
}

int main(void)
{
    uint32_t t0 = now;
    CHECK(try_it(1, 500, 0, false) && now - t0 < 1000 && cuts == 0);
    t0 = now;
    CHECK(try_it(2, 500, 0, false) && cuts == 1 && now - t0 > 20000 && now - t0 < 22000);   /* 15 s, 5 s, présent */
    CHECK(strstr(last, "n° 2"));
    t0 = now;
    CHECK(try_it(3, 500, 0, false) && cuts == 2 && now - t0 < 58000);
    t0 = now;
    CHECK(!try_it(9, 500, 0, false) && cuts == 2 && state == RADIO_ERROR && now - t0 < 71000);
    CHECK(strstr(last, "dongle absent"));
    t0 = now;
    CHECK(!try_it(1, 500, 0, true) && cuts == 2);                        /* branché mais muet : relancé aussi */
    t0 = now;
    CHECK(!try_it(9, 500, 17000, false) && now - t0 < 17100 && cuts == 1);   /* radio éteinte : arrêt immédiat */
    CHECK(strstr(last, "radio éteinte"));
    printf("relance du récepteur : %d contrôles, %d échec(s)\n", checks, fails);
    return fails != 0;
}
