/* Wi-Fi du modem : réseau de la maison (station), partagé par le mode mise à jour (update.c) et
 * l'écoute en replay (replay.c).
 *
 * En replay, le Wi-Fi tourne en même temps que le Bluetooth, sur la même radio 2,4 GHz : il n'est
 * allumé que pendant qu'on s'en sert, et la couche radio est prévenue quand du son Bluetooth
 * circule, pour lui donner la priorité.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* À appeler une fois au démarrage (n'allume rien) */
void net_setup(void);
/* La mémoire des réglages (NVS) est inutilisable : le Wi-Fi ne doit pas compter dessus */
void net_no_nvs(void);

/* Réseau de la maison, gardé en NVS */
bool net_creds_load(char *ssid, size_t ssid_size, char *pass, size_t pass_size);
bool net_creds_save(const char *ssid, const char *pass);

/* Prépare la pile Wi-Fi, une seule fois. `prefix` : début des événements envoyés à la radio. */
bool net_init(const char *prefix);
/* (Re)connecte au réseau enregistré ; sans effet s'il n'y en a pas */
void net_connect(void);
const char *net_ssid(void);
const char *net_ip(void);      /* chaîne vide tant qu'on n'est pas relié */

typedef enum { NET_OK, NET_NO_CREDS, NET_UNREACHABLE, NET_ERROR } net_result_t;

/* Replay : allume le Wi-Fi s'il est éteint et attend d'être relié, au plus `ms` */
net_result_t net_up(uint32_t ms);
void net_down(void);
