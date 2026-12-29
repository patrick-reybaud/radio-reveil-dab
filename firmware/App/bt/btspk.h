/* Son de la radio vers une enceinte Bluetooth.
 *
 * La sortie audio (audio_out.c) recopie ce qu'elle joue, à 48 kHz, volume et sons superposés
 * compris ; la tâche de liaison le convertit à 44,1 kHz (la fréquence que la pile Bluetooth de
 * l'ESP32 attend) et le met dans ses paquets. Le rapport de conversion s'ajuste finement pour
 * suivre l'horloge de l'ESP32, qui consomme le son à son propre rythme.
 */
#ifndef BTSPK_H
#define BTSPK_H

#include <stdbool.h>
#include <stdint.h>

/* Au démarrage : calcule le filtre de conversion (8 Ko). Quelques millisecondes sans rendre la main :
 * fait dans la tâche de liaison, à la première enceinte reliée, il retenait l'interface au point de pouvoir
 * lui faire perdre le tactile (drivers/i2c_bus.h). */
void btspk_init(void);

/* Démarre ou arrête la recopie (enceinte connectée ou non) */
void btspk_enable(bool on);

/* Avance que le module garde dans son anneau pour l'enceinte, en trames à 44,1 kHz (93 ms) : la
 * liaison (btlink.c) lui donne de quoi la tenir */
#define BTSPK_PEER_AHEAD 4096u
/* Tâche de liaison, avant btspk_produce() : ce qui manque au module pour avoir cette avance. Au
 * départ il la prend d'un coup ; la conversion met ce son de côté avant de commencer, pour qu'il
 * ne soit pas pris sur sa propre avance. */
void btspk_peer_need(uint32_t frames);

/* Tâche de liaison : produit au plus `max` trames stéréo à 44,1 kHz dans `dst` ; retourne leur
 * nombre (moins si la radio n'a pas encore joué assez de son) */
uint32_t btspk_produce(int16_t *dst, uint32_t max);

/* Tâche de liaison : le prochain btspk_produce() qui demandera du son repartira-t-il comme au départ (anneau
 * vidé chez le module, son resté trop longtemps ici) ? Le son déjà converti et pas encore parti (btlink.c,
 * spk_stage) est alors d'avant ce nouveau départ : il ne doit pas partir. */
bool btspk_restarting(void);
/* Depuis combien de temps la conversion s'est trouvée à sec pour la dernière fois, la sortie audio de la radio
 * arrêtée (UINT32_MAX : jamais depuis que l'enceinte joue). Le module manque alors de son sans que le retard de
 * l'enceinte ait à être mesuré de nouveau : il revient de lui-même. Tâche de liaison. */
uint32_t btspk_dry_age_ms(void);

typedef struct {
    bool on;
    uint32_t level;       /* trames à 48 kHz en attente de conversion */
    int32_t ppm;          /* correction du rapport de conversion */
    uint32_t out_frames;  /* trames envoyées */
    uint32_t in_frames;   /* trames recopiées depuis la sortie audio (compteur libre) */
    uint32_t overruns;    /* trames à 48 kHz perdues, tampon plein */
} btspk_stats_t;
void btspk_stats(btspk_stats_t *st);

#endif
