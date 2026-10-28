#include "input.h"

#include "FreeRTOS.h"
#include "app.h"
#include "log.h"
#include "stm32h747i_discovery.h"
#include "task.h"
#include "ui.h"

#define LONG_PRESS_MS 3000
#define REPEAT_DELAY_MS 500
#define REPEAT_MS 150

static uint32_t joy_prev, joy_since, joy_repeat;
static bool wk_prev, wk_long_done, wk_ignore;
static uint32_t wk_since;

void input_init(void)
{
    BSP_JOY_Init(JOY1, JOY_MODE_GPIO, JOY_ALL);
    BSP_PB_Init(BUTTON_WAKEUP, BUTTON_MODE_GPIO);
    /* Bouton encore enfoncé au démarrage (il vient de sortir la carte de l'arrêt profond) :
     * son relâchement ne doit pas compter comme un appui court, qui rallumerait la radio. */
    wk_prev = wk_ignore = BSP_PB_GetState(BUTTON_WAKEUP) != 0;
}

void input_ignore_press(void)
{
    wk_ignore = true;
    wk_prev = true;
}

static int joy_key(uint32_t j)
{
    switch (j) {
    case JOY_UP:
        return UI_KEY_UP;
    case JOY_DOWN:
        return UI_KEY_DOWN;
    case JOY_LEFT:
        return UI_KEY_LEFT;
    case JOY_RIGHT:
        return UI_KEY_RIGHT;
    case JOY_SEL:
        return UI_KEY_ENTER;
    default:
        return -1;
    }
}

void input_poll(void)
{
    uint32_t now = xTaskGetTickCount();

    /* Joystick : un appui = une action ; haut/bas se répètent (volume) */
    uint32_t j = (uint32_t)BSP_JOY_GetState(JOY1, JOY_ALL);
    if (j != joy_prev) {
        joy_prev = j;
        joy_since = joy_repeat = now;
        if (j != JOY_NONE && joy_key(j) >= 0) {
            app_user_activity();
            ui_key(joy_key(j));
        }
    } else if ((j == JOY_UP || j == JOY_DOWN) && now - joy_since > REPEAT_DELAY_MS && now - joy_repeat > REPEAT_MS) {
        joy_repeat = now;
        ui_key(joy_key(j));
    }

    /* Wakeup : appui court au relâchement ; appui long (3 s) : arrêt profond (l'écran s'éteint
     * aussitôt, power.c attend le relâchement avant le Standby). Le relâchement qui suit un
     * appui long ne compte pas. */
    bool wk = BSP_PB_GetState(BUTTON_WAKEUP) != 0;
    if (wk_ignore) {
        if (!wk)
            wk_ignore = false;
    } else if (wk && !wk_prev) {
        wk_since = now;
        wk_long_done = false;
    } else if (wk && !wk_long_done && now - wk_since >= LONG_PRESS_MS) {
        wk_long_done = true;
        LOG("input", "Wakeup appui long : arrêt profond");
        app_deep_off();
    } else if (!wk && wk_prev && !wk_long_done && now - wk_since > 30) {
        app_user_activity();
        app_toggle();
    }
    wk_prev = wk;
}
