/* Télécommande : la page de configuration pilote le poste et montre ce que montre son écran.
 *
 * La radio pousse son état par la liaison (messages « TEL … », firmware/App/bt/telctl.h) tant que la
 * page regarde ; ce fichier le garde et le rend en JSON. Lire l'état n'interroge donc pas la radio :
 * une salve sur la liaison par lecture brouillerait la réception du DAB+. La page dit seulement
 * qu'elle regarde encore (« TEL W » toutes les deux secondes, un message sans réponse), redemande
 * l'état en entier toutes les dix secondes (la radio a pu redémarrer), et la liste des stations
 * quand elle ne l'a pas.
 *
 * Une radio qui ne répond pas (version d'avant la 0.18.0, qui écrirait chacun de ces messages dans
 * son journal) n'en reçoit presque plus : l'état lui est redemandé une fois par minute, rien d'autre.
 *
 * Sans matériel : make -C tests/tel. */
#ifndef TELE_H
#define TELE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TELE_STATIONS 160           /* stations gardées au plus */
#define TELE_MEMORY (TELE_STATIONS * 36u)

/* Une fois, avant tout le reste : la mémoire de la liste des stations (TELE_MEMORY octets, externe sur
 * le module). Sans elle la télécommande marche, sans liste. */
void tele_init(void *memory, size_t size);

/* Commande venue de la radio. true : c'était un message « TEL ». */
bool tele_command(const char *cmd, uint32_t now_ms);

/* La page vient de lire l'état (`list` : elle veut aussi la liste des stations). Rend dans `msg` ce
 * qu'il faut dire à la radio maintenant, ou false s'il n'y a rien à dire ; à rappeler tant qu'elle
 * rend true. */
bool tele_due(uint32_t now_ms, bool list, char *msg, size_t size);

/* Ordre de la page : « ON », « OFF », « VOL 35 », « VOL+ », « VOL- », « P 3 », « NEXT », « PREV »,
 * « SID F201 », « STOP », « SNOOZE ». Rend le
 * message pour la radio ; false : ce n'est pas un ordre connu, rien n'est envoyé. */
bool tele_order(const char *body, char *msg, size_t size);

/* L'état en JSON, avec la liste des stations si `list` et qu'elle est complète. 0 : tampon trop petit. */
size_t tele_json(char *buf, size_t size, uint32_t now_ms, bool list);
#define TELE_JSON_MAX 12000u        /* de quoi tenir l'état, huit présélections et TELE_STATIONS stations */

#endif
