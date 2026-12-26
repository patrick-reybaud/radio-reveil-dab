/* Déclarer un bug : le bouton de Réglages › Infos de la radio donne un titre, le module en fait un
 * ticket sur GitHub, dans le dépôt du poste, avec l'état et le journal du poste. Un flux de travail du
 * dépôt (.github/workflows/bug-du-poste.yml) prévient alors son propriétaire par courriel.
 *
 * Commandes de la radio (le titre arrive en plusieurs messages : bugcat.h) et réponses du module :
 *
 *   BUG T … / BUG + … / BUG GO <n> <crc>
 *       → « BUG OK » : titre reçu en entier, le travail commence ; puis ce qu'il fait,
 *         « BUG P WIFI », « BUG P JOURNAL », « BUG P ENVOI », « BUG P SUITE <k> <n> » ; puis
 *         « BUG DONE <numéro du ticket> <messages envoyés> <CRC du titre> » (numéro 0 : ticket créé, mais
 *         GitHub n'a pas rendu son numéro)
 *       → ou « BUG ERR <cause> » : INCOMPLET (un message du titre s'est perdu : à renvoyer), TITRE,
 *         BUSY, MEM, JETON (pas de jeton), NOWIFI, WIFI, NET (GitHub injoignable), REFUS (jeton
 *         refusé), DROIT (jeton sans le droit de créer un ticket), GITHUB <statut HTTP>
 *
 * Le ticket porte les 56 derniers Ko du journal ; jusqu'à trois commentaires portent la suite, plus
 * ancienne, 60 Ko chacun (un message de ticket ne dépasse pas 65 536 caractères). Le dépôt est public,
 * donc le ticket aussi : la fin des adresses MAC, les noms de réseaux Wi-Fi et d'appareils Bluetooth,
 * les titres joués depuis un téléphone y sont masqués (bugcat.h). Le journal ne contient ni mot de
 * passe ni clé.
 *
 * Créer un ticket demande un jeton d'accès GitHub. Le micrologiciel est publié : le jeton n'y est
 * donc pas, il se colle une fois dans la page de configuration (update.c) et reste dans la mémoire
 * des réglages. Il suffit d'un jeton limité à ce dépôt, avec la seule permission « Issues » en
 * écriture. Il n'est jamais rendu, ni écrit dans les traces.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Le dépôt est dans le micrologiciel, comme pour les mises à jour (majnet.c) */
#ifndef BUG_DEPOT
#define BUG_DEPOT "patrick-reybaud/radio-reveil-dab"
#endif

/* Exécute une commande de la radio (« BUG … »). Retourne false si ce n'en est pas une. */
bool bug_command(const char *cmd);
/* Un ticket est en route vers GitHub : le Wi-Fi ne doit pas être coupé (update_installing) */
bool bug_busy(void);

/* Jeton GitHub, collé dans la page de configuration. Une chaîne vide l'efface. bug_token_check()
 * demande à GitHub s'il permet de créer un ticket, sans en créer et sans attendre la réponse ;
 * bug_token_text() dit où on en est, pour la page. */
bool bug_token_present(void);
bool bug_token_set(const char *token);
void bug_token_check(void);
const char *bug_token_text(void);
/* Numéro du dernier ticket créé par ce poste, 0 s'il n'y en a pas */
uint32_t bug_last_number(void);
