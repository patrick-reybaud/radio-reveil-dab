/* Pilote du récepteur DAB wRadio C100, protocole « high-level » (firmware >= 5).
 * Portage de dab_test/c100.py : mêmes commandes, mêmes délais. */
#ifndef C100_H
#define C100_H

#include <stdbool.h>
#include <stdint.h>

#define C100_FIC_LEN 384

typedef struct {
    uint16_t msc;     /* octets MSC en attente */
    uint16_t fic;     /* octets FIC en attente */
    uint16_t pkt;
    uint16_t signal;  /* 0 = parfait */
} c100_status_t;

/* echo, version, identify (+ initialisation double antenne si C2D) */
bool c100_init(void);
uint8_t c100_fw(void);
const char *c100_ident(void);

bool c100_stream(bool on);
/* Retourne true si le récepteur répond « verrouillé ». false ne prouve rien : il est souvent calé quand
 * même, et le montre dès qu'une écoute est lancée (accord.h). */
bool c100_tune(uint32_t khz, int attempts);
/* Fréquence où il se trouve : celle du dernier ordre auquel il a répondu, 0 si on ne sait pas */
uint32_t c100_khz(void);
/* Dernière réponse à un ordre d'accord, octets 1 à 4 : le premier vaut 1 si c'est verrouillé, on ne
 * connaît pas le sens des autres (écrits au journal pour l'apprendre) */
void c100_tune_reply(uint8_t out[4]);
bool c100_status(c100_status_t *st);
bool c100_read_fic(uint8_t fic[C100_FIC_LEN]);
/* Lit au plus n octets de MSC (n <= C100_MSC_MAX). Retourne le nombre lu, -1 si erreur. */
#define C100_MSC_MAX 1024
int c100_read_msc(uint8_t *out, uint16_t n);
bool c100_start_audio(uint32_t khz, uint16_t bitrate, uint8_t subch);
bool c100_stop(void);

/* Bande III */
typedef struct {
    const char *name;
    uint32_t khz;
} dab_channel_t;
extern const dab_channel_t dab_channels[];
extern const int dab_channel_count;

#endif
