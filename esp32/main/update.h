/* Mode mise à jour : Wi-Fi et page web pour mettre à jour le modem et la radio.
 *
 * La radio le lance par « UPDATE ON <clé> » : le modem redémarre sans Bluetooth et rejoint le
 * réseau Wi-Fi de la maison, celui qui se règle sur l'écran de la radio (wifi.c). Il n'ouvre pas de
 * réseau à lui. Sa page web, à l'adresse qu'il annonce à la radio, reçoit un fichier pour le modem
 * (écrit dans la zone de rechange, puis redémarrage) ou pour la radio (passé par la liaison SPI),
 * et la clé de l'Open API de Radio France. Chaque envoi doit porter la clé de la session, affichée
 * sur l'écran de la radio. « UPDATE OFF » redémarre le modem, qui revient au Bluetooth.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* À appeler au démarrage, une fois la liaison lancée. Retourne true si le modem a redémarré pour
 * entrer en mode mise à jour : le Bluetooth ne doit alors pas être allumé. */
bool update_boot(void);

/* Exécute une commande de la radio (« UPDATE … »). Retourne false si ce n'en est pas une. */
bool update_command(const char *cmd);

/* À appeler au démarrage, une fois la liaison lancée et avant d'allumer le Bluetooth. Retourne true
 * si la version qui tourne est à l'essai (elle vient d'être reçue) : le Bluetooth ne doit alors pas
 * être allumé, l'essai se déroule dans ce seul démarrage (trial.h). Elle est gardée si elle retrouve
 * GitHub ou si la page web est rouverte avec la clé ; sinon l'ancienne revient. */
bool update_trial_boot(void);

/* --- Page de configuration, hors mode mise à jour ---------------------------------------------- */

/* La page sert aussi hors mode mise à jour, Bluetooth allumé : on y dépose la clé Radio France et
 * les sons du réveil (sonscat.h), sans la clé de la session. La radio la demande par « WEB ON »
 * quand son onglet Wi-Fi est affiché (wifi.c). Lance le serveur s'il ne l'est pas ; le Wi-Fi doit
 * avoir été préparé (net_init) auparavant. */
bool update_web_start(void);
bool update_web_on(void);
/* Réponse de la radio au sujet de ses sons (« SON … »). false : ce n'en est pas une. */
bool update_sons_command(const char *cmd);
/* Un fichier arrive, par la page ou par GitHub : le Wi-Fi ne doit pas être coupé */
bool update_installing(void);

/* --- Pour la mise à jour par GitHub (majnet.c) ------------------------------------------------- */

/* Le mode mise à jour est-il en marche ? */
bool update_mode_on(void);

/* Donne exactement `n` octets du fichier ; false si la suite n'arrive pas */
typedef bool (*update_read_t)(void *ctx, uint8_t *buf, size_t n);
/* Installe un fichier lu par `rd` : celui du modem dans la zone de rechange (il reste à redémarrer,
 * update_restart), celui de la radio par la liaison. `sha256` et `version` : ceux de la fiche signée,
 * vérifiés avant que quoi que ce soit devienne installable ; NULL pour un envoi par la page. Retourne
 * NULL, ou la cause du refus, à afficher. Un seul fichier à la fois. */
const char *update_install_module(update_read_t rd, void *ctx, size_t total, const uint8_t *sha256, const char *version);
const char *update_install_radio(update_read_t rd, void *ctx, size_t total, const uint8_t *sha256, const char *version);
/* Redémarre le modem dans un instant, le temps que les réponses partent */
void update_restart(void);
/* La version à l'essai a refait tout le chemin d'une mise à jour par GitHub : elle peut être gardée */
void update_proved(void);
