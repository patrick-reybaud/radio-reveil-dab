/* Déclaration d'un bug simulée : même API que sur la carte (bugctl.h), pour l'interface et les
 * captures. Le ticket « part » en six secondes et reçoit le numéro 42.
 *
 * SIM_BUG=jeton, wifi, refus, droit ou muet : l'envoi échoue pour cette cause ; envoi : il reste en
 * cours ; fait : un ticket vient d'être créé ; echec : le dernier envoi a échoué (pas de jeton).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL.h>

#include "bugctl.h"

static bugctl_status_t st;
static uint32_t t0;
static bool init;

static const char *mode(void)
{
    const char *m = getenv("SIM_BUG");
    return m ? m : "";
}

static void fail(const char *text)
{
    st.phase = BUGCTL_FAILED;
    snprintf(st.error, sizeof st.error, "%s", text);
    st.seq++;
}

static void step(const char *text, uint8_t percent)
{
    if (st.step == text)
        return;
    st.phase = BUGCTL_WORKING;
    st.step = text;
    st.percent = percent;
    st.seq++;
}

static void advance(void)
{
    if (!init) {
        init = true;
        if (!strcmp(mode(), "fait") || !strcmp(mode(), "echec") || !strcmp(mode(), "envoi")) {
            snprintf(st.title, sizeof st.title, "Le réveil n'a pas sonné ce matin");
            st.phase = BUGCTL_SENDING;
            t0 = SDL_GetTicks() - (strcmp(mode(), "envoi") ? 60000u : 2500u);
        }
    }
    if (st.phase != BUGCTL_SENDING && st.phase != BUGCTL_WORKING)
        return;
    uint32_t el = SDL_GetTicks() - t0;
    const char *m = mode();
    if (!strcmp(m, "envoi") && el > 2500)
        el = 2500;
    if (el < 500)
        return;
    if (!strcmp(m, "muet")) {
        if (el > 3000)
            fail("Le module sans fil ne répond pas.");
    } else if (!strcmp(m, "jeton") || !strcmp(m, "echec")) {
        fail("Le module n'a pas de jeton GitHub. Il se colle dans la page de configuration, section Bugs : "
             "son adresse est dans Réglages, onglet Wi-Fi.");
    } else if (el < 2000) {
        step("Connexion au réseau Wi-Fi…", 20);
    } else if (!strcmp(m, "wifi")) {
        fail("Le réseau Wi-Fi ne répond pas.");
    } else if (el < 3000) {
        step("Lecture du journal du poste…", 40);
    } else if (el < 4500) {
        step("Envoi du ticket à GitHub…", 60);
    } else if (!strcmp(m, "refus")) {
        fail("GitHub refuse le jeton : faux, expiré ou révoqué. Il se remplace dans la page de configuration, "
             "section Bugs.");
    } else if (!strcmp(m, "droit")) {
        fail("Le jeton GitHub n'a pas le droit de créer un ticket : il lui faut la permission « Issues » en "
             "écriture sur le dépôt.");
    } else if (el < 6000) {
        step("Envoi de la suite du journal…", 85);
    } else {
        st.phase = BUGCTL_DONE;
        st.number = 42;
        st.parts = 3;
        st.percent = 100;
        st.seq++;
    }
}

void bugctl_get(bugctl_status_t *out)
{
    advance();
    *out = st;
}

void bugctl_report(const char *title)
{
    advance();
    if (st.phase == BUGCTL_SENDING || st.phase == BUGCTL_WORKING)
        return;
    memset(&st.error, 0, sizeof st.error);
    snprintf(st.title, sizeof st.title, "%s", title);
    st.phase = BUGCTL_SENDING;
    st.step = "Envoi du titre au module…";
    st.percent = 5;
    st.number = 0;
    st.seq++;
    t0 = SDL_GetTicks();
}

void bugctl_clear(void)
{
    if (st.phase == BUGCTL_DONE || st.phase == BUGCTL_FAILED) {
        st.phase = BUGCTL_IDLE;
        st.seq++;
    }
}
