/* Mise à jour par GitHub : le module lit la dernière version publiée, en vérifie la signature, puis
 * télécharge et installe les fichiers.
 *
 * C'est la radio qui décide (firmware/App/bt/majauto.c) ; le module exécute, une demande à la fois :
 *
 *   MAJ CHECK            quelles versions sont publiées ? Le Wi-Fi s'allume comme pour le replay.
 *                        → « MAJ R <version> <taille> », « MAJ M <version> <taille> », la note en
 *                          morceaux (« MAJ N= … », « MAJ N+ … »), puis « MAJ OK »
 *   MAJ GET M            installe la version publiée du module, si elle est plus récente
 *                        → « MAJ P <pour cent> », puis « MAJ DONE M », et le module redémarre
 *   MAJ GET R <version>  passe à la radio sa version publiée, si elle est plus récente que celle-ci
 *                        → les messages « FILE … » habituels
 *
 * ou « MAJ ERR <cause> » : NOWIFI, WIFI, NET, NONE, FICHE, SIGN, OLD, FILE, RADIO, BUSY, MODE.
 * « MAJ GET » ne vaut qu'en mode mise à jour (update.h) : le module y tourne sans Bluetooth.
 *
 * Rien n'est installé sans une fiche signée (majfiche.h) ni sans que l'empreinte du fichier reçu soit
 * la sienne. Une version plus ancienne est refusée : republier une vieille fiche ne sert à rien.
 */
#pragma once

#include <stdbool.h>

/* Exécute une commande de la radio (« MAJ … »). Retourne false si ce n'en est pas une. */
bool majnet_command(const char *cmd);

/* Version à l'essai (update.c), en mode mise à jour et reliée au Wi-Fi : refait tout le chemin d'une
 * mise à jour, jusqu'au début du fichier de la radio, sans rien installer. S'il aboutit, cette
 * version saura recevoir la suivante : update_proved() est appelée. Sans effet si une demande est en
 * cours. */
void majnet_prove(void);

/* Exécute `fn(arg)` dans la tâche des mises à jour, dont la pile porte une connexion chiffrée à GitHub :
 * la déclaration d'un bug s'en sert (bug.c) plutôt que d'en créer une autre, la mémoire interne est
 * comptée. Une seule demande à la fois, recherche de mise à jour comprise : false si la tâche est
 * prise, ou ne peut pas être créée ; `fn` n'est alors pas appelée. */
bool majnet_run(void (*fn)(void *arg), void *arg);
