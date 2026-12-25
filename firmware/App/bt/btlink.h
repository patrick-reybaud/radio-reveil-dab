/* Liaison avec le modem Bluetooth (ESP32-Audio-Kit) : bus SPI5 du connecteur Arduino.
 *
 *   D13 PK0  SCK      D11 PJ10 MOSI     D12 PJ11 MISO     D10 PK1 CS
 *   D3  PF8  PRÊT (entrée, actif bas : l'ESP32 attend un paquet)
 *   D7  PJ0  RST de l'ESP32 (drain ouvert)
 *
 * Le STM32 est maître. Une tâche échange des paquets de 1 024 octets (btlink_proto.h) :
 * toutes les 100 ms au repos, sans pause pendant un essai de débit. Format, câblage et
 * raisons des choix : docs/BLUETOOTH_ESP32.md.
 */
#ifndef BTLINK_H
#define BTLINK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void btlink_init(void);

/* Envoie une commande texte au modem (47 caractères au plus). Retourne false si la file est pleine. */
bool btlink_send(const char *text);

/* Veille : le modem dort en même temps que la radio, tenu en reset (D7 → RST).
 *
 * btlink_suspend() ne bloque pas : elle demande l'arrêt et retourne true une fois le modem éteint ;
 * la rappeler jusque-là avant d'entrer en Stop. Le Bluetooth est d'abord coupé proprement, ce qui
 * prend au plus BT_OFF_MS. En mode mise à jour le modem reste allumé, et elle retourne true.
 * btlink_resume() rallume le modem, qui redémarre (quelques secondes) ; sans effet s'il est allumé.
 * Toutes deux s'appellent depuis la tâche principale. */
bool btlink_suspend(void);
void btlink_resume(void);

/* Compteurs de la liaison en clair, pour l'état rendu à la page : « 123456 paquets, 2 erreurs » */
void btlink_stats_text(char *buf, size_t size);

/* Commande « bt » de la console : sous-commande et ses arguments */
void btlink_shell(const char *sub, const char *arg1, const char *rest);

#endif
