/* Écoute en replay : listes d'émissions et fichiers audio de Radio France, par le Wi-Fi.
 *
 * La radio demande, le modem va chercher et répond par les canaux de données de la liaison :
 * le texte des listes d'un côté, le MP3 de l'émission de l'autre, sans le décoder. Rien n'est
 * enregistré. Commandes et format des listes : README.md.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

void replay_init(void);

/* Exécute une commande de la radio (« RP … »). Retourne false si ce n'en est pas une. */
bool replay_command(const char *cmd);

/* Clé de l'Open API de Radio France, collée dans la page web du mode mise à jour (update.c). Une
 * chaîne vide l'efface. replay_key_check() demande à Radio France si elle est acceptée, sans
 * attendre la réponse ; replay_key_text() dit où on en est, pour la page. */
bool replay_key_present(void);
bool replay_key_set(const char *key);
void replay_key_check(void);
const char *replay_key_text(void);

/* Le Wi-Fi va être allumé pour autre chose qu'une écoute (recherche de réseaux, essai du réseau
 * choisi) : il sera coupé comme après une écoute, deux minutes après le dernier usage.
 * replay_net_watch() lance cette surveillance et s'appelle de la tâche des commandes, comme
 * replay_command() ; replay_net_used() redonne ces deux minutes, de n'importe quelle tâche. */
void replay_net_watch(void);
void replay_net_used(void);
/* Page de configuration ouverte (update.c) : le Wi-Fi n'est pas coupé avant `ms`, même sans écoute.
 * Après replay_net_watch(), de n'importe quelle tâche. La mise en veille de la radio (« RP OFF »)
 * le coupe quand même. */
void replay_net_hold(uint32_t ms);
/* Millisecondes pendant lesquelles la page garde encore le Wi-Fi allumé ; 0 : elle ne le garde pas */
uint32_t replay_net_hold_left(void);
