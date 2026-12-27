/* Codec audio de l'ESP32-Audio-Kit (ES8388) : en veille, sauf le temps d'une écoute par ses micros. */
#pragma once

#include <stdbool.h>

/* Met en veille le codec audio de la carte. Au démarrage, puis après chaque écoute. Sans effet sur le
 * reste si le codec ne répond pas. */
void board_codec_sleep(void);
/* Met son entrée en service, pour écouter par les micros de la carte (micro.h) : voie gauche sur l'entrée 1
 * gauche du codec, voie droite sur l'entrée 2 droite. L'horloge I2S doit déjà tourner. false : le codec ne
 * répond pas. */
bool board_codec_listen(void);
/* Où il en est, pour la page : « en veille », « à l'écoute », « absent » ou « sans réponse » */
const char *board_codec_state(void);
