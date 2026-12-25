/* Décodeur MP3 (minimp3) : sur la carte il est compilé avec replay/rpplayer.c, que le simulateur
 * remplace par replay_sim.c. Les sons de l'utilisateur (audio/sons.c) en ont besoin ici aussi. */
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#define MINIMP3_NO_SIMD
#include "minimp3.h"
