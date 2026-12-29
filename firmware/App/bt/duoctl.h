/* Poste et enceinte ensemble : qui joue quoi quand une enceinte Bluetooth est en marche.
 *
 * Tient les réglages de l'enceinte reliée (son profil, storage/spkprof.h : retard du poste, volume
 * retiré de chaque côté), les applique à la sortie audio (audio/duo.h), lance les bips de mesure
 * (audio/bips.h) et répond à la page de mesure du module, qui règle tout cela avec le micro d'un
 * téléphone.
 *
 * Messages du module (événements) :
 *   SYNC ?                                  où en est la radio
 *   SYNC BIPS <cycles> <poste> <enceinte>   lance les bips de mesure, 1 à 30 cycles de 4 s, chaque côté à son
 *                                           niveau : dixièmes de dB sous le plein niveau, 0 à -900. Où que
 *                                           soit le volume d'écoute, mais jamais plus que le volume maximal
 *                                           réglé. SYNC BIPS 0 les arrête ; sans niveaux, -125 des deux côtés
 *   SYNC ESSAI <cycles>                     bips d'essai à l'oreille, avec le retard et l'équilibre réglés
 *   SYNC REGLE <retard> <poste> <enceinte> <mesuré>
 *                                           retard du poste en ms (0 à 1000), volumes en dixièmes de dB
 *                                           (0 à -250) ; gardés dans le profil de l'enceinte. Mesuré : 1 si
 *                                           ces valeurs viennent du micro, 0 si on les a réglées à la main
 *   SYNC MODE <0-3>                         duo_mode_t
 * Réponses de la radio (commandes), à chaque message et à chaque changement :
 *   SYNC ETAT <phase> <mode> <retard> <poste> <enceinte> <mesuré> <niveau du poste> <niveau de l'enceinte>
 *                                           phase 0 : pas d'enceinte en marche, 1 : prête, 2 : bips en cours ;
 *                                           les niveaux sont ceux des bips en cours, une fois bornés (0 et 0
 *                                           sans bips), dont la page a besoin pour comparer les deux côtés
 *   SYNC ERR ENCEINTE | ARG | REVEIL | VEILLE | SON
 *                                           pas d'enceinte ; demande illisible ou hors bornes ; un réveil ou un
 *                                           minuteur sonne ; poste en veille (son ampli est coupé) ; la station écoutée n'est pas à 48 kHz (les bips n'auraient pas leur durée)
 *
 * Depuis la radio 0.19.0, le retard se mesure aussi sans téléphone, par les micros de la carte du module
 * (esp32/main/micro.h, module 0.18.0), et cette mesure se refait à chaque connexion de l'enceinte : son
 * retard change d'une connexion à l'autre. Depuis la radio 0.20.0 (module 0.19.0) elle se fait dans le
 * silence, sur un bip de 20 ms, celui de l'enceinte à son plein niveau :
 *
 *   1. le programme se tait des deux côtés (audio_out_flash_mute), et le reste jusqu'à la fin de la mesure,
 *      tous essais compris ;
 *   2. quand l'enceinte a fini de jouer ce qui était parti vers elle (son retard, le plus long attendu, plus
 *      150 ms de vrai silence), la radio demande une écoute au module ;
 *   3. à son « MIC PRET », un « bip éclair » part au même échantillon dans le poste et vers l'enceinte
 *      (audio_out_flash_fire), et le module dit de combien celui de l'enceinte est arrivé après l'autre :
 *      c'est le retard du poste ;
 *   4. le retard est appliqué, puis le programme reprend.
 * Le silence dure deux secondes pour une enceinte déjà mesurée, trois la première fois.
 *
 * Depuis la radio 0.20.1, l'enceinte qui vient de se relier ne reçoit rien d'autre que ces bips tant que cette
 * première mesure n'est pas finie (audio_out_tap_hold) : ni le programme, ni les signaux du poste. Le poste,
 * lui, joue comme d'habitude jusqu'au silence de la mesure. Elle joue quand même, avec le retard gardé, quand
 * la mesure ne peut pas se faire bientôt : le poste se tait (réglage, volume à zéro ou sous le seuil de son
 * ampli), un réveil ou un minuteur sonne, la station n'est pas à 48 kHz, la mesure a manqué, a été abandonnée
 * ou n'est pas demandée « à chaque connexion » ; et, garde-fou, au bout de 45 s où le poste joue sans elle.
 * Pendant les silences, un son de 30 Hz que l'on n'entend pas tient son ampli éveillé (bips.h) ; le 120 Hz
 * d'avant, qui s'entendait, ne revient qu'à l'essai qui suit un bip de l'enceinte pas entendu.
 *
 *   vers le module :  MIC ECOUTE <durée> <min> <max> <bip>   écoute de cette durée ; le bip de l'enceinte est
 *                                                      attendu de min à max après celui du poste ; durée des
 *                                                      bips ; tout en ms
 *                     MIC ANNULE                       le bip n'a pas été joué, ou a été coupé : rien à en tirer
 *   du module :       MIC PRET <bip>                   il enregistre, et cherchera des bips de cette durée : le
 *                                                      bip éclair part. Sans durée (module 0.18) : il cherche
 *                                                      des bips de 80 ms, la mesure est abandonnée
 *                     MIC OK <retard> <poste> <enceinte> <net poste> <net enceinte> <fond>
 *                     MIC ERR <mot> <poste> <net poste> <net enceinte> <crête>      (micro.h)
 *                     MIC REFAIRE <ms>                 le son vers l'enceinte a été interrompu ce temps (liaison
 *                                                      Bluetooth bloquée, téléphone qui se relie) : son retard a
 *                                                      pu changer. La mesure est refaite cinq secondes après la
 *                                                      dernière interruption, jamais moins d'une minute après
 *                                                      la précédente (puis deux minutes, quatre… quand les
 *                                                      interruptions se suivent), si le réglage « à chaque
 *                                                      connexion » est mis
 *
 * Radio 0.20.2. Deux choses de plus refont la mesure, sans rien demander au module :
 *   - la radio voit elle-même que le module a manqué de son pour l'enceinte (son anneau vide dans un relevé de la
 *     liaison, btlink.c) : il a joué du silence à la place, ce que « MIC REFAIRE » ne signalait pas ;
 *   - une mesure d'office qui change le retard de plus de 10 ms est contrôlée trente secondes plus tard, programme
 *     revenu, trois fois au plus : le retard d'une enceinte juste après sa connexion ou après une interruption
 *     n'est pas toujours celui qu'elle garde ensuite. Le profil de l'enceinte ne garde que le retard contrôlé.
 *
 * L'écoute est courte, autour du retard connu, quand l'enceinte a déjà été mesurée ; longue (100 à 1000 ms)
 * la première fois, au second essai quand le premier n'a rien trouvé, et après une interruption. Le bip de
 * l'enceinte part à fond, où que soit le volume d'écoute, et n'est baissé (de 12 dB) que s'il sature les
 * micros. Celui du poste, que les micros entendent de tout près, se règle seul d'une mesure à la suivante
 * pour arriver à -30 dB au micro, jamais plus de 6 dB au-dessus du gain où le poste joue le programme ; son
 * niveau est gardé dans les réglages. Les volumes ne se règlent pas ainsi : des micros enfermés dans le
 * poste n'entendent pas ce qu'on entend dans la pièce.
 *
 * Partagé avec le simulateur ; sans matériel : make -C tests/duo. */
