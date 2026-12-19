/* Réglage du Wi-Fi depuis l'écran de la radio : la logique seule, sans ESP-IDF.
 *
 * Un message de la liaison porte 47 caractères au plus ; un nom de réseau en fait jusqu'à 32 et un
 * mot de passe jusqu'à 64. La radio les envoie donc en plusieurs messages :
 *
 *   WSET S <nom>             commence un réglage (le nom peut contenir des espaces)
 *   WSET P <morceau>         suite du mot de passe, WCFG_PART_MAX caractères au plus par message ;
 *                            aucun pour un réseau ouvert
 *   WSET GO <n> <p> <crc>    fin : longueurs du nom et du mot de passe, CRC-16 (en hexadécimal) du nom
 *                            suivi du mot de passe
 *   WSET -                   oublie le réseau
 *
 * Un message de la liaison peut se perdre : c'est « WSET GO » qui le révèle, et rien n'est alors
 * gardé. La radio recommence depuis « WSET S ». Essai sur Mac : make -C tests/wifi.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WCFG_SSID_MAX 32
#define WCFG_PASS_MAX 64
#define WCFG_PART_MAX 40

typedef struct {
    bool open;                    /* « WSET S » reçu, la suite est attendue */
    char ssid[WCFG_SSID_MAX + 1];
    char pass[WCFG_PASS_MAX + 1];
} wcfg_t;

typedef enum {
    WCFG_NOT_MINE,                /* pas une commande « WSET » */
    WCFG_MORE,                    /* prise, la suite est attendue */
    WCFG_SAVE,                    /* complet et vérifié : ssid et pass sont à enregistrer */
    WCFG_FORGET,                  /* oublier le réseau */
    WCFG_BAD,                     /* refusée : *why dit pourquoi, rien n'est gardé */
} wcfg_result_t;

wcfg_result_t wcfg_command(wcfg_t *w, const char *cmd, const char **why);

/* CRC du nom suivi du mot de passe, celui que porte « WSET GO » */
uint16_t wcfg_crc(const char *ssid, const char *pass);
