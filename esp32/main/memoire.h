/* Mémoire vive du module.
 *
 * L'ESP32 a deux mémoires : l'interne (environ 140 Ko de libres au démarrage) et l'externe (PSRAM,
 * 4 Mo). L'interne est la seule que peuvent prendre les piles des tâches, le contrôleur Bluetooth,
 * le Wi-Fi et FreeRTOS ; avec le Bluetooth, le Wi-Fi, la page de configuration et le replay
 * ensemble, il n'en reste qu'une dizaine de kilo-octets. Tout ce qui peut vivre en mémoire externe
 * doit donc y aller : c'est ce que règle memoire_init().
 *
 * Module 0.14.0 : malloc() ne servait que l'interne. Page de configuration ouverte, le client HTTP
 * n'y trouvait plus ses deux tampons de 2 Ko (« HTTP_CLIENT: Allocation failed ») : aucune émission
 * ne se lisait, et la recherche de mise à jour répondait « GitHub injoignable ».
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

/* malloc(), calloc() et realloc() : un bloc plus grand que cela va d'abord en mémoire externe, un
 * bloc plus petit d'abord en mémoire interne ; dans les deux cas l'autre mémoire sert de repli.
 * Quand la mémoire interne est basse, tous vont d'abord en mémoire externe (memoire_poll). */
#define MEMOIRE_INTERNE_MAX 1000u

/* Contrôle la mémoire externe et règle qui s'en sert (malloc, TLS). À appeler une fois, au
 * démarrage, après nvs_flash_init() : la mémoire des réglages garde ses tables en mémoire interne. */
void memoire_init(void);

/* La mémoire externe est là et a passé son contrôle */
bool memoire_ext_ok(void);

/* Un bloc de `n` octets pour toute la vie du programme, en mémoire externe si elle est bonne, en
 * mémoire interne sinon. `*kept` : le programme vient de redémarrer sans coupure de courant et ce
 * bloc est au même endroit qu'avant ; son contenu est donc celui que le programme y avait laissé
 * (à l'appelant de le vérifier). Un seul bloc de cette sorte, à demander avant toute autre
 * allocation (traces.c). NULL s'il n'y a plus de mémoire. */
void *memoire_garde(size_t n, bool *kept);

/* Écrit dans le journal ce qu'il reste de mémoire ; `when` dit à quel moment */
void memoire_trace(const char *when);

/* Demande cette ligne au prochain memoire_poll(), pour un moment où la mémoire vient de baisser.
 * Ne fait que lever un drapeau : s'appelle de n'importe quelle tâche, même à petite pile (la
 * connexion au Wi-Fi est annoncée dans la tâche des événements d'ESP-IDF, qui n'a que 2,3 Ko). */
enum { MEMOIRE_BT = 1, MEMOIRE_WIFI = 2, MEMOIRE_PAGE = 4 };
void memoire_note(unsigned what);

/* À appeler de temps en temps, depuis une seule tâche : règle malloc() selon ce qu'il reste de
 * mémoire interne, écrit dans le journal les allocations refusées depuis le dernier appel et un
 * nouveau plus bas de la mémoire interne */
void memoire_poll(void);
