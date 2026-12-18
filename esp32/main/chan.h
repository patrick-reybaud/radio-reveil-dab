/* Canaux de données vers la radio : le MP3 d'une émission et le texte des listes (btlink_proto.h,
 * BL_FLAG_DATA). Un flux par canal à la fois.
 *
 * Une tâche écrit (chan_write), la tâche de liaison envoie. Les octets restent dans le tampon
 * jusqu'à ce que la radio les ait confirmés : ce qui se perd en route repart de lui-même.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "btlink_proto.h"

/* Donne au canal son tampon, d'une taille en puissance de 2 */
void chan_init(int ch, uint8_t *buf, uint32_t size);

/* Commence le flux `gen` (1 à 127) : ce qui restait du précédent est oublié */
void chan_open(int ch, uint8_t gen);
/* Arrête le canal */
void chan_close(int ch);
/* Dépose des octets ; retourne le nombre pris (moins que `len` si le tampon est plein), ou -1 si
 * le flux `gen` n'est plus celui du canal */
int chan_write(int ch, uint8_t gen, const uint8_t *data, size_t len);
/* Le flux est complet */
void chan_finish(int ch, uint8_t gen);

/* --- Tâche de liaison --- */
/* La radio demande un paquet (champs fill et space de son en-tête) */
void chan_grant(uint32_t grant);
/* Remplit la zone PCM d'un paquet si la radio a demandé des données. Retourne false sinon. */
bool chan_fill(uint8_t *pcm);
/* Le dernier paquet n'est pas parti (échange vide) */
void chan_undo(void);
