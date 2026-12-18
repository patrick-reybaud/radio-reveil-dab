#include "cpugov.h"

void cpugov_init(cpugov_t *g)
{
    *g = (cpugov_t){.mhz = CPUGOV_SLOW_MHZ};
}

static void go(cpugov_t *g, uint16_t mhz)
{
    if (g->mhz != mhz)
        g->skip = true;
    g->mhz = mhz;
    g->high = 0;
    g->calm = 0;
}

uint16_t cpugov_step(cpugov_t *g, cpugov_mode_t mode, uint8_t load, bool touched)
{
    if (mode == CPUGOV_FAST) {
        go(g, CPUGOV_FAST_MHZ);
        return g->mhz;
    }
    if (mode == CPUGOV_SLOW) {
        go(g, CPUGOV_SLOW_MHZ);
        return g->mhz;
    }
    if (touched && mode != CPUGOV_QUIET) {
        go(g, CPUGOV_FAST_MHZ);         /* et le compte du calme repart de zéro */
        return g->mhz;
    }
    if (g->skip) {
        g->skip = false;
        return g->mhz;
    }
    if (g->mhz == CPUGOV_SLOW_MHZ) {
        if (load >= CPUGOV_LOAD_HIGH)
            g->high++;
        else
            g->high = 0;
        if (load >= CPUGOV_LOAD_NOW || g->high >= 2) {
            if (g->boosts < UINT16_MAX)
                g->boosts++;
            go(g, CPUGOV_FAST_MHZ);
        }
    } else {
        if (load <= CPUGOV_LOAD_CALM)
            g->calm++;
        else
            g->calm = 0;
        uint32_t hold_s = mode == CPUGOV_QUIET ? CPUGOV_HOLD_QUIET_S : CPUGOV_HOLD_S;
        if (g->calm >= hold_s * 1000u / CPUGOV_PERIOD_MS)
            go(g, CPUGOV_SLOW_MHZ);
    }
    return g->mhz;
}
