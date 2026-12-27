/* Télécommande : le poste piloté depuis la page de configuration du module, qui montre aussi ce que
 * montre l'écran pour l'essentiel (marche ou veille, ce qui s'écoute, le texte, le volume).
 *
 * Messages du module (événements), un ordre par message :
 *   TEL ?            l'état en entier, maintenant, puis chaque changement pendant les cinq secondes qui suivent
 *   TEL W            la page regarde toujours : cinq secondes de plus, sans rien redire. Le module l'envoie
 *                    tant que la page est ouverte ; la radio ne parle pas dans le vide.
 *   TEL ON | OFF     marche, veille
 *   TEL STOP         arrête le réveil ou le minuteur qui sonne
 *                    (tant qu'un réveil sonne, seuls STOP et SNOOZE sont suivis, comme à l'écran : le
 *                    réveil a son propre volume, celui de l'écoute ne s'entendrait pas)
 *   TEL SNOOZE       réveil qui sonne : rappel plus tard
 *   TEL VOL <0-100>  volume d'écoute (borné par le volume maximal des réglages ; entre zéro et le seuil de
 *                    coupure de l'ampli il n'y a pas de volume : la radio prend le plus proche des deux)
 *   TEL VOL+ | VOL-  un cran de plus ou de moins, comme à la molette : le seuil de l'ampli est un cran
 *   TEL P <1-8>      présélection
 *   TEL NEXT | PREV  station DAB+ suivante ou précédente de la liste
 *   TEL SID <hex>    cette station DAB+
 *   TEL LIST         les présélections et la liste des stations
 * Réponses de la radio (commandes) :
 *   TEL E <mode> <volume> <maxi> <source> <sid hex> <stations> <signature hex>
 *                    mode 0 veille, 1 marche, 2 réveil qui sonne, 3 minuteur qui sonne ; source D DAB+,
 *                    W radio en ligne, R replay, T téléphone (qui joue aussi poste en veille), - rien ;
 *                    sid 0 si ce n'est pas une station DAB+ ;
 *                    signature des présélections et de la liste : quand elle change, la copie du module ne vaut plus
 *   TEL N <nom>      ce qui s'écoute (vide : rien)
 *   TEL T <texte>    son texte (vide : aucun), au plus 41 octets, coupé entre deux mots
 *   TEL U <suite>    la suite du texte (vide : pas de suite) ; le texte entier est T, un espace, U
 *   TEL K <n> <D|W|-> <nom>     présélection n, de 1 à 8 : station DAB+, radio en ligne, ou libre
 *   TEL S <i> <sid hex> <nom>   station i de la liste, à partir de 0
 *   TEL L <n>        fin de la liste : n stations
 *   TEL ERR ARG      ordre illisible ou hors bornes
 *
 * Les ordres arrivent par la tâche de liaison et sont exécutés par celle de l'interface, comme un
 * geste à l'écran.
 *
 * Tant que la page est ouverte, le poste en veille garde son module allumé (telctl_hold) : sans cela
 * « Veille », depuis la page, éteindrait la page elle-même, et l'on ne pourrait plus le rallumer de là.
 * Sans matériel : make -C tests/tel. */
#ifndef TELCTL_H
#define TELCTL_H

#include <stdbool.h>

/* Tâche de liaison */
bool telctl_event(const char *msg);     /* true : c'était un message TEL */
void telctl_link(bool up);
/* Tâche de l'interface, à chaque tour : exécute les ordres reçus, envoie l'état qui a changé */
void telctl_poll(void);
/* La page est ouverte (un message d'elle depuis moins de vingt secondes) : le module ne doit pas être
 * éteint par la veille */
bool telctl_hold(void);

#endif
