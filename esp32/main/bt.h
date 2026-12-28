/* Bluetooth classique (pile BTstack) : téléphone et enceinte en même temps, recherche d'appareils. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Exécute une commande de la radio (« BT ON », « SCAN ON »…). Retourne false si elle est
 * inconnue. Appelable depuis n'importe quelle tâche : le travail se fait dans celle de BTstack. */
bool bt_command(const char *cmd);

/* Le Bluetooth est-il allumé ? */
bool bt_is_on(void);
/* La pile Bluetooth a-t-elle été lancée depuis le démarrage, même si elle n'est pas encore prête ? */
bool bt_started(void);

/* Le son de la radio part-il vers une enceinte ? La liaison le réclame alors à la radio. */
bool bt_speaker_streaming(void);

/* Volume propre de l'enceinte reliée, que le poste met à son maximum : celui qu'elle annonce (0 à 127), ou
 * l'une de ces deux valeurs */
#define BT_SPK_VOL_UNKNOWN (-1)     /* pas d'enceinte, ou pas encore demandé */
#define BT_SPK_VOL_REFUSED (-2)     /* elle ne se laisse pas régler */
/* Son manqué vers l'enceinte depuis le démarrage, en trames à 44,1 kHz : silence (rien reçu de la radio à temps)
 * et sautées (la tâche Bluetooth en retard). Pour savoir ce qu'une écoute des micros lui a coûté (micro.c). */
void bt_speaker_gaps(uint32_t *silence, uint32_t *late);
int bt_speaker_volume(void);

/* Du son Bluetooth circule-t-il (enceinte ou téléphone) ? Le Wi-Fi lui cède alors la priorité. */
bool bt_audio_active(void);
/* Un téléphone relié est en lecture : son son occupe la radio du module (net.c lui donne alors la priorité
 * sur le Wi-Fi) */
bool bt_phone_playing(void);
/* Le Wi-Fi est allumé ou éteint (net.c) : la radio du module, unique, est partagée avec lui, et le son de
 * l'enceinte part à un débit moindre (bt.c, SPK_BITPOOL_SHARED) */
void bt_radio_shared(bool wifi_on);

/* Diagnostic : écrit dans les traces le son envoyé à l'enceinte depuis le dernier appel */
void bt_stats_log(void);
