#include "touch.h"

#include "FreeRTOS.h"
#include "i2c_bus.h"
#include "log.h"
#include "stm32h747i_discovery.h"
#include "stm32h747i_discovery_ts.h"
#include "task.h"

#define SILENT_MS 1000u         /* sans réponse pendant ce temps : dit au journal */
#define STUCK_MS 60000u         /* doigt posé, immobile au point près, pendant ce temps : de même */

static uint32_t t_silent, t_moved;
static bool silent, lost, stuck;

static uint32_t ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* Une lecture. Le pilote lit d'abord le nombre de doigts, puis où est le premier, et ne dit rien quand la
 * première des deux échoue : il rend alors -1 comme nombre de doigts. */
static bool read_once(TS_State_t *st)
{
    return BSP_TS_GetState(0, st) == BSP_ERROR_NONE && st->TouchDetected <= 2u;
}

bool touch_get(bool *down, int32_t *x, int32_t *y)
{
    TS_State_t st = {0};
    i2c_bus_lock();
    bool ok = read_once(&st);
    if (i2c_bus_repair())       /* aussi quand la lecture a l'air bonne : ce qui est resté la décalait */
        ok = read_once(&st);
    i2c_bus_unlock();

    uint32_t now = ms();
    if (!ok) {
        if (!silent) {
            silent = true;
            t_silent = now;
        }
        if (!lost && now - t_silent >= SILENT_MS) {
            lost = true;
            LOGW("tactile", "ne répond plus");
        }
        return false;
    }
    if (lost)
        LOG("tactile", "répond de nouveau, après %lu s", (unsigned long)((now - t_silent) / 1000u));
    silent = lost = false;
    *down = st.TouchDetected != 0;
    if (!*down || *x != (int32_t)st.TouchX || *y != (int32_t)st.TouchY) {
        t_moved = now;
        if (stuck)
            LOG("tactile", "doigt levé ou déplacé");
        stuck = false;
    } else if (!stuck && now - t_moved >= STUCK_MS) {
        stuck = true;           /* une goutte, un reflet électrique : l'écran ne suit plus les vrais doigts */
        LOGW("tactile", "un doigt posé en %ld, %ld sans bouger depuis une minute", (long)*x, (long)*y);
    }
    if (*down) {
        *x = (int32_t)st.TouchX;
        *y = (int32_t)st.TouchY;
    }
    return true;
}
