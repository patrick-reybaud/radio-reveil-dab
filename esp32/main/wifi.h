/* Réglage du Wi-Fi commandé par la radio : c'est sur son écran, et là seulement, que se choisit le
 * réseau de la maison. Le même réseau sert au replay et à la mise à jour sans fil.
 *
 * Commandes de la radio (les messages « WSET », qui portent le nom et le mot de passe, sont
 * décrits dans wcfg.h) et réponses du modem :
 *
 *   WSTAT          → « WCFG 1 <nom> » ou « WCFG 0 » (réseau enregistré), « WKEY 0|1 » (clé de
 *                    l'Open API présente), puis « NET STA <adresse> » (ou « UPDATE STA … ») si le
 *                    Wi-Fi est relié, « NET OFF » s'il est éteint
 *   WSCAN          → « WFOUND <dBm> <0|1 mot de passe> <nom> » par réseau trouvé, du plus fort au
 *                    plus faible, puis « WSCAN END <nombre> » ; « WSCAN ERR » en cas d'échec
 *   WSET …         → « WSET OK » puis « WCFG … », ou « WSET ERR <cause> » ; un réseau enregistré
 *                    est aussitôt essayé, comme par « WJOIN »
 *   WJOIN          → « WJOIN OK <adresse> » ou « WJOIN FAIL <PASS|ABSENT|AUTRE|AUCUN> »
 *
 * Hors mode mise à jour, le Wi-Fi allumé pour une recherche ou un essai s'éteint de lui-même,
 * comme après une écoute en replay.
 */
#pragma once

#include <stdbool.h>

/* Exécute une commande de la radio. Retourne false si ce n'en est pas une du Wi-Fi. */
bool wifi_command(const char *cmd);
