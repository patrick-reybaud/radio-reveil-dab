/* Liaison avec le radio-réveil : esclave SPI, paquets de btlink_proto.h.
 *
 * Le STM32 est maître. L'ESP32 signale par la broche PRÊT (IO22, active à l'état bas, LED D4
 * allumée) qu'un paquet est armé et qu'un échange peut commencer.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

void link_init(void);

/* Envoie à la radio l'événement de présentation : nom, version, bus retenu */
void link_hello(void);

/* Envoie un événement texte à la radio (47 caractères au plus). Perdu si la file est pleine. */
void link_event(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* Reste-t-il `n` places dans la file des événements ? Pour envoyer une série sans en perdre. */
bool link_event_room(unsigned n);

/* La liaison est-elle établie, dans les deux sens ? */
bool link_is_up(void);

/* Envoi d'un fichier à la radio (mise à jour de son micrologiciel). Un seul à la fois.
 *   link_file_begin  annonce le fichier et attend que la radio ait préparé sa flash ;
 *   link_file_write  dépose des octets, en attendant au besoin que la radio les prenne ;
 *   link_file_end    attend que tout soit passé, envoie le CRC-32 et attend le verdict.
 * Retour : ESP_OK, ESP_ERR_INVALID_STATE (liaison absente), ESP_ERR_TIMEOUT, ou ESP_FAIL si la
 * radio refuse ; link_file_error() donne alors sa réponse. */
esp_err_t link_file_begin(uint32_t size);
/* Le même pour un son de l'utilisateur (sonscat.h), que la radio range à part : précédé de son nom,
 * par link_event("SON NOM …"). La suite est la même. */
esp_err_t link_file_begin_sound(uint32_t size);
esp_err_t link_file_write(const uint8_t *data, size_t len);
esp_err_t link_file_end(uint32_t crc);
void link_file_abort(void);
const char *link_file_error(void);
uint32_t link_file_done(void);   /* octets déjà pris par la radio */

/* Attend la prochaine commande de la radio. `buf` fait au moins BL_MSG_MAX + 1 octets. */
void link_wait_command(char *buf);
