/* La page de configuration en HTTPS, sur le même serveur et le même port que HTTP.
 *
 * Un navigateur ne prête le micro du téléphone, ni ses boutons de partage, qu'à une page reçue en
 * HTTPS. La page s'ouvre donc aussi à https://<adresse du poste>:80/ : le premier octet reçu sur une
 * connexion dit si c'est une demande en clair ou le début d'un échange chiffré, et la connexion est
 * traitée en conséquence. Un second serveur sur le port habituel (443) aurait demandé une tâche de
 * plus et sa pile de 10 Ko en mémoire interne, que le module n'a pas à donner (memoire.h).
 *
 * Le certificat est fait par le module lui-même, pour son adresse, à la première demande en HTTPS, et
 * gardé en NVS. Aucune autorité ne le garantit : le navigateur affiche un avertissement, à passer une
 * fois. L'échange est chiffré, mais rien ne prouve au téléphone qu'il parle bien au poste : c'est ce
 * que valait déjà la page en HTTP, pas moins.
 */
#pragma once

#include "esp_http_server.h"

/* Règle la configuration du serveur avant httpd_start(). Sans mémoire externe, le serveur reste en
 * HTTP seul : un échange chiffré prend une quarantaine de kilo-octets. */
void https_prepare(httpd_config_t *cfg);
