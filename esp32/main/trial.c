#include "trial.h"

void trial_begin(trial_t *t, uint32_t now_s)
{
    t->state = TRIAL_WAIT_LINK;
    t->since_s = now_s;
    t->why = "";
}

static trial_verdict_t refuse(trial_t *t, const char *why)
{
    t->state = TRIAL_OVER;
    t->why = why;
    return TRIAL_REFUSE;
}

static void enter(trial_t *t, trial_state_t s, uint32_t now_s)
{
    t->state = s;
    t->since_s = now_s;
}

trial_verdict_t trial_step(trial_t *t, uint32_t now_s, const trial_input_t *in)
{
    uint32_t waited = now_s - t->since_s;
    switch (t->state) {
    case TRIAL_WAIT_LINK:
        if (in->link_up)
            enter(t, TRIAL_WAIT_MODE, now_s);
        else if (waited >= TRIAL_LINK_S)
            return refuse(t, "pas de liaison avec la radio");
        break;
    case TRIAL_WAIT_MODE:
        if (in->mode_failed)
            return refuse(t, "le mode mise à jour ne démarre pas");
        if (in->off_asked)
            return refuse(t, "la radio n'est pas en mode mise à jour");
        if (in->mode_on)
            enter(t, TRIAL_WAIT_CLIENT, now_s);
        else if (waited >= TRIAL_MODE_S)
            return refuse(t, "la radio ne demande pas le mode mise à jour");
        break;
    case TRIAL_WAIT_CLIENT:
        /* La preuve l'emporte sur un arrêt du mode vu au même pas */
        if (in->client_ok && in->link_up) {
            t->state = TRIAL_OVER;
            return TRIAL_CONFIRM;
        }
        if (in->mode_failed)
            return refuse(t, "le mode mise à jour s'est arrêté");
        if (in->off_asked)
            return refuse(t, "mode arrêté avant que la page soit rouverte");
        if (waited >= TRIAL_CLIENT_S)
            return refuse(t, "personne n'a rouvert la page");
        break;
    case TRIAL_OVER:
        break;
    }
    return TRIAL_WAIT;
}
