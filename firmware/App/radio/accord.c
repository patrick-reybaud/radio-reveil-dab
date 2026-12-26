#include "accord.h"

#include <string.h>

#include "c100.h"
#include "platform.h"

#define STEP_MS 50u
#define WAIT_ORDERS_MS 1000u
#define WAIT_ALONE_MS 5000u
#define MUTE_AFTER 5            /* états sans réponse, de suite */

accord_how_t accord_how(unsigned n)
{
    static const accord_how_t order[] = {ACCORD_ORDERS, ACCORD_ALONE, ACCORD_ORDERS, ACCORD_LISTEN};
    return order[(n - 1u) % 4u];
}

const char *accord_name(accord_how_t how)
{
    return how == ACCORD_ORDERS ? "ordres répétés" : how == ACCORD_ALONE ? "un ordre puis attente" : "écoute puis attente";
}

accord_result_t accord_wait(uint32_t ms, uint16_t cif, accord_idle_t idle, accord_info_t *info)
{
    static uint8_t fic[C100_FIC_LEN];
    c100_status_t cs;
    uint32_t t0 = platform_millis();
    unsigned blocks = 0, silent = 0;
    uint32_t msc0 = 0xFFFFFFFFu;    /* MSC déjà en attente au début */
    bool drained = false;
    for (;;) {
        if (!c100_status(&cs)) {
            if (++silent >= MUTE_AFTER)
                return ACCORD_MUTE;
        } else {
            silent = 0;
            info->signal = cs.signal;
            if (msc0 == 0xFFFFFFFFu)
                msc0 = cs.msc;
            if (cif && cs.msc >= msc0 + 2u * cif)
                return ACCORD_LOCKED;
            /* le premier passage vide ce qui restait d'un accord précédent ; ensuite, deux blocs de FIC
             * arrivés (un toutes les 96 ms) : il est calé */
            while (cs.fic >= C100_FIC_LEN && c100_read_fic(fic)) {
                cs.fic = (uint16_t)(cs.fic - C100_FIC_LEN);
                if (drained && ++blocks >= 2)
                    return ACCORD_LOCKED;
            }
            drained = true;
        }
        if (platform_millis() - t0 >= ms)
            return ACCORD_NOTHING;
        if (idle(STEP_MS))
            return ACCORD_CANCELLED;
    }
}

accord_result_t accord_try(uint32_t khz, uint16_t bitrate, uint8_t subch, accord_how_t how, accord_idle_t idle,
                           accord_info_t *info)
{
    uint32_t t0 = platform_millis();
    uint16_t cif = (uint16_t)(bitrate * 3u);
    accord_result_t r = ACCORD_NOTHING;
    memset(info, 0, sizeof *info);
    info->how = how;
    if (how == ACCORD_LISTEN) {
        if (c100_start_audio(khz, bitrate, subch))
            r = accord_wait(WAIT_ALONE_MS, cif, idle, info);
        info->waited = r == ACCORD_LOCKED;
    } else {
        bool locked = c100_tune(khz, how == ACCORD_ORDERS ? 10 : 1);
        info->orders_ms = platform_millis() - t0;
        c100_tune_reply(info->reply);
        if (locked) {
            r = ACCORD_LOCKED;
        } else {
            r = accord_wait(how == ACCORD_ORDERS ? WAIT_ORDERS_MS : WAIT_ALONE_MS, 0, idle, info);
            info->waited = r == ACCORD_LOCKED;
        }
        if (r == ACCORD_LOCKED && !c100_start_audio(khz, bitrate, subch))
            r = ACCORD_NOTHING;
    }
    info->ms = platform_millis() - t0;
    return r;
}
