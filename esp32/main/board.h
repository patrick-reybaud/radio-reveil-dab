/* Organes de l'ESP32-Audio-Kit que le modem n'utilise pas. */
#pragma once

/* Met en veille le codec audio de la carte (ES8388). À appeler une fois, au démarrage. Sans effet
 * sur le reste si le codec ne répond pas. */
void board_codec_sleep(void);
/* Ce qui en est résulté, pour la page de mise à jour : « en veille », « absent » ou « sans réponse » */
const char *board_codec_state(void);
