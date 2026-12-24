/* Lecteur du replay, côté carte : ce dont ont besoin la tâche de liaison (btlink.c) et la tâche
 * audio (radio.c). L'interface n'utilise que replay.h.
 *
 * Le son compressé (MP3, ou trames AAC étiquetées en ADTS pour les émissions que Radio France ne
 * publie qu'en M4A) arrive par la liaison dans un grand tampon en SDRAM, qui garde aussi ce qui
 * vient d'être joué : reculer ou avancer un peu ne redemande rien. La tâche audio le décode
 * (minimp3, ou FAAD2) et le verse dans la sortie, comme le son du téléphone. L'horloge est celle de la radio : c'est elle
 * qui tire les données, il n'y a pas de dérive à corriger.
 */
#ifndef RPPLAYER_H
#define RPPLAYER_H

#include <stdbool.h>
#include <stdint.h>

void replay_init(void);

/* --- Tâche de liaison --- */
/* Demande à mettre dans le prochain paquet ; false s'il n'y en a pas */
bool replay_link_grant(uint32_t *grant);
/* Zone PCM d'un paquet BL_FLAG_DATA ; true si elle a fait avancer un flux */
bool replay_link_receive(const uint8_t *pcm);
/* Message texte du modem ; true si c'était pour le replay */
bool replay_link_event(const char *msg);
void replay_link_up(bool up);
void replay_link_poll(void);

/* --- Tâche audio --- */
/* Le replay est-il la source à jouer ? */
bool replay_audio_active(void);
/* Verse le son décodé dans la sortie */
void replay_audio_pump(void);
/* Le replay n'est plus la source jouée : il rend la mémoire de son décodeur AAC, s'il en avait
 * ouvert un. À appeler avant que la radio rouvre le sien. */
void replay_audio_release(void);

typedef struct {
    uint32_t received;     /* octets reçus depuis le démarrage de la carte */
    uint32_t ahead;        /* octets d'avance */
    uint32_t underruns;    /* attentes de données en cours d'écoute */
    uint32_t bad_frames;   /* trames sautées */
    uint32_t rate;         /* octets par seconde */
    bool aac;              /* le flux en cours est de l'AAC (trames ADTS), sinon du MP3 */
} replay_stats_t;
void replay_stats(replay_stats_t *st);

/* Commande « replay » de la console */
void replay_shell(const char *sub, const char *arg1, const char *rest);

#endif
