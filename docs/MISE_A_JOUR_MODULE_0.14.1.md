# Mise à jour : module 0.14.1 (radio inchangée, 0.15.0)

26 décembre 2026. Correction d'un défaut du module 0.14.0 : page de configuration en service, plus
aucune émission ne se lisait en replay (« Cette émission n'a pas pu être lue »), et la recherche de
mise à jour répondait « GitHub injoignable ». Le module manquait de mémoire vive interne.

| Fichier | Carte | Version |
|---|---|---|
| `outputs/maj-0.15.0-module-0.14.1/bt_modem.bin` | module (ESP32) | 0.14.1 |
| `outputs/maj-0.15.0-module-0.14.1/radio_reveil.bin` | radio (STM32) | 0.15.0, le fichier publié en v0.15.0 |

Seul le module change ; le poste n'installe que lui. Étiquette de la version sur GitHub :
`v0.15.0-module-0.14.1`. Les symboles du module (`symboles/bt_modem.elf`) sont gardés dans le même
dossier, hors du dépôt : ils traduisent les adresses d'un arrêt sur erreur lu dans le journal.

**Cela n'a pas tourné sur une carte.** La panne a été reproduite sur un ESP32 émulé, avec le
message du journal du poste, puis la correction essayée de la même façon (voir « Essais »). Le
Bluetooth et le Wi-Fi ne sont pas émulés : ce que la correction change pour eux n'a été vérifié que
par la lecture du code d'ESP-IDF et de BTstack (voir « Ce qui n'a pas été essayé »).

## Le défaut

Journal du poste du 26 décembre 2026, radio 0.15.0 et module 0.14.0 :

```
12:18:55 M I main: commande : WEB ON                    la page de configuration est mise en service
12:19:00 M E transport_base: Failed to initialize new connection object
12:19:00 R I maj: recherche d'une nouvelle version : GitHub injoignable, ou connexion coupée
12:22:24 M I main: commande : RP PLAY 2701463577 0 1
12:22:24 M E HTTP_CLIENT: Allocation failed             trois fois
12:22:24 R I bt: ← RP ERR 1 FILE
12:22:24 R I replay: arrêt : Cette émission n'a pas pu être lue
```

Les listes d'émissions arrivaient encore : leur connexion à l'Open API, ouverte la première, était
gardée. Toute connexion nouvelle échouait : le fichier d'une émission, la liste d'épisodes du site,
GitHub.

## La cause

L'ESP32 a deux mémoires vives : 140 Ko environ de mémoire interne libres au démarrage, et 4 Mo de
mémoire externe (PSRAM). Le module était réglé pour que `malloc()` ne serve que l'interne
(`CONFIG_SPIRAM_USE_CAPS_ALLOC`), l'externe étant demandée à la main là où c'était prévu : listes,
tampons de son, TLS.

Les bibliothèques d'ESP-IDF, elles, ne connaissent que `malloc()`. Le client HTTP prend deux tampons
de 2 Ko par connexion, TLS 1,8 Ko, BTstack 3,7 Ko par appareil Bluetooth relié. Et la mémoire interne
est aussi la seule que peuvent prendre les piles des tâches (58 Ko pour les neuf tâches du module,
sans compter celles d'ESP-IDF), le contrôleur Bluetooth, le Wi-Fi et FreeRTOS.

D'après le journal, Bluetooth, Wi-Fi et page de configuration en service ensemble, il restait une
dizaine de kilo-octets d'interne, en morceaux : le client HTTP n'y trouvait plus ses 2 Ko. Deux
versions ont amené là :

- le module 0.13.0 a permis d'ouvrir la page de configuration Bluetooth allumé (serveur web :
  12 Ko, dont 8 de pile) ;
- le module 0.14.0 a ajouté le journal : 12 Ko pour l'anneau des traces, 6 Ko de tampons pour la
  page.

La liste de contrôle du replay (`REPLAY_WIFI.md`, § 6) demandait de mesurer la mémoire interne
restante avec Wi-Fi, Bluetooth et HTTPS ensemble. Elle ne l'a jamais été : aucune de ces versions
n'a tourné sur une carte avant d'être publiée.

## Ce qui change

Nouveau fichier `esp32/main/memoire.c`, commun au module et aux bancs d'essai.

1. **`malloc()` se sert de la mémoire externe.** Tout bloc de plus de 1000 octets y va d'abord ; un
   bloc plus petit va d'abord en mémoire interne ; dans les deux cas l'autre mémoire sert de repli.
   C'est `heap_caps_malloc_extmem_enable()`, appelé une fois que la mémoire externe a passé son
   contrôle. Les tampons du client HTTP, le contexte TLS, les liaisons de BTstack et les tables du
   serveur web quittent ainsi la mémoire interne sans qu'on touche à ces bibliothèques.
2. **Quand la mémoire interne est basse (moins de 8 Ko), tous les blocs de `malloc()` vont d'abord
   en mémoire externe**, même les petits, jusqu'à ce qu'elle remonte au-dessus de 14 Ko. Ce qui
   reste d'interne va ainsi à ceux qui ne peuvent rien prendre d'autre : FreeRTOS demande une
   centaine d'octets par verrou ou par file, donc à chaque connexion.
3. **22 Ko de mémoire interne rendus au démarrage.** L'anneau des traces du module (12 Ko) passe en
   mémoire externe ; il garde son contenu d'un redémarrage du programme à l'autre, comme avant
   (`memoire_garde`). Les tampons de la page d'état (6 Ko) et celui de l'annuaire des radios en ligne
   (4 Ko) ne sont plus pris qu'au moment de servir.
