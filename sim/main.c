/* Simulateur Mac du radio-réveil : fenêtre SDL 800×480, souris = tactile.
 *
 *   radio_sim                                  interactif
 *   radio_sim --screenshot <écran> <f.png>     capture sans fenêtre (voir ui_show_by_name)
 *
 * Variables de la capture : SIM_SID=F201 écoute cette station ; SIM_TIMER=<s> lance le minuteur ; SIM_TOAST=<texte> affiche une
 * notification ; SIM_LIVE=1 laisse la radio en direct (écran « radio », sinon en pause) ; SIM_TAP=x,y[;x,y…] touche l'écran puis
 * SIM_SHOTS=t1,t2,… (ms après le toucher) enregistre une série <f>_<t>.png au lieu d'une image.
 *
 * Clavier : flèches = joystick, Entrée = centre, W = bouton Wakeup (Maj+W = appui long),
 * R = déclencher le réveil 1, Échap = quitter.
 */
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "app.h"
#include "lvgl.h"
#include "platform.h"
#include "radio.h"
#include "sim.h"
#include "ui.h"

void ui_toast(const char *text);     /* ui_priv.h */

static lv_obj_t *dimmer;

static int key_watch(void *ud, SDL_Event *ev)
{
    (void)ud;
    if (ev->type != SDL_KEYDOWN)
        return 0;
    switch (ev->key.keysym.sym) {
    case SDLK_UP: ui_key(UI_KEY_UP); break;
    case SDLK_DOWN: ui_key(UI_KEY_DOWN); break;
    case SDLK_LEFT: ui_key(UI_KEY_LEFT); break;
    case SDLK_RIGHT: ui_key(UI_KEY_RIGHT); break;
    case SDLK_RETURN: ui_key(UI_KEY_ENTER); break;
    case SDLK_w:
        if (ev->key.repeat)
            break;
        app_user_activity();
        if (ev->key.keysym.mod & KMOD_SHIFT)
            app_deep_off();
        else
            app_toggle();
        break;
    case SDLK_r: app_ring_now(0); break;
    case SDLK_ESCAPE: exit(0);
    default: break;
    }
    return 0;
}

static void run_for(uint32_t ms)
{
    uint32_t end = platform_millis() + ms, next = platform_millis();
    while ((int32_t)(platform_millis() - end) < 0) {
        uint32_t now = platform_millis();
        if ((int32_t)(now - next) >= 0) {
            next = now + 50;
            app_tick();
            ui_tick();
        }
        lv_timer_handler();
        usleep(5000);
    }
}

/* --- Capture sans fenêtre ------------------------------------------------ */

static uint16_t fb[800 * 480] __attribute__((aligned(64)));
static lv_point_t tap_pt;
static lv_indev_state_t tap_state = LV_INDEV_STATE_RELEASED;

static void tap_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    data->point = tap_pt;
    data->state = tap_state;
}

static void flush_cb(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    (void)a;
    (void)px;
    lv_display_flush_ready(d);
}

static int save_png(const char *path)
{
    char bmp[600];
    snprintf(bmp, sizeof(bmp), "%s.bmp", path);
    FILE *f = fopen(bmp, "wb");
    if (!f)
        return 1;
    const int w = 800, h = 480, row = w * 3, size = 54 + row * h;
    uint8_t hdr[54] = { 'B', 'M' };
    hdr[2] = (uint8_t)size, hdr[3] = (uint8_t)(size >> 8), hdr[4] = (uint8_t)(size >> 16);
    hdr[10] = 54, hdr[14] = 40;
    hdr[18] = (uint8_t)w, hdr[19] = (uint8_t)(w >> 8);
    hdr[22] = (uint8_t)h, hdr[23] = (uint8_t)(h >> 8);
    hdr[26] = 1, hdr[28] = 24;
    fwrite(hdr, 1, 54, f);
    for (int y = h - 1; y >= 0; y--) {
        for (int x = 0; x < w; x++) {
            uint16_t c = fb[y * w + x];
            uint8_t px[3] = {
                (uint8_t)((c & 0x1F) << 3 | (c & 0x1F) >> 2),
                (uint8_t)((c >> 5 & 0x3F) << 2 | (c >> 5 & 0x3F) >> 4),
                (uint8_t)((c >> 11) << 3 | (c >> 11) >> 2),
            };
            fwrite(px, 1, 3, f);
        }
    }
    fclose(f);
    char cmd[1400];
    snprintf(cmd, sizeof(cmd), "sips -s format png '%s' --out '%s' >/dev/null && rm '%s'", bmp, path, bmp);
    return system(cmd);
}

