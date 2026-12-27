/* Réglage du poste avec son enceinte, par le micro du téléphone.
 *
 * La page (section « Enceinte ») fait jouer des bips par la radio, les écoute au micro, calcule le
 * retard et l'écart de volume des deux, et rend les réglages. Le module ne fait que passer les
 * demandes à la radio et ses réponses à la page :
 *
 *   vers la radio :  SYNC ?   SYNC BIPS <cycles> [<niveau du poste> <niveau de l'enceinte>]   SYNC ESSAI <cycles>
 *                    SYNC REGLE <retard> <poste> <enceinte> <mesuré>   SYNC MODE <0 à 3>
 *   de la radio :    SYNC ETAT <phase> <mode> <retard> <poste> <enceinte> <mesuré> <niveau du poste> <niveau de l'enceinte>
 *                    SYNC ERR ENCEINTE | ARG | REVEIL | VEILLE | SON
 *
 * Niveaux des bips, en dixièmes de décibel sous le plein niveau, de −900 à 0 : ceux que la radio joue
 * vraiment dans son état (elle les borne au volume maximal réglé), 0 et 0 sans bips. Une radio d'avant la
 * version 0.18.2 n'en dit rien.
 * Retard en millisecondes ; volumes en dixièmes de décibel, de −250 à 0 ; mesuré : 1 si ces valeurs
 * viennent du micro, 0 d'un réglage à la main. Phase : 0 pas d'enceinte,
 * 1 prête, 2 bips en cours.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define SYNCHRO_CYCLES_MAX 30
#define SYNCHRO_RETARD_MAX 1000
#define SYNCHRO_VOLUME_MIN (-250)
#define SYNCHRO_NIVEAU_MIN (-900)

/* Message de la radio : true s'il était pour ici */
bool synchro_command(const char *cmd);

/* Traduit la demande de la page (« ETAT », « BIPS 5 -200 -100 », « ESSAI 2 », « REGLE 350 0 -30 1 », « MODE 3 ») en message
 * pour la radio. false : demande mal formée, ou hors des bornes. */
bool synchro_demand(const char *body, char *msg, size_t size);

/* « BILAN … » : ce qu'a donné une mesure, chiffres compris. Noté au journal du module, sans rien demander à
 * la radio. true si c'en était un. */
bool synchro_note(const char *body);

/* Envoie le message et attend la réponse. L'état de la radio, en JSON, va dans `json`, avec
 * « propre » : le volume propre de l'enceinte (bt_speaker_volume) ; retourne NULL,
 * ou ce qu'il faut dire à l'utilisateur. */
const char *synchro_ask(const char *msg, char *json, size_t size);
