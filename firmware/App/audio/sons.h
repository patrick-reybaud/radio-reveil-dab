/* Sons de l'utilisateur : des fichiers MP3 déposés dans la page de configuration du poste, à faire
 * sonner par un réveil ou par le minuteur à la place d'une sonnerie du poste (tones.h).
 *
 * Le module Wi-Fi les reçoit et les passe par la liaison, comme un micrologiciel (btlink_proto.h,
 * BL_FLAG_FILE). La radio les range tels quels dans sa flash externe (storage/extflash.h), loin
 * des zones de la mise à jour, et les décode quand ils sonnent (minimp3). Ils sont donc là même
 * sans Wi-Fi et module éteint : un réveil ne dépend de rien d'autre que du poste.
 *
 *   0x00F00000  un en-tête par emplacement, tous les 128 Kio
 *   0x01000000  les fichiers : SONS_MAX emplacements de SON_MAX_BYTES
 *
 * Un fichier n'existe que par son en-tête, écrit en dernier, une fois le contenu relu et vérifié.
 *
 * Dans les réglages, une sonnerie est un octet (alarm_t.tone, settings_t.timer_tone) : de 0 à
 * TONE_COUNT - 1 une sonnerie du poste, SON_TONE_BASE + n le fichier de l'emplacement n. Un
 * micrologiciel antérieur, remis par un retour en arrière, prend ces valeurs pour la cloche.
 *
 * Messages de la liaison (le module parle, la radio répond) :
 *   SON NOM <nom>         nom du fichier qui va suivre, SON_NAME_MAX - 1 octets au plus
 *   FILE SON <taille>     → « FILE GO », ou « FILE ERR <cause> » ; puis le contenu, puis
 *   FILE END <crc32>      → « FILE OK », ou « FILE ERR <cause> »
 *   SON ?                 → « SON = <n> <taille> <nom> » par fichier, puis
 *                           « SON FIN <fichiers> <emplacements> <taille maximale> »
 *   SON DEL <n>           → « SON DEL OK <n> » ou « SON DEL ERR <n> »
 *
 * Portable : carte, simulateur, essais sur Mac (make -C tests/sons).
 */
#ifndef SONS_H
#define SONS_H

#include <stdbool.h>
#include <stdint.h>

#include "resample.h"
#include "tones.h"

#define SONS_MAX 8
#define SON_MAX_BYTES (8u * 1024u * 1024u)  /* par fichier : 8 min à 128 kbit/s, 3 min 20 à 320 kbit/s */
#define SON_MIN_BYTES 2048u
#define SON_NAME_MAX 31                     /* zéro final compris */
#define SON_TONE_BASE 16                    /* numéro de sonnerie du premier emplacement */

typedef struct {
    bool used;
    uint32_t size;
    char name[SON_NAME_MAX];
} son_info_t;

/* Lit les en-têtes. À appeler une fois, depuis la tâche principale, avant la tâche de liaison. */
void sons_init(void);
/* false : la flash externe ne répond pas, pas de sons */
bool sons_ready(void);
int sons_count(void);
bool sons_get(int slot, son_info_t *info);
/* Change quand un fichier arrive ou s'en va : les listes affichées sont à refaire */
uint32_t sons_generation(void);
/* Emplacements dont le fichier vient d'être supprimé (un bit chacun), remis à zéro par la lecture :
 * les réveils qui les faisaient sonner reviennent à la cloche (app.c) */
uint8_t sons_take_deleted(void);

/* --- Sonneries proposées : celles du poste, puis les fichiers --------------------------------- */
int ring_count(void);
/* Numéro de sonnerie de la ligne `index` d'une liste, et l'inverse (0 si elle n'existe plus) */
uint8_t ring_id_at(int index);
int ring_index_of(uint8_t id);
const char *ring_name(uint8_t id);

/* --- Réception (tâche de liaison) -------------------------------------------------------------- */
/* Message texte du module. true : il était pour les sons. À appeler avant fwupdate_message(), qui
 * prend tous les messages « FILE … ». */
bool sons_message(const char *msg);
bool sons_rx_active(void);
/* Position du prochain octet attendu */
uint32_t sons_rx_offset(void);
void sons_rx_data(uint32_t offset, const uint8_t *data, uint32_t n);
/* À appeler régulièrement : suite d'une liste, transfert qui n'avance plus */
void sons_poll(void);
/* Avancement de la réception en cours, pour l'écran : false s'il n'y en a pas */
bool sons_rx_progress(char *name, uint32_t name_size, uint8_t *percent);

/* --- Lecture (tâche audio) --------------------------------------------------------------------- */
#define SON_IN 8192u                        /* fenêtre du décodeur sur le fichier */
#define SON_PART 256u                       /* trames converties à la fois */
#define SON_CONV (SON_PART * 6u + 8u)       /* … et ce qu'elles donnent au plus : de 8 à 48 kHz */

typedef struct {
    bool open;
    uint8_t slot;
    uint32_t size, start, pos;              /* taille, premier octet de son, prochain octet à lire */
    uint32_t rate_out;
    uint8_t in[SON_IN];
    uint32_t in_len, in_at;
    uint8_t skip;                           /* octet à passer en tête de la prochaine lecture (début impair) */
    uint32_t dec[1700];                     /* mp3dec_t (minimp3.h), gardé hors de cet en-tête */
    int16_t pcm[1152 * 2];                  /* une trame décodée, stéréo */
    uint32_t pcm_n, pcm_at, pcm_hz;
    int16_t conv[SON_CONV * 2];             /* la même à la fréquence de la sortie */
    uint32_t conv_n, conv_at;
    rs441_t rs;                             /* 44,1 → 48 kHz */
    struct {
        uint32_t hz, step, frac;
        float y[4][2];
    } any;                                  /* les autres fréquences */
    uint32_t mute;                          /* octets passés depuis le dernier son sorti */
    uint32_t starved;                       /* trames demandées depuis le dernier son sorti */
    uint8_t read_errors;
} son_player_t;

/* Ouvre le fichier de l'emplacement. false : il n'y en a pas. */
bool son_open(son_player_t *p, uint8_t slot, uint32_t rate_out);
/* Ajoute (mixe) `frames` trames stéréo dans `out`, multipliées par `gain`. Le fichier reprend au
 * début quand il finit. false : il ne se lit pas (flash en panne, pas de son dedans), ou rien n'en
 * est sorti depuis deux secondes, quelle qu'en soit la raison : un réveil ne reste pas muet. */
bool son_render(son_player_t *p, int16_t *out, uint32_t frames, float gain);

/* Une voix de sonnerie : sonnerie du poste ou fichier, derrière la même interface. Un fichier absent
 * ou illisible est remplacé par la cloche : un réveil sonne toujours. Environ 110 Ko : en statique. */
typedef struct {
    bool file;
    uint32_t rate;
    tone_gen_t gen;
    son_player_t son;
} ring_voice_t;

void ring_voice_init(ring_voice_t *v, uint8_t id, uint32_t rate);
void ring_voice_render(ring_voice_t *v, int16_t *out, uint32_t frames, float gain);

#endif
