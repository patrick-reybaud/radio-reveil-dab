/* Mise à jour sans fil simulée : même API que sur la carte (fwupdate.h), pour l'interface et les
 * captures. Le module « démarre » en 2 s.
 *
 * SIM_MAJ=start, transfer, save, install, error, old, refused, essai ou module fige l'état affiché.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL.h>

#include "fwupdate.h"

static bool on;
static uint32_t t0;

void fwupdate_mode(bool want)
{
    on = want;
    t0 = SDL_GetTicks();
}

void fwupdate_modem_revert(void)
{
}

void fwupdate_get(fwupdate_info_t *i)
{
    const char *force = getenv("SIM_MAJ");
    memset(i, 0, sizeof *i);
    i->can_revert = true;
    if (!on)
        return;
    i->phase = SDL_GetTicks() - t0 > 2000 || force ? FWUP_READY : FWUP_STARTING;
    snprintf(i->key, sizeof i->key, "4071825396");
    snprintf(i->ssid, sizeof i->ssid, "Tuner-1975");
    snprintf(i->ap_ip, sizeof i->ap_ip, "192.168.4.1");
    snprintf(i->lan_ip, sizeof i->lan_ip, "192.168.1.42");
    if (!force)
        return;
    if (!strcmp(force, "start")) {
        i->phase = FWUP_STARTING;
    } else if (!strcmp(force, "transfer")) {
        i->phase = FWUP_RECEIVING;
        i->percent = 42;
    } else if (!strcmp(force, "save")) {
        i->phase = FWUP_SAVING;
    } else if (!strcmp(force, "install")) {
        i->phase = FWUP_INSTALLING;
    } else if (!strcmp(force, "error")) {
        snprintf(i->error, sizeof i->error, "transfert interrompu");
    } else if (!strcmp(force, "essai")) {
        i->modem_trial = true;
    } else if (!strcmp(force, "module")) {
        snprintf(i->modem_new, sizeof i->modem_new, "0.6.0");
    } else if (!strcmp(force, "old")) {
        i->can_revert = false;
    } else if (!strcmp(force, "refused")) {
        i->result = FWUP_REFUSED;
        snprintf(i->result_version, sizeof i->result_version, "0.5.0");
    }
}
