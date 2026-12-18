#include "amp.h"

static void (*do_enable)(bool on);
static void (*do_gate)(bool open);
static amp_state_t state;
static uint32_t since;        /* entrée dans l'état, ou dernier besoin en AMP_ON */
static uint32_t hold_until;
static bool holding;

void amp_init(void (*enable)(bool on), void (*gate)(bool open))
{
    do_enable = enable;
    do_gate = gate;
    state = AMP_OFF;
    holding = false;
    do_gate(false);
    do_enable(false);
}

void amp_hold(uint32_t now_ms, uint32_t ms)
{
    hold_until = now_ms + ms;
    holding = true;
}

void amp_off_now(void)
{
    if (!do_enable)
        return;
    do_gate(false);
    do_enable(false);
    state = AMP_OFF;
    holding = false;
}

amp_state_t amp_state(void)
{
    return state;
}

void amp_poll(uint32_t now_ms, bool want)
{
    if (!do_enable)
        return;
    if (holding && (int32_t)(hold_until - now_ms) <= 0)
        holding = false;
    want = want || holding;
    switch (state) {
    case AMP_OFF:
        if (want) {
            do_gate(false);         /* le son reste coupé pendant que le 12 V monte */
            do_enable(true);
            since = now_ms;
            state = AMP_STARTING;
        }
        break;
    case AMP_STARTING:
        if (now_ms - since >= AMP_START_MS) {
            /* On va toujours au bout du démarrage : couper un ampli à mi-montée ne gagne rien */
            do_gate(true);
            since = now_ms;
            state = AMP_ON;
        }
        break;
    case AMP_ON:
        if (want) {
            since = now_ms;
        } else if (now_ms - since >= AMP_LINGER_MS) {
            do_gate(false);
            since = now_ms;
            state = AMP_STOPPING;
        }
        break;
    case AMP_STOPPING:
        if (want) {
            do_gate(true);          /* le 12 V n'a pas été coupé : le son revient tout de suite */
            since = now_ms;
            state = AMP_ON;
        } else if (now_ms - since >= AMP_FADE_MS) {
            do_enable(false);
            state = AMP_OFF;
        }
        break;
    }
}
