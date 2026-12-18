/* Mode mise à jour : Wi-Fi et page web pour mettre à jour le modem et la radio.
 *
 * La radio le lance par « UPDATE ON <clé> » : le modem redémarre sans Bluetooth, ouvre un point
 * d'accès Wi-Fi protégé par cette clé (affichée sur l'écran de la radio) et rejoint le réseau de
 * la maison s'il en connaît un. La page web reçoit un fichier pour le modem (écrit dans la zone de
 * rechange, puis redémarrage) ou pour la radio (passé par la liaison SPI). « UPDATE OFF »
 * redémarre le modem, qui revient au Bluetooth.
 */
#pragma once

#include <stdbool.h>

/* À appeler au démarrage, une fois la liaison lancée. Retourne true si le modem a redémarré pour
 * entrer en mode mise à jour : le Bluetooth ne doit alors pas être allumé. */
bool update_boot(void);

/* Exécute une commande de la radio (« UPDATE … », « WIFI … »). Retourne false si ce n'en est pas une. */
bool update_command(const char *cmd);

/* Après une mise à jour du modem : confirme la nouvelle version une fois la liaison avec la
 * radio rétablie, sinon revient à l'ancienne. Sans effet au démarrage ordinaire. */
void update_confirm_boot(void);
