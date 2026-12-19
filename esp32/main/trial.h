/* Mise à l'essai d'une nouvelle version du modem : la logique seule, sans ESP-IDF.
 *
 * Boîtier fermé, une version du modem ne se remplace que par elle-même : en allant chercher la
 * suivante sur GitHub (majnet.c), ou par sa page web. Elle n'est donc gardée que si l'un de ces deux
 * chemins marche encore : soit elle a relu la fiche signée et le début d'un fichier sur GitHub, soit
 * quelqu'un a pu rouvrir sa page, clé comprise. Dans les deux cas la liaison avec la radio et le Wi-Fi
 * ont servi. Tant que ce n'est pas fait, elle est « à l'essai » ; tout redémarrage, voulu ou non,
 * ramène l'ancienne (le chargeur de l'ESP32 s'en charge). L'essai se déroule donc en un seul
 * démarrage, sans Bluetooth :
 *
 *   1. attendre la liaison avec la radio ;
 *   2. attendre qu'elle demande le mode mise à jour (elle le redemande à chaque liaison rétablie
 *      tant que son mode est lancé) : le Wi-Fi et la page démarrent ;
 *   3. attendre la preuve : GitHub retrouvé, ou une requête de la page qui porte la clé.
 *
 * Refus si une étape dépasse son délai, si le mode ne démarre pas, ou si la radio arrête le mode
 * avant la preuve. Essai sur Mac : make -C tests/modem.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define TRIAL_LINK_S 90u       /* délai pour établir la liaison avec la radio */
#define TRIAL_MODE_S 20u       /* puis pour recevoir « UPDATE ON » */
#define TRIAL_CLIENT_S 1200u   /* puis pour la preuve, GitHub ou la page : 20 min */

typedef enum {
    TRIAL_WAIT_LINK,
    TRIAL_WAIT_MODE,
    TRIAL_WAIT_CLIENT,
    TRIAL_OVER,
} trial_state_t;

typedef enum {
    TRIAL_WAIT,       /* rien à décider encore */
    TRIAL_CONFIRM,    /* garder cette version */
    TRIAL_REFUSE,     /* remettre l'ancienne */
} trial_verdict_t;

/* Ce que l'essai observe à chaque pas */
typedef struct {
    bool link_up;       /* liaison avec la radio établie */
    bool mode_on;       /* mode mise à jour en marche : Wi-Fi démarré, page en ligne */
    bool mode_failed;   /* le mode a été demandé et n'a pas pu démarrer */
    bool off_asked;     /* la radio a arrêté le mode (« UPDATE OFF ») */
    bool client_ok;     /* la preuve : GitHub retrouvé, ou une requête servie avec la bonne clé */
} trial_input_t;

typedef struct {
    trial_state_t state;
    uint32_t since_s;   /* entrée dans l'état courant */
    const char *why;    /* cause d'un refus, pour les traces */
} trial_t;

void trial_begin(trial_t *t, uint32_t now_s);
/* À appeler régulièrement. Une fois le verdict rendu, il ne change plus. */
trial_verdict_t trial_step(trial_t *t, uint32_t now_s, const trial_input_t *in);
