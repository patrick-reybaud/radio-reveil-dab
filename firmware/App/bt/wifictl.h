/* Wi-Fi du modem vu de l'interface : réseau de la maison, choisi sur l'écran de la radio.
 *
 * Le même réseau sert au replay et à la mise à jour sans fil ; il ne se règle nulle part ailleurs.
 * Implémenté par App/bt/wifictl.c sur la carte (état tiré des événements du modem ESP32, commandes
 * envoyées par la liaison : esp32/main/wifi.h) et par sim/wifi_sim.c dans le simulateur. Toutes les
 * fonctions sont non bloquantes et appelables depuis la tâche UI ; l'état se lit par instantané.
 *
 * Un message de la liaison porte 47 caractères : le nom du réseau et le mot de passe partent en
 * plusieurs messages (esp32/main/wcfg.h), contrôlés par leurs longueurs et un CRC. Un message
 * perdu fait recommencer l'envoi. Essai sur Mac, contre le vrai code du modem : make -C tests/wifi.
 */
#ifndef WIFICTL_H
#define WIFICTL_H

#include <stdbool.h>
#include <stdint.h>

#define WIFICTL_SSID_MAX 32
#define WIFICTL_PASS_MAX 64
#define WIFICTL_FOUND_MAX 16

typedef enum {
    WIFICTL_NET_OFF,        /* Wi-Fi éteint : il ne s'allume qu'à la demande (replay, mise à jour) */
    WIFICTL_NET_ON,         /* relié, adresse connue */
    WIFICTL_NET_FAILED,     /* réseau injoignable */
} wifictl_net_t;

typedef enum {
    WIFICTL_JOB_NONE,
    WIFICTL_JOB_SENDING,    /* nom et mot de passe en route vers le modem */
    WIFICTL_JOB_JOINING,    /* le modem essaie le réseau */
    WIFICTL_JOB_OK,         /* relié */
    WIFICTL_JOB_FAILED,     /* voir job_error */
} wifictl_job_t;

typedef struct {
    bool modem;             /* liaison avec le modem établie */
    bool supported;         /* ce modem sait régler le Wi-Fi (version 0.7.0 ou plus) */
    bool asking;            /* la question vient de lui être posée : pas encore de réponse */
    char ssid[WIFICTL_SSID_MAX + 1];   /* réseau enregistré, vide s'il n'y en a pas */
    bool rf_key;            /* la clé de l'Open API de Radio France est enregistrée */
    bool web_supported;     /* ce modem sert sa page de configuration hors mode mise à jour (0.13.0 ou plus) */
    bool web_on;            /* … et elle est ouverte : à l'adresse `ip`, dès que le réseau est relié */
    wifictl_net_t net;
    char ip[16];
    bool scanning;
    bool scan_failed;
    uint8_t found;          /* réseaux trouvés par la recherche */
    wifictl_job_t job;
    const char *job_error;  /* texte à afficher si job = FAILED */
    uint32_t seq;           /* change à chaque événement */
} wifictl_status_t;

typedef struct {
    char ssid[WIFICTL_SSID_MAX + 1];
    int8_t rssi;            /* niveau reçu, en dBm */
    bool secure;            /* demande un mot de passe */
} wifictl_ap_t;

void wifictl_get(wifictl_status_t *st);
/* Réseaux trouvés, du plus fort au plus faible ; retourne leur nombre */
int wifictl_found_list(wifictl_ap_t *out, int max);

/* Redemande au modem son réseau et son état */
void wifictl_refresh(void);
void wifictl_scan(void);
/* Enregistre ce réseau dans le modem, qui l'essaie aussitôt. Mot de passe vide : réseau ouvert. */
void wifictl_join(const char *ssid, const char *pass);
/* Essaie le réseau enregistré */
void wifictl_test(void);
void wifictl_forget(void);
/* Le résultat du dernier réglage a été lu */
void wifictl_job_clear(void);
/* Page de configuration du modem, sur le réseau de la maison : la clé Radio France et les sons du
 * réveil s'y déposent. Cette demande allume le Wi-Fi s'il le faut et tient la page ouverte un quart
 * d'heure ; à redire tant que l'onglet Wi-Fi est affiché. Sans effet si le modem ne la connaît pas. */
void wifictl_web(void);

/* --- Carte seulement (App/bt) ------------------------------------------------------------ */
/* Événement texte reçu du modem (tâche de liaison) ; les autres modules le reçoivent aussi */
void wifictl_event(const char *msg);
/* Liaison établie ou perdue */
void wifictl_link(bool up);
/* À appeler régulièrement par la tâche de liaison : envois, délais dépassés, nouveaux essais */
void wifictl_poll(void);

#endif