4. **Le tampon d'écriture d'une mise à jour du module reste en mémoire interne**, demandé comme tel :
   ESP-IDF écrit la flash 32 octets à la fois depuis un tampon de mémoire externe.
5. **Le journal dit la mémoire.** Une ligne au démarrage ; une dans les cinq secondes qui suivent la
   mise en marche du Bluetooth, la connexion au Wi-Fi et la mise en service de la page ; une à chaque
   nouveau plus bas de la mémoire interne (paliers de 16 à 1 Ko) ; une quand des allocations ont été
   refusées, avec la taille de la dernière :

   ```
   M I memoire: Wi-Fi relié : interne 41200 octets libres (plus grand bloc 18432, au plus bas 39876), externe 4020112 libres
   M W memoire: 3 allocation(s) refusée(s), la dernière de 2048 octets en mémoire interne (heap_caps_malloc) ; interne : …
   ```

   Les chiffres de cet exemple sont inventés : ceux du poste sont à lire dans son journal.
6. Dans la page, « Mémoire libre » ne compte plus la fin de la mémoire du code (5 Ko où ne tiennent
   que des mots de 32 bits, dont personne ne se sert).

| Mémoire interne au démarrage | Module 0.14.0 | Module 0.14.1 |
|---|---|---|
| Variables du programme (`.data`, `.bss`, `.noinit`) | 123,9 Ko | 101,5 Ko |
| Début du tas | `0x3FFDBF70` | `0x3FFD67D0` : **22,4 Ko de plus** |

## Essais

Sur ESP32 émulé (QEMU d'Espressif), le vrai code du module face aux vrais serveurs.

| Essai | Résultat |
|---|---|
| `tests/rpqemu`, mémoire interne ramenée à 10,8 Ko en morceaux de 1,5 Ko, `malloc()` du module 0.14.0 (`SERRE=10000 SANS_REPLI=1`) | la panne du poste : « HTTP_CLIENT: Allocation failed » à chaque demande, 2048 octets refusés, 23 échecs |
| le même, avec la correction (`SERRE=10000`) | 85 contrôles bons, 0 échec, aucune allocation refusée ; tout le replay (listes, MP3, M4A, sauts) ne prend que 3,8 Ko d'interne |
| le même, 3,2 Ko d'interne en miettes de 400 octets (`SERRE=3000 BLOC=400`) | 0 échec ; sans le point 2 ci-dessus : 19 échecs, plus une connexion ne s'ouvrait |
| `tests/pageqemu` : la page, le journal, les sons, un arrêt sur erreur provoqué | 70 contrôles bons ; les traces d'avant l'arrêt sont retrouvées après le redémarrage, l'anneau étant en mémoire externe |
| le même sans mémoire externe (`SANS_EXT=1`) | 70 contrôles bons |
| `tests/wrqemu` : radios en ligne | 102 contrôles bons |
| `tests/majqemu` : la version publiée (v0.15.0) est trouvée, téléchargée, vérifiée et installée | 9 contrôles bons ; le module émulé redémarre sur la version installée |
| Sur Mac : `tests/journal`, `tests/replay`, `tests/btduo` | tout passe |

## Ce qui n'a pas été essayé

- **Le Bluetooth avec ses liaisons en mémoire externe.** BTstack garde pour chaque appareil relié un
  bloc de 3,7 Ko, où il recolle les paquets reçus ; ce bloc sera désormais en mémoire externe, un
  peu plus lente. Rien dans le code ne s'y oppose (BTstack n'y touche que depuis sa tâche), mais le
  son reçu d'un téléphone et envoyé à une enceinte n'a pas été écouté ainsi.
- **Le Wi-Fi** : le calibrage de la radio (1,9 Ko, lu en mémoire des réglages au démarrage) et des
  blocs de WPA passent en mémoire externe.
- **La mémoire interne réellement libre sur le poste.** Les 10 Ko viennent de ce que le journal
  montre échouer et réussir, pas d'une mesure. La version 0.14.1 l'écrit dans le journal.

Si la nouvelle version ne démarre pas ou ne retrouve pas la liaison avec la radio, le poste revient
seul à la 0.14.0 (version à l'essai, `update.c`). Un défaut du seul Bluetooth, lui, ne provoque pas
ce retour.

## À vérifier sur le poste

1. Réglages → Wi-Fi (la page est mise en service), puis écouter une émission en replay : elle se lit.
2. Réglages → Mise à jour → rechercher : la réponse n'est plus « GitHub injoignable ».
3. Écouter le téléphone en Bluetooth, puis envoyer le son à l'enceinte : pas de coupures nouvelles.
4. Télécharger le journal par la page et y lire les lignes `memoire:` : les octets d'interne libres
   de la ligne « Wi-Fi relié, page en service », et s'il y a des lignes « allocation(s) refusée(s) »
   ou « mémoire interne basse ».

## Fichiers

Module : `esp32/main/memoire.c`, `memoire.h` (nouveaux), `main.c`, `traces.c`, `update.c`,
`replay.c`, `link.c`, `net.c`, `bt.c`. Bancs : `tests/rpqemu` (mode mémoire serrée), `tests/pageqemu`
(mémoire externe, `SANS_EXT`), `tests/majqemu`, `tests/wrqemu`, `tests/btduo`.
