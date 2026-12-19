/* Wi-Fi du modem : réseau de la maison (station), partagé par le mode mise à jour (update.c) et
 * l'écoute en replay (replay.c). Il se choisit sur l'écran de la radio et nulle part ailleurs
 * (wifi.c) ; le modem n'ouvre pas de réseau à lui.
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
/* Retourne toujours true : si la mémoire des réglages est en panne, le réseau est gardé en mémoire
 * vive, jusqu'à la prochaine coupure. */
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

/* --- Mode mise à jour : client du réseau de la maison, sans point d'accès ---------------------- */
bool net_update_start(void);
bool net_updating(void);
/* Annonce l'adresse aux radios d'avant la version 0.8.0, sous la forme qu'elles attendent */
void net_announce_old(void);

/* --- Réglage depuis l'écran de la radio (wifi.c) ----------------------------------------------- */
typedef struct {
    char ssid[33];
    int8_t rssi;            /* niveau reçu, en dBm */
    bool secure;            /* demande un mot de passe */
} net_ap_t;

bool net_has_creds(void);
/* Le Wi-Fi est-il allumé ? */
bool net_radio_on(void);
/* Réseaux à portée, du plus fort au plus faible, chaque nom une fois. Allume le Wi-Fi au besoin.
 * Retourne leur nombre, ou -1 si la recherche n'a pas pu se faire. Dure quelques secondes. */
int net_scan(net_ap_t *out, int max);
/* Rejoint le réseau enregistré, en allumant le Wi-Fi au besoin, et attend le résultat au plus `ms` */
net_result_t net_join(uint32_t ms);
/* Cause du dernier échec : « PASS » (mot de passe refusé), « ABSENT » (réseau introuvable) ou « AUTRE » */
const char *net_fail_cause(void);
/* Oublie le réseau enregistré et s'en détache */
bool net_forget(void);
