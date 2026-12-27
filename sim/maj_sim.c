/* Mise à jour sans fil simulée : même API que sur la carte (fwupdate.h), pour l'interface et les
 * captures. Le module « démarre » en 2 s.
 *
 * SIM_MAJ=start, transfer, save, install, error, old, refused, essai ou module fige l'état affiché ;
 * nowifi et injoignable : le réseau de la maison manque ; ancien : module d'avant la version 0.7.0,
 * qui ouvre son propre réseau.
 *
 * Mises à jour par GitHub : la logique est la vraie (App/bt/majauto.c), face à un module simulé ici.
 * SIM_GITHUB=nouvelle : la radio 0.99.0 et le module 0.98.0 sont publiés ; module : lui seul ;
 * echec : GitHub injoignable ; refus : le module n'a pas gardé sa nouvelle version ; ancien : module
 * d'avant la version 0.8.0. Sans cette variable, rien de nouveau. Une installation va jusqu'au bout
 * en une vingtaine de secondes et s'arrête sur « l'écran va s'éteindre ».
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL.h>

#include "btlink.h"
#include "fwupdate.h"
#include "majauto.h"
#include "sim.h"

static bool on;
static uint32_t t0;

/* ---------------------------------------------------------------- le module, pour majauto.c */

#define PUB_RADIO "0.99.0"
#define PUB_MODULE "0.98.0"
static enum { M_NONE, M_CHECK, M_MODULE, M_REBOOT, M_PROOF, M_RADIO, M_SAVE, M_INSTALL } job;
static uint32_t job_t0;
static char module_version[12] = "0.17.0", was[12];
static bool module_up, module_new, module_refused;

static const char *gh(void)
{
    const char *v = getenv("SIM_GITHUB");
    return v ? v : "";
}

static void job_set(int j)
{
    job = j;
    job_t0 = SDL_GetTicks();
}

static void hello(void)
{
    char m[48];
    if (!strcmp(gh(), "ancien"))
        snprintf(module_version, sizeof module_version, "0.7.1");
    snprintf(m, sizeof m, "HELLO bt_modem %s cablage A", module_version);
    majauto_link(true);
    majauto_event(m);
}

bool btlink_send(const char *c)
{
    if (!strcmp(c, "MAJ CHECK"))
        job_set(M_CHECK);
    else if (!strcmp(c, "MAJ GET M"))
        job_set(M_MODULE);
    else if (!strncmp(c, "MAJ GET R", 9))
        job_set(M_RADIO);
    else if (!strncmp(c, "MIC ", 4))
        bt_sim_mic(c);          /* mesure par les micros du module (bt_sim.c) */
    return true;
}

bool fwupdate_busy(void)
{
    return false;
}

static void module_poll(void)
{
    uint32_t el = SDL_GetTicks() - job_t0;
    char m[48];
    static int told;
    if (!module_up) {
        module_up = true;
        hello();
    }
    switch (job) {
    case M_CHECK:
        if (el < 1500)
            return;
        job = M_NONE;
        if (!strcmp(gh(), "echec")) {
            majauto_event("MAJ ERR NET");
            return;
        }
        bool radio = !strcmp(gh(), "nouvelle"), module = radio || !strcmp(gh(), "module") || !strcmp(gh(), "refus");
        snprintf(m, sizeof m, "MAJ R %s 1140248", radio ? PUB_RADIO : "0.0.1");
        majauto_event(m);
        snprintf(m, sizeof m, "MAJ M %s 1335808", module ? PUB_MODULE : "0.0.1");
        majauto_event(m);
        majauto_event("MAJ N= Réveil plus doux, nouvelle page ");
        majauto_event("MAJ N+ des stations, et le replay qui ");
        majauto_event("MAJ N+ reprend là où on l'avait laissé.");
        majauto_event("MAJ OK");
        return;
    case M_MODULE:
        if (el < 5000) {
            int p = (int)(el / 250) * 5;
            if (p != told) {
                snprintf(m, sizeof m, "MAJ P %d", told = p);
                majauto_event(m);
            }
            return;
        }
        majauto_event("MAJ DONE M");
        majauto_link(false);
        snprintf(was, sizeof was, "%s", module_version);
        snprintf(module_version, sizeof module_version, PUB_MODULE);
        job_set(M_REBOOT);
        return;
    case M_REBOOT:
        if (el < 2500)
            return;
        hello();
        job_set(M_PROOF);
        return;
    case M_PROOF:
        if (el < 2500)
            return;
        job = M_NONE;
        if (!strcmp(gh(), "refus")) {
            snprintf(module_version, sizeof module_version, "%s", was);
            hello();
            module_refused = true;
        } else {
            module_new = true;
        }
        return;
    case M_RADIO:
        if (el > 8000)
            job_set(M_SAVE);
        return;
    case M_SAVE:
        if (el > 2000)
            job_set(M_INSTALL);
        return;
    default:
        return;
    }
}

/* ---------------------------------------------------------------- le mode, pour ui_maj.c */

void fwupdate_mode(bool want)
{
    on = want;
    t0 = SDL_GetTicks();
    if (!want)
        job = M_NONE;
    else
        module_new = module_refused = false;
}

void fwupdate_modem_revert(void)
{
}

void fwupdate_get(fwupdate_info_t *i)
{
    const char *force = getenv("SIM_MAJ");
    module_poll();
    memset(i, 0, sizeof *i);
    i->can_revert = true;
    if (!on)
        return;
    i->phase = SDL_GetTicks() - t0 > 2000 || force ? FWUP_READY : FWUP_STARTING;
    snprintf(i->key, sizeof i->key, "4071825396");
    snprintf(i->lan_ip, sizeof i->lan_ip, "192.168.1.42");
    i->lan_only = true;
    i->modem_refused = module_refused;
    if (module_new)
        snprintf(i->modem_new, sizeof i->modem_new, PUB_MODULE);
    uint32_t el = SDL_GetTicks() - job_t0;
    if (job == M_REBOOT) {
        i->phase = FWUP_STARTING;
    } else if (job == M_PROOF) {
        i->modem_trial = true;
    } else if (job == M_RADIO) {
        i->phase = el < 2000 ? FWUP_PREPARING : FWUP_RECEIVING;
        i->percent = el < 2000 ? 0 : (uint8_t)((el - 2000) * 100 / 6000 > 100 ? 100 : (el - 2000) * 100 / 6000);
    } else if (job == M_SAVE) {
        i->phase = FWUP_SAVING;
    } else if (job == M_INSTALL) {
        i->phase = FWUP_INSTALLING;
    }
    if (!force)
        return;
    if (!strcmp(force, "ancien")) {
        i->lan_only = false;
        snprintf(i->ssid, sizeof i->ssid, "Tuner-1975");
        snprintf(i->ap_ip, sizeof i->ap_ip, "192.168.4.1");
    } else if (!strcmp(force, "nowifi") || !strcmp(force, "injoignable")) {
        i->phase = FWUP_STARTING;
        i->lan_ip[0] = 0;
        i->no_wifi = force[0] == 'n';
        i->wifi_failed = force[0] == 'i';
    } else if (!strcmp(force, "start")) {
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
