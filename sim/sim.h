/* Fonctions propres au simulateur. */
#ifndef SIM_H
#define SIM_H

#include <stdbool.h>
#include <stdint.h>

extern bool sim_verbose;
extern unsigned sim_clicks;      /* sons de touche joués depuis le démarrage */
uint8_t sim_backlight(void);
/* Radio simulée sans délais (captures d'écran). */
void radio_sim_fast(bool fast);
/* Lance une émission en replay selon SIM_REPLAY (captures d'écran) */
void replay_sim_start(void);
/* Quelques radios en ligne favorites, pour les captures d'écran */
void replay_sim_web_favs(void);
void replay_sim_web_presets(void);
/* Sons de l'utilisateur (sons_sim.c) : lit ceux de la flash simulée, et dépose ceux de SIM_SON */
void sim_sons_init(void);
/* Le faux module reçoit « MIC ECOUTE … » : il répondra comme celui du poste (bt_sim.c) */
void bt_sim_mic(const char *cmd);

#endif
