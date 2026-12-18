/* Écoute en replay : listes d'émissions et fichiers audio de Radio France, par le Wi-Fi.
 *
 * La radio demande, le modem va chercher et répond par les canaux de données de la liaison :
 * le texte des listes d'un côté, le MP3 de l'émission de l'autre, sans le décoder. Rien n'est
 * enregistré. Commandes et format des listes : README.md.
 */
#pragma once

#include <stdbool.h>

void replay_init(void);

/* Exécute une commande de la radio (« RP … »). Retourne false si ce n'en est pas une. */
bool replay_command(const char *cmd);
