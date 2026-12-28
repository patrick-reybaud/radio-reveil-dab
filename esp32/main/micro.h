/* Écoute des bips de synchronisation par les micros de la carte (module 0.18.0).
 *
 * L'ESP32-Audio-Kit porte deux micros, reliés au codec ES8388 que le module laisse en veille. Pour régler
 * le retard du poste sur celui d'une enceinte sans téléphone, la radio demande une écoute, puis joue son
 * « bip éclair » (firmware/App/bt/duoctl.h) : le codec est réveillé, les micros enregistrés à 16 kHz le
 * temps demandé, le codec rendormi, et l'analyse (ecoute.h) dit de combien l'enceinte joue après le poste.
 *
 *   de la radio :   MIC ECOUTE <durée> <min> <max> [<bip>]
 *                                                      durée de l'écoute, puis où attendre le bip de
 *                                                      l'enceinte après celui du poste, puis la durée des
 *                                                      bips (radio 0.20.0 : 20 ; sans elle : 80) ; tout en ms
 *                   MIC ANNULE                         la radio n'a pas joué son bip, ou l'a coupé : l'écoute
 *                                                      en cours ne donne rien, pas même de réponse
 *   vers la radio : MIC PRET [<bip>]                   les micros enregistrent : à elle de jouer ; la durée
 *                                                      des bips lui est redite si elle l'a donnée
 *                   MIC REFAIRE <ms>                   le son vers l'enceinte a été interrompu ce temps (bt.c) :
 *                                                      son retard a pu changer, il est à mesurer de nouveau
 *                   MIC OK <retard> <poste> <enceinte> <net poste> <net enceinte> <fond> <saturé>
 *                                                      retard en dixièmes de ms ; force de chaque bip au micro
 *                                                      et bruit de fond en dixièmes de dB sous la pleine
 *                                                      échelle ; ressemblances en millièmes ; bip trop fort
 *                                                      pour le micro : 1 le poste, 2 l'enceinte (ecoute.h)
 *                   MIC ERR <mot> <poste> <net poste> <net enceinte> <saturé>
 *                                                      MUET, POSTE, ENCEINTE, MEMOIRE (ecoute.h) ; CODEC : le
 *                                                      codec ou son horloge ne répondent pas ; TROU : du son
 *                                                      perdu pendant l'écoute ; OCCUPE : une écoute est déjà
 *                                                      en cours ; ARG
 *
 * Les micros sont sur les entrées 1 du codec d'après les schémas de la carte ; sur certaines cartes ils
 * demandent deux condensateurs, ou sont câblés sur les entrées 2. La voie gauche écoute l'entrée 1 gauche, la
 * droite l'entrée 2 droite (board.c) : l'un des deux micros s'entend dans tous les cas, sans rien changer
 * d'une écoute à l'autre.
 *
 * Mémoire : une tâche le temps de l'écoute seulement (5 Ko de pile, 6 Ko pour le pilote I2S), tout le reste
 * en mémoire externe, sans repli sur l'interne (MEMOIRE sinon). Refusée (MEMOIRE) s'il reste moins de 24 Ko de
 * mémoire interne : le Bluetooth et le Wi-Fi passent avant. La dernière écoute y est gardée, pour la page
 * (« GET /micro.wav »).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Message de la radio : true s'il était pour ici */
bool micro_command(const char *cmd);

/* Dernière écoute, pour la page : en-tête WAV (44 octets, deux voies, 16 kHz) puis les échantillons.
 * micro_wav_size() : 0 s'il n'y en a pas, ou si une écoute est en cours. micro_wav_read() copie `max`
 * octets au plus à partir de `pos`, et rend leur nombre. */
size_t micro_wav_size(void);
size_t micro_wav_read(size_t pos, uint8_t *out, size_t max);
