/* Bluetooth vu de l'interface : téléphone connecté, enceinte, recherche d'appareils.
 *
 * Implémenté par App/bt/btctl.c sur la carte (état tiré des événements du modem ESP32, commandes
 * envoyées par la liaison) et par sim/bt_sim.c dans le simulateur. Toutes les fonctions sont non
 * bloquantes et appelables depuis la tâche UI ; l'état se lit par instantané.
 *
 * Le modem (pile BTstack, « MODE DUAL ») tient un téléphone ET une enceinte à la fois : le son
 * du téléphone arrive au poste, et ce que joue le poste (radio ou téléphone) part vers
 * l'enceinte. L'ancien modem (pile d'ESP-IDF) ne tenait que l'un ou l'autre : ses événements
 * « MODE SINK » et « MODE SPK » sont encore compris.
 */
#ifndef BTCTL_H
#define BTCTL_H

#include <stdbool.h>
#include <stdint.h>

#define BTCTL_NAME_MAX 37
#define BTCTL_META_MAX 44     /* titre, artiste, album : 40 octets UTF-8 au plus + 0 */
#define BTCTL_FOUND_MAX 16

typedef enum {
    BTCTL_SPK_NONE,         /* pas d'enceinte : le poste attend un téléphone */
    BTCTL_SPK_CONNECTING,   /* bascule ou connexion en cours */
    BTCTL_SPK_ON,           /* le son de la radio part vers l'enceinte */
    BTCTL_SPK_WAIT,         /* choisie mais absente (éteinte, ou prise par un autre appareil) :
                             * le modem la rappelle chaque minute */
} btctl_spk_t;

typedef struct {
    bool modem;                         /* liaison avec le modem établie */
    char local_name[BTCTL_NAME_MAX];    /* nom sous lequel le poste se montre aux téléphones */
    bool phone;                         /* un téléphone est connecté */
    bool phone_playing;                 /* il envoie du son */
    char phone_name[BTCTL_NAME_MAX];
    char title[BTCTL_META_MAX];         /* morceau en cours sur le téléphone (AVRCP), vide si inconnu */
    char artist[BTCTL_META_MAX];
    char album[BTCTL_META_MAX];
    btctl_spk_t speaker;
    char speaker_name[BTCTL_NAME_MAX];
    char speaker_addr[18];              /* son adresse, telle que le module la donne ; vide si inconnue */
    bool scanning;
    uint8_t found;                      /* appareils audio trouvés par la recherche en cours */
    uint32_t seq;                       /* change à chaque événement */
    uint32_t fail_seq;                  /* change quand une enceinte n'a pas pu être jointe */
    bool fail_busy;                     /* dernier échec : elle servait déjà un autre appareil */
    /* Cause du dernier échec, dite par le module depuis sa version 0.12.0 (« SPK FAIL 04 ») : un
     * code de BTstack (0x04 : pas de réponse à l'appel ; 0x39 : son récepteur est pris ; 0x67 :
     * liaison refusée faute de place…), 0xA0 + la demande AVDTP qu'elle a refusée (0xA3 : notre
     * configuration), 0xF1 : reliée mais flux jamais ouvert. 0 : non dite (module plus ancien). */
    uint8_t fail_code;
    bool fail_shown;                    /* cet échec est le dernier mot : ni réussite ni nouvelle demande depuis */
    char fail_name[BTCTL_NAME_MAX];     /* l'enceinte qu'on n'a pas pu joindre */
} btctl_status_t;

typedef struct {
    char addr[18];                      /* « 00:11:22:33:44:55 » */
    char name[BTCTL_NAME_MAX];          /* vide tant que l'appareil ne l'a pas donné */
    int8_t rssi;                        /* niveau reçu, en dBm */
} btctl_device_t;

void btctl_get(btctl_status_t *st);
/* Appareils trouvés, dans l'ordre de leur découverte ; retourne leur nombre */
int btctl_found_list(btctl_device_t *out, int max);

void btctl_scan(bool on);
void btctl_speaker_connect(const char *addr, const char *name);
void btctl_speaker_disconnect(void);
/* Rappelle tout de suite l'enceinte gardée mais absente. Le module ne le fait de lui-même qu'une
 * fois par minute, et pas du tout pendant que le téléphone joue (un appel sans réponse hache son
 * son jusqu'à 5 s). */
void btctl_speaker_retry(void);
/* Commande le lecteur du téléphone : "PLAY", "PAUSE", "NEXT", "PREV" */
void btctl_player(const char *key);
/* Lâche le téléphone : la radio reprend */
void btctl_phone_disconnect(void);

/* --- Carte seulement (App/bt) ------------------------------------------------------------ */
/* Événement texte reçu du modem (tâche de liaison) */
void btctl_event(const char *msg);
/* Liaison établie ou perdue */
void btctl_link(bool up);
/* Le son de la radio doit-il partir vers l'enceinte ? */
bool btctl_speaker_on(void);
/* Appelé régulièrement par la tâche de liaison : coupe le haut-parleur du poste pendant
 * qu'une enceinte joue, sauf pendant un réveil */
void btctl_tick(void);


#endif
