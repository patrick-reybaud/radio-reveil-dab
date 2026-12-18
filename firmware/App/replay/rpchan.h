/* Réception des canaux de données du modem (btlink_proto.h, BL_FLAG_DATA), côté radio.
 *
 * La radio demande (rpchan_grant), le modem envoie un paquet par demande. Seul le morceau attendu
 * est accepté ; un paquet perdu, en double ou d'un ancien flux est ignoré, et la demande suivante
 * remet le modem à la bonne position. Code portable, essayé par tests/replay.
 */
#ifndef RPCHAN_H
#define RPCHAN_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    /* Faut-il demander la suite maintenant ? */
    bool (*want)(int ch);
    /* Place libre pour ce canal, en octets */
    uint32_t (*room)(int ch);
    /* `n` octets de la suite du flux */
    void (*data)(int ch, const uint8_t *p, uint32_t n);
    /* Le flux est complet */
    void (*end)(int ch);
} rpchan_ops_t;

void rpchan_init(const rpchan_ops_t *ops);

/* Commence un nouveau flux sur le canal ; retourne son numéro, à donner au modem */
uint8_t rpchan_open(int ch);
/* N'attend plus rien sur ce canal */
void rpchan_close(int ch);

/* Demande à mettre dans le prochain paquet (champs fill et space). Retourne false s'il n'y en a pas. */
bool rpchan_grant(uint32_t *grant);
/* Paquet reçu avec BL_FLAG_DATA : sa zone PCM. Retourne true s'il a fait avancer un flux. */
bool rpchan_receive(const uint8_t *pcm);

#endif