#ifndef DUOCTL_H
#define DUOCTL_H

#include <stdbool.h>
#include <stdint.h>

#define DUOCTL_MODULE_MIN "0.17.2"  /* première version du module dont la page règle d'abord les volumes */
#define DUOCTL_BIPS_MAX 30
#define DUOCTL_BIPS_LEVEL (-125)    /* niveau des bips quand la page n'en dit rien (module 0.17.0 et 0.17.1) */
/* Essai à l'oreille : le plus fort des deux, en général le poste, reste à ce niveau, l'autre monte au sien */
#define DUOCTL_EAR_LEVEL (-120)
/* Équilibre d'une enceinte jamais réglée : le poste 12 dB plus bas qu'elle. Au même niveau, une petite
 * enceinte (KALLSUP, poste du 27/12/2026) ne s'entendait presque pas à côté de lui. */
#define DUOCTL_LOCAL_DEFAULT 120

/* Mesure par les micros du module */
#define DUOCTL_MIC_MODULE_MIN "0.19.0"      /* première version du module qui cherche le bip de 20 ms */
#define DUOCTL_MIC_SETTLE_MS 3000u      /* après la connexion : le temps que l'avance du module et celle de l'enceinte se posent */
#define DUOCTL_MIC_TRIES 2              /* à la connexion : un essai, et un second, écoute longue, s'il n'a rien trouvé */
#define DUOCTL_MIC_TRIES_ASKED 5        /* demandée à l'écran : jusqu'à deux mesures d'accord */
#define DUOCTL_MIC_AGREE_MS 8           /* « d'accord » : à 8 ms près, bien en dessous de ce que l'oreille sépare */
#define DUOCTL_MIC_LOCAL (-300)         /* niveau d'origine du bip du poste, dixièmes de dB */
#define DUOCTL_MIC_REMOTE 0             /* celui de l'enceinte : à fond */

typedef enum {
    DUOCTL_MIC_NONE = 0,        /* rien à dire */
    DUOCTL_MIC_RUNNING,         /* en cours */
    DUOCTL_MIC_OK,              /* retard mesuré, et appliqué */
    DUOCTL_MIC_FAILED,          /* manqué : voir la raison */
} duoctl_mic_t;

