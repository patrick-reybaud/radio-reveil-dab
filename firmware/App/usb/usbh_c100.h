/* Hôte USB et classe « C100 » : dongle DAB wRadio C100 (16c0:05dc, classe constructeur,
 * bulk OUT 0x02 / IN 0x82). Tout s'exécute dans la tâche radio : usb_host_poll() fait avancer
 * l'énumération, c100_xfer() fait une transaction commande/réponse bloquante. */
#ifndef USBH_C100_H
#define USBH_C100_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void usb_host_init(void);
void usb_host_poll(void);
/* Coupe ou rétablit le 5 V du port (veille). */
void usb_host_power(bool on);
/* Arrêt complet : 5 V coupé, hôte et cœur USB remis à zéro, horloges coupées. Seul usb_host_init()
 * le relance. Pour un récepteur qui ne répond plus : un simple arrêt du 5 V garde l'état du cœur USB. */
void usb_host_shutdown(void);
/* Un appareil est branché sur le port, prêt ou non (c100_present() dit s'il est prêt) */
bool usb_host_attached(void);

/* État du port en une ligne, pour le journal quand le récepteur manque */
void usb_host_diag(char *out, size_t size);

/* Dongle énumérés et prêt à recevoir des commandes */
bool c100_present(void);
/* Nom du produit lu à l'énumération */
const char *c100_product(void);

/* Envoie cmd puis lit la réponse (rounded à 64 octets, reply doit faire au moins
 * reply_max arrondi au multiple de 64 supérieur). Retourne la longueur reçue, -1 si erreur
 * ou délai dépassé. */
int c100_xfer(const uint8_t *cmd, uint16_t cmd_len, uint8_t *reply, uint16_t reply_max, uint32_t timeout_ms);

#endif
