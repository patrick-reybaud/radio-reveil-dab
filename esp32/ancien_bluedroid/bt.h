/* Bluetooth classique : mise en route, visibilité, recherche d'appareils. */
#pragma once

#include <stdbool.h>

/* Exécute une commande de la radio (« BT ON », « SCAN ON »…). Retourne false si elle est inconnue. */
bool bt_command(const char *cmd);

/* Le Bluetooth est-il allumé ? */
bool bt_is_on(void);

/* Le modem envoie-t-il le son de la radio à une enceinte (rôle émetteur) ? */
bool bt_is_source(void);

/* Diagnostic : écrit dans les traces le son fourni à l'enceinte depuis le dernier appel */
void bt_source_stats_log(void);
