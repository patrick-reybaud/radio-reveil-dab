/* Diaporama MOT : stockage de l'image reçue (tâche audio) et décodage en RGB565 à la demande
 * (tâche UI, seule à utiliser LVGL et ses décodeurs tjpgd / lodepng). */
#ifndef SLIDE_H
#define SLIDE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SLIDE_MAX_W 320
#define SLIDE_MAX_H 240

void slide_init(void);
/* Copie l'image compressée ; false si trop grande. */
bool slide_submit(bool png, const uint8_t *data, size_t len);
/* Image décodée la plus récente (décode si une nouvelle est arrivée). */
bool slide_get(const uint16_t **pixels, uint16_t *w, uint16_t *h);

#endif