typedef enum {
    DUOCTL_WHY_NONE = 0,
    DUOCTL_WHY_SPEAKER,         /* pas d'enceinte en marche */
    DUOCTL_WHY_STANDBY,         /* poste en veille */
    DUOCTL_WHY_RINGING,         /* un réveil ou un minuteur sonne */
    DUOCTL_WHY_SOUND,           /* rien ne joue encore, volume à zéro, ou station qui n'est pas à 48 kHz */
    DUOCTL_WHY_BIPS,            /* des bips de mesure ou d'essai jouent déjà */
    DUOCTL_WHY_MODULE,          /* le module ne répond pas, ou sa version est antérieure à 0.18.0 */
    DUOCTL_WHY_CODEC,           /* ses micros ne se mettent pas en marche */
    DUOCTL_WHY_LOCAL,           /* ils n'ont pas entendu le bip du poste */
    DUOCTL_WHY_REMOTE,          /* ni celui de l'enceinte */
    DUOCTL_WHY_LOUD,            /* celui de l'enceinte était trop fort pour eux */
    DUOCTL_WHY_BUSY,            /* le module manque de mémoire en ce moment (Wi-Fi, replay, page) */
    DUOCTL_WHY_UNSTABLE,        /* deux mesures de suite ne sont jamais tombées d'accord */
} duoctl_why_t;

typedef struct {
    bool speaker;               /* une enceinte joue le son du poste */
    bool awake;                 /* le poste est en marche : la mesure est possible */
    bool profile;               /* les réglages sont ceux d'une enceinte connue (reliée, ou gardée et absente) */
    uint8_t mode;               /* duo_mode_t (réglage général) */
    uint16_t delay_ms;          /* retard du haut-parleur du poste */
    uint8_t vol_local;          /* dixièmes de dB dont le poste reste en dessous de l'enceinte, 0 à 250 */
    uint8_t vol_remote;         /* ou elle en dessous de lui */
    bool measured;              /* retard et volumes viennent d'une mesure au micro */
    uint8_t bips;               /* cycles de bips encore à jouer */
    bool ear;                   /* ce sont des bips d'essai à l'oreille */
    uint8_t mic;                /* duoctl_mic_t : la mesure par les micros du module, depuis la connexion */
    uint8_t mic_why;            /* duoctl_why_t, si elle a manqué */
    uint8_t mic_try;            /* essai en cours, à partir de 1 */
    bool mic_asked;             /* elle a été demandée à l'écran */
    bool mic_auto;              /* réglage : la refaire à chaque connexion de l'enceinte */
    uint16_t mic_ms;            /* le retard qu'elle a trouvé */
    uint32_t seq;               /* change à chaque changement */
} duoctl_status_t;

/* Au démarrage, après settings_init() : lit les profils gardés */
void duoctl_init(void);

void duoctl_get(duoctl_status_t *out);

/* Depuis l'interface. Retard et volumes vont au profil de l'enceinte connue, qui n'est plus « mesuré » ;
 * sans enceinte connue, le retard est celui d'origine (settings_t.spk_delay) et les volumes n'ont pas d'objet. */
void duoctl_set_mode(uint8_t mode);
void duoctl_set_delay(uint16_t ms);
void duoctl_set_volumes(uint8_t local, uint8_t remote);
/* Bips d'essai à l'oreille, deux minutes au plus : le retard et les volumes changés pendant qu'ils jouent
 * s'entendent aussitôt. false : refusés (pas d'enceinte, poste en veille, réveil qui sonne, son autre que 48 kHz) */
bool duoctl_ear(bool on);
/* Mesure par les micros du module, demandée à l'écran : refaite jusqu'à ce que deux mesures de suite tombent
 * d'accord. Rend DUOCTL_WHY_NONE si elle est lancée (la suite se lit dans duoctl_get), sinon ce qui l'empêche.
 * Le poste doit jouer avec l'enceinte : à l'appelant de quitter d'abord « le poste se tait ». */
duoctl_why_t duoctl_mic_start(void);
void duoctl_mic_cancel(void);
/* Réglage : la refaire d'office à chaque connexion de l'enceinte (d'origine : oui) */
void duoctl_mic_auto(bool on);
/* et les profils modifiés sont écrits de là, à l'écart du son (deux secondes après le dernier geste) */
void duoctl_poll(void);

/* Depuis la tâche de liaison */
void duoctl_link(bool up);
bool duoctl_event(const char *msg);     /* true : c'était un message SYNC */
/* Le son vers l'enceinte a été interrompu `ms` millisecondes, pour la raison `what` (une ligne du journal) : son
 * retard sera mesuré de nouveau, comme après un « MIC REFAIRE » du module. Tâche de liaison. */
void duoctl_disturbed(uint32_t ms, const char *what);
/* À chaque tour : `speaker_on` l'enceinte joue, `addr` son adresse telle que le module la donne (vide ou
 * NULL si aucune n'est gardée), `ringing` un réveil ou un minuteur sonne, `awake` le poste est en marche (en
 * veille son ampli est coupé : pas de mesure) */
void duoctl_tick(bool speaker_on, const char *addr, bool ringing, bool awake);

#endif
