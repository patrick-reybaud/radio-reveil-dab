/* Mise à jour sans fil : mode mise à jour, réception de l'image de la radio, essai de la nouvelle
 * version.
 *
 * Le modem (ESP32) reçoit les fichiers par Wi-Fi. Le sien, il l'installe lui-même ; celui de la
 * radio, il le passe par la liaison SPI. Ce module range alors la nouvelle version en flash externe
 * (fw_stage.h), la relit pour la vérifier, sauvegarde la version en place, puis redémarre la carte :
 * le chargeur de démarrage (boot/boot.c) installe la nouvelle et la met à l'essai. Au démarrage suivant, ce même
 * module, dans la nouvelle version, la confirme ; faute de quoi le chargeur remet l'ancienne.
 *
 * Réception et flash externe : tâche de liaison (btlink.c) seulement, sauf fwupdate_init(), appelée
 * avant qu'elle existe, et l'essai de la console. Simulateur : sim/maj_sim.c.
 */
#ifndef FWUPDATE_H
#define FWUPDATE_H

#include <stdbool.h>
#include <stdint.h>

/* ---------------------------------------------------------------- interface et console */

typedef enum {
    FWUP_OFF,          /* mode arrêté */
    FWUP_STARTING,     /* le modem redémarre en Wi-Fi */
    FWUP_READY,        /* la page web est en ligne */
    FWUP_PREPARING,    /* un fichier arrive : effacement de la zone d'attente */
    FWUP_RECEIVING,
    FWUP_SAVING,       /* fichier reçu : vérification, puis sauvegarde de la version en place */
    FWUP_INSTALLING,   /* tout est prêt : la carte va redémarrer */
} fwup_phase_t;

typedef enum {
    FWUP_NO_RESULT,
    FWUP_INSTALLED,    /* la dernière version reçue sans fil est adoptée */
    FWUP_REFUSED,      /* elle n'a pas marché : la précédente a été remise */
} fwup_result_t;

typedef struct {
    fwup_phase_t phase;
    char key[12];          /* clé de la page (et mot de passe du réseau d'un modem ancien) : 10 chiffres */
    bool lan_only;         /* modem 0.7.0 ou plus : pas de point d'accès, la page est sur le réseau
                            * de la maison (lan_ip). Les trois champs suivants décrivent sinon le
                            * point d'accès d'un modem plus ancien. */
    bool no_wifi;          /* lan_only : aucun réseau n'est réglé */
    bool wifi_failed;      /* lan_only : le réseau réglé est injoignable, le modem réessaie */
    char ssid[33];         /* réseau ouvert par un modem ancien */
    char ap_ip[16];        /* adresse de la page sur ce réseau */
    char lan_ip[16];       /* adresse sur le réseau de la maison, vide s'il n'y est pas */
    uint8_t percent;       /* FWUP_RECEIVING */
    char error[48];        /* dernier échec, vide si aucun */
    bool modem_trial;      /* le modem tourne sur une version reçue à l'instant, à l'essai : elle
                            * n'est gardée que si la page web est rouverte avec la clé */
    char modem_new[16];    /* version que le modem vient de confirmer, vide sinon */
    bool modem_refused;    /* la version envoyée au modem n'a pas été gardée */
    bool modem_boot_old;   /* le chargeur de l'ESP32 n'a pas le retour arrière */
    bool can_revert;       /* le chargeur sait remettre la version d'avant */
    fwup_result_t result;
    char result_version[20];   /* vide si elle n'est plus connue */
    uint32_t news;         /* change quand `result` vient d'être connu, à annoncer une fois */
} fwupdate_info_t;

/* Lance ou arrête le mode : le modem rejoint le réseau Wi-Fi de la maison (wifictl.h) et ouvre sa
 * page web, protégée par une clé tirée au hasard, à afficher. Arrêté, il revient au Bluetooth. Le
 * mode s'arrête seul après 15 min sans fichier. */
void fwupdate_mode(bool on);
void fwupdate_get(fwupdate_info_t *info);
/* Mode lancé : demande au modem de reprendre sa version précédente, gardée dans sa seconde zone.
 * Elle redémarre à l'essai, comme une version neuve. */
void fwupdate_modem_revert(void);

/* ---------------------------------------------------------------- carte seulement */

/* Clé de la session en cours, chaîne vide si le mode est arrêté */
const char *fwupdate_key(void);

/* Un fichier arrive, la carte va redémarrer pour l'installer, ou la version qui tourne est à l'essai
 * (90 s au plus) : la radio ne doit ni dormir ni s'arrêter */
bool fwupdate_busy(void);
/* Idem, ou mode lancé : la radio ne s'endort pas d'elle-même, le modem doit pouvoir la joindre */
bool fwupdate_hold(void);
/* À appeler à chaque tour de la boucle de l'interface : elle doit tourner pour que la version soit
 * confirmée */
void fwupdate_ui_alive(void);
/* Tant que `defer`, une image prête attend : redémarrer ferait perdre un réveil qui sonne, un rappel ou
 * le minuteur (app_restart_unwelcome). À redire à chaque tour. */
void fwupdate_defer(bool defer);

/* Au démarrage, avant de créer la tâche de liaison : la version qui tourne est-elle à l'essai ? La
 * tâche principale le sait ainsi même si l'autre ne démarre jamais. */
void fwupdate_init(void);
/* La liaison vient de s'établir : si le mode est lancé, le redemander au modem (il a pu redémarrer) */
void fwupdate_link_up(void);

/* Message texte reçu du modem. Retourne true si c'était un message « FILE … », traité ici. */
bool fwupdate_message(const char *msg);

/* Un transfert est en cours : la liaison doit alors enchaîner les échanges */
bool fwupdate_active(void);
/* Position du prochain octet attendu, à annoncer au modem dans chaque paquet */
uint32_t fwupdate_offset(void);
/* `n` octets du fichier à la position `offset` ; ignorés s'ils ne sont pas ceux attendus */
void fwupdate_data(uint32_t offset, const uint8_t *data, uint32_t n);

/* À appeler régulièrement : confirme une version à l'essai, redémarre une fois l'image vérifiée */
void fwupdate_poll(bool link_up);

/* Essai d'écriture et de relecture de la flash externe, résultat sur la console */
void fwupdate_flash_test(void);

/* État en une ligne pour la console */
void fwupdate_status(char *buf, uint32_t size);

#endif