static int screenshot(const char *name, const char *path)
{
    sim_verbose = false;
    radio_sim_fast(true);
    lv_display_t *d = lv_display_create(800, 480);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, fb, NULL, sizeof(fb), LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(d, flush_cb);
    lv_indev_t *touch = lv_indev_create();
    lv_indev_set_type(touch, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(touch, tap_read);

    app_init();
    radio_init();
    ui_init();
    if (getenv("SIM_TIMER"))        /* minuteur en marche (secondes) pour les captures */
        app_timer_start((uint32_t)atoi(getenv("SIM_TIMER")));
    if (strcmp(name, "standby") != 0) {
        app_radio_on();
        if (getenv("SIM_SID"))      /* station à écouter, en hexadécimal */
            app_play_station((uint16_t)strtol(getenv("SIM_SID"), NULL, 16));
        replay_sim_start();
        run_for(300);
    }
    if (!strcmp(name, "ringing"))
        app_ring_now(0);
    if (!strcmp(name, "scan_running")) {
        radio_scan_start(false);
        run_for(150);
        ui_show_by_name("scan");    /* l'écran reprend une recherche en cours */
    } else if (!ui_show_by_name(name)) {
        fprintf(stderr, "écran inconnu : %s\n", name);
        return 2;
    }
    if (!strcmp(name, "radio") && !getenv("SIM_LIVE")) {
        radio_pause();
        run_for(1200);
    }
    if (getenv("SIM_TOAST"))
        ui_toast(getenv("SIM_TOAST"));
    run_for(!strcmp(name, "timer_done") ? 1400 : 600);
    /* Touchers successifs « x,y;x,y… », séparés de 700 ms */
    for (const char *tap = getenv("SIM_TAP"); tap && sscanf(tap, "%d,%d", &tap_pt.x, &tap_pt.y) == 2;) {
        tap_state = LV_INDEV_STATE_PRESSED;
        run_for(120);
        tap_state = LV_INDEV_STATE_RELEASED;
        tap = strchr(tap, ';');
        if (tap || !getenv("SIM_SHOTS"))
            run_for(700);   /* une série d'images commence, elle, dès le relâchement */
        if (!tap)
            break;
        tap++;
    }
    const char *shots = getenv("SIM_SHOTS");
    if (shots) {
        char base[512];
        snprintf(base, sizeof(base), "%.*s", (int)(strlen(path) > 4 ? strlen(path) - 4 : strlen(path)), path);
        /* Images gardées en mémoire : la conversion en PNG est trop lente pour la cadence */
        enum { MAX_SHOTS = 64 };
        static uint16_t *frames[MAX_SHOTS];
        int ats[MAX_SHOTS], n = 0;
        uint32_t t0 = platform_millis();
        for (const char *p = shots; *p && n < MAX_SHOTS;) {
            int at = atoi(p);
            int32_t wait = (int32_t)(t0 + (uint32_t)at - platform_millis());
            run_for(wait > 0 ? (uint32_t)wait : 1);
            lv_refr_now(d);
            frames[n] = malloc(sizeof(fb));
            memcpy(frames[n], fb, sizeof(fb));
            ats[n++] = at;
            p = strchr(p, ',');
            if (!p)
                break;
            p++;
        }
        for (int i = 0; i < n; i++) {
            char out[600];
            snprintf(out, sizeof(out), "%s_%04d.png", base, ats[i]);
            memcpy(fb, frames[i], sizeof(fb));
            free(frames[i]);
            if (save_png(out))
                return 1;
        }
        return 0;
    }
    if (getenv("SIM_DEBUG")) {
        radio_status_t rs;
        radio_get_status(&rs);
        lv_mem_monitor_t mon;
        lv_mem_monitor(&mon);
        fprintf(stderr, "mémoire LVGL : %u o utilisés, pic %u o, fragmentation %u %%\n",
                (unsigned)(mon.total_size - mon.free_size), (unsigned)mon.max_used, mon.frag_pct);
        fprintf(stderr, "état %d pause %d retard %u signal %u sid %04X\n", rs.state, rs.paused,
                (unsigned)rs.delay_s, rs.signal, rs.sid);
    }
    lv_refr_now(d);
    return save_png(path);
}

int main(int argc, char **argv)
{
    lv_init();
    lv_tick_set_cb(platform_millis);

    if (argc == 4 && !strcmp(argv[1], "--screenshot"))
        return screenshot(argv[2], argv[3]);

    lv_display_t *disp = lv_sdl_window_create(800, 480);
    lv_sdl_window_set_title(disp, "Radio-réveil — simulateur");
    lv_sdl_mouse_create();
    SDL_AddEventWatch(key_watch, NULL);

    app_init();
    radio_init();
    ui_init();

    /* Simulation de l'éclairage : voile noir sur la couche système */
    dimmer = lv_obj_create(lv_layer_sys());
    lv_obj_remove_style_all(dimmer);
    lv_obj_set_size(dimmer, 800, 480);
    lv_obj_set_style_bg_color(dimmer, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(dimmer, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(dimmer, LV_OBJ_FLAG_CLICKABLE);

    uint32_t next = platform_millis();
    uint8_t shown_bl = 255;
    while (1) {
        uint32_t now = platform_millis();
        if ((int32_t)(now - next) >= 0) {
            next = now + 50;
            app_tick();
            ui_tick();
            uint8_t bl = sim_backlight();
            if (bl != shown_bl) {
                shown_bl = bl;
                lv_obj_set_style_bg_opa(dimmer, (lv_opa_t)((100 - bl) * 235 / 100), 0);
            }
        }
        uint32_t wait = lv_timer_handler();
        usleep((wait > 10 ? 10 : wait) * 1000);
    }
    return 0;
}
