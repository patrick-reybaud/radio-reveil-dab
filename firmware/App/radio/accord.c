#include "accord.h"

#include <string.h>

#include "c100.h"
#include "platform.h"

#define STEP_MS 50u
#define WAIT_LISTEN_MS 4000u    /* le son arrive en 1,9 s sur le poste : deux fois cela */
#define ORDERS_MAX 10u
#define DETECT_MS 500u          /* un ordre répond en 0,2 s quand il n'y a rien, en 1 s quand il y a un signal */
#define SIGNAL_SOME 2000u       /* chiffre du tuner sous lequel il reçoit quelque chose (8000 = rien) */
#define SIGNAL_ORDERS 3u        /* ordres sans suite malgré un signal : au-delà, l'écoute tranche */
#define MUTE_AFTER 5            /* états sans réponse, de suite */

static uint8_t buf[C100_FIC_LEN];

accord_how_t accord_how(unsigned n, bool tuned)
{
    static const accord_how_t next[] = {ACCORD_ORDER, ACCORD_ORDERS, ACCORD_LISTEN};
    if (n <= 1)
        return tuned ? ACCORD_LISTEN : ACCORD_ORDER;
    return next[(n - 2u) % 3u];
}

const char *accord_name(accord_how_t how)
{
    return how == ACCORD_LISTEN ? "écoute sans ordre" : how == ACCORD_ORDER ? "un ordre puis écoute" : "ordres répétés puis écoute";
}

/* Jette ce qui restait dans le récepteur d'une écoute précédente : c'est le son de l'ancienne station.
 * Rend ce qu'il n'a pas pu jeter. */
static uint32_t discard_msc(uint32_t left)
{
    while (left) {
        int got = c100_read_msc(buf, left < sizeof buf ? (uint16_t)left : (uint16_t)sizeof buf);
        if (got <= 0)
            break;
        left -= (uint32_t)got < left ? (uint32_t)got : left;
    }
    return left;
}

/* Attend que les données arrivent : le son si `cif` (octets par trame de 24 ms), sinon le FIC. Ce qui
 * restait d'avant dans les tampons du récepteur ne compte pas. */
static accord_result_t wait_data(uint32_t ms, uint16_t cif, accord_idle_t idle, accord_info_t *info)
{
    c100_status_t cs;
    uint32_t t0 = platform_millis(), old = 0;
    unsigned blocks = 0, silent = 0;
    bool first = true;
    for (;;) {
        if (!c100_status(&cs)) {
            if (++silent >= MUTE_AFTER)
                return ACCORD_MUTE;
        } else {
            silent = 0;
            info->signal = cs.signal;
            if (cif) {
                if (first)
                    old = discard_msc(cs.msc);
                else if (cs.msc >= old + 2u * cif)
                    return ACCORD_LOCKED;
            } else {
                /* deux blocs de FIC arrivés depuis le premier passage (un toutes les 96 ms) : il est calé */
                while (cs.fic >= C100_FIC_LEN && c100_read_fic(buf)) {
                    cs.fic = (uint16_t)(cs.fic - C100_FIC_LEN);
                    if (!first && ++blocks >= 2)
                        return ACCORD_LOCKED;
                }
            }
            first = false;
        }
        if (platform_millis() - t0 >= ms)
            return ACCORD_NOTHING;
        if (idle(STEP_MS))
            return ACCORD_CANCELLED;
    }
}

/* Des ordres un par un, en regardant entre deux si une commande attend et ce que lit le tuner */
static accord_result_t give_orders(uint32_t khz, unsigned max, accord_idle_t idle, accord_info_t *info)
{
    c100_status_t cs;
    unsigned seen = 0;
    for (unsigned i = 0; i < max; i++) {
        uint32_t t0 = platform_millis();
        bool locked = c100_tune(khz, 1);
        uint32_t took = platform_millis() - t0;
        info->orders++;
        info->orders_ms += took;
        c100_tune_reply(info->reply);
        if (locked) {
            info->detected = true;
            return ACCORD_LOCKED;
        }
        if (took >= DETECT_MS)
            info->detected = true;
        if (idle(1))
            return ACCORD_CANCELLED;
        if (!c100_status(&cs))
            break;                  /* c'est l'attente qui dira s'il est muet */
        info->signal = cs.signal;
        if (cs.signal < SIGNAL_SOME) {
            info->detected = true;
            if (++seen >= SIGNAL_ORDERS)
                break;
        }
    }
    return ACCORD_NOTHING;
}

accord_result_t accord_try(uint32_t khz, uint16_t bitrate, uint8_t subch, accord_how_t how, accord_idle_t idle,
                           accord_info_t *info)
{
    uint32_t t0 = platform_millis();
    accord_result_t said = ACCORD_NOTHING, r;
    memset(info, 0, sizeof *info);
    info->how = how;
    if (how != ACCORD_LISTEN)
        said = give_orders(khz, how == ACCORD_ORDERS ? ORDERS_MAX : 1, idle, info);
    if (said == ACCORD_CANCELLED) {
        r = said;
    } else {
        c100_start_audio(khz, bitrate, subch);
        r = wait_data(WAIT_LISTEN_MS, (uint16_t)(bitrate * 3u), idle, info);
    }
    info->waited = r == ACCORD_LOCKED && said != ACCORD_LOCKED;
    info->ms = platform_millis() - t0;
    return r;
}

accord_result_t accord_fic(uint32_t khz, uint16_t bitrate, uint8_t subch, unsigned orders, bool known,
                           accord_idle_t idle, accord_info_t *info)
{
    uint32_t t0 = platform_millis();
    memset(info, 0, sizeof *info);
    info->how = ACCORD_ORDERS;
    accord_result_t r = give_orders(khz, orders, idle, info);
    if (r == ACCORD_NOTHING && (known || info->detected)) {
        c100_start_audio(khz, bitrate, subch);
        r = wait_data(WAIT_LISTEN_MS, 0, idle, info);
        info->waited = r == ACCORD_LOCKED;
    }
    info->ms = platform_millis() - t0;
    return r;
}
