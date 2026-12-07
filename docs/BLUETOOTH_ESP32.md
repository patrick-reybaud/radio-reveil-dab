# Bluetooth : liaison ESP32-Audio-Kit ↔ STM32H747I-DISCO (étude, phase 10)

Étude du 7 décembre 2026, deuxième version. Proposition à valider, rien n'est encore câblé ni codé.

> **Ce qui change par rapport à la première version.** Elle proposait de l'I2S sur le connecteur
> STMod+ et le disait accessible par l'intérieur du boîtier : c'est faux. Le STMod+ est du côté de
> l'écran, coudé, sur le bord de la carte qui touche presque la joue droite. La liaison passe donc par
> un **shield Arduino et une nappe**, avec tout l'audio dans l'UART (§1). L'I2S est gardé en variante
> (§7).

Objectifs :

1. **Téléphone → radio-réveil** (A2DP *sink*) : écouter la musique du smartphone sur le haut-parleur.
   L'appairage se lance depuis l'écran de la Discovery.
2. **Radio-réveil → enceinte Bluetooth** (A2DP *source*) : envoyer la radio (DAB ou téléphone) vers une
   enceinte BT, en plus du haut-parleur intégré.

Sources : UM2411 rév. 8 (figures 5 et 6, tableaux 11, 21, 23 et 26), schéma Ai-Thinker
ESP32-Audio-Kit V2.2 du 9/4/2019 (copie locale : `Workspace_MAPA/hardware/docs/audiokit/`),
référence A2DP d'ESP-IDF 5.5, BSP et firmware de ce dépôt, maquette `mechanical/`.

---

## 1. Recommandation

**Un shield Arduino sur la Discovery, une nappe 14 points vers la barrette 2×7 de l'Audio Kit, et une
seule liaison UART qui transporte les commandes et l'audio compressé (trames SBC).**

| Fonction | Côté Discovery | Côté Audio Kit |
|---|---|---|
| Commandes, événements et audio dans les deux sens | **UART8** sur l'Arduino **D0 / D1**, 921 600 bauds | UART2 de l'ESP32 sur **IO22 / IO21** |
| Marche/arrêt de l'ESP32 (veille de la radio) | **PJ0** (Arduino **D7**), drain ouvert | **RST** (= EN) |
| Masse | GND de l'Arduino | GND |

Aucune soudure sur la Discovery ni sur l'Audio Kit : le shield s'enfiche sur les quatre barrettes
Arduino, la nappe s'enfiche sur la barrette 2×7.

Pourquoi l'audio compressé plutôt que de l'I2S :

- **L'I2S n'existe pas sur les connecteurs Arduino** (§2), et le STMod+ qui le porte est inaccessible
  dans le boîtier.
- **Le Bluetooth transporte déjà du SBC.** ESP-IDF 5.5 sait remettre les trames reçues du téléphone
  sans les décoder (`esp_a2d_sink_register_audio_data_callback`) et envoyer à l'enceinte des trames
  déjà encodées (`esp_a2d_source_audio_data_send`). L'ESP32 devient un simple modem Bluetooth.
- **Le débit tombe de 190 ko/s à 45 ko/s environ** dans chaque sens : un UART ordinaire suffit, deux
  fils de signal au lieu de six.
- **Plus aucun rééchantillonnage asynchrone.** Le STM32 décode le SBC comme il décode l'AAC du DAB,
  et suit l'horloge du téléphone avec le mécanisme qui suit déjà celle du DAB (correction de la
  PLL2 selon le remplissage du tampon). Vers l'enceinte, c'est le STM32 qui cadence les trames.
- **Synchronisation des enceintes conservée** : le STM32 envoie le son sans retard vers le Bluetooth
  et ne retarde que son propre haut-parleur (§5).
- Les jacks de l'ESP32 ne servent pas : le point ouvert de `mechanical/README.md` sur leur
  dégagement disparaît. Le codec ES8388 de l'Audio Kit reste inutilisé.

---

## 2. Ports d'extension de la Discovery

Broches déjà prises par le firmware ou le BSP : USART1 PA9/PA10 (console ST-LINK), USB OTG HS ULPI
(PA3, PA5, PB0, PB1, PB5, PB10–PB13, PC0, PH4, PI11), SAI1 + WM8994 (PE2–PE6, PG7), I2C4 PD12/PD13
(WM8994, tactile), joystick PK2–PK6, tactile INT PK7, Wakeup PC13, LCD PG3/PJ12, SDRAM, QSPI.
**Aucune broche des connecteurs Arduino, STMod+ ou Pmod n'est utilisée.**

| Connecteur | Où il est | Ce qu'il offre | Verdict |
|---|---|---|---|
| **Arduino CN5 / CN6 / CN8 / CN9** (femelles 2,54 mm) | Face composants, tournée vers l'intérieur du boîtier | D0/D1 = **UART8** RX/TX (PJ9/PJ8), D2–D13 en GPIO, SPI5, A0–A5, +5 V, GND | **Retenu.** Accessible, tient un shield par 32 broches. Pas d'I2S : SPI5 n'a pas ce mode, et aucune interface I2S ou SAI n'a toutes ses broches ici. |
| **STMod+ P2** (2×10 coudé) | Face écran, bord droit de la carte vu de face | I2S2 complet sur les broches 8 / 9 / 18 / 19 (PB15 / PB14 / PD3 / PB9), USART6 sur 11 / 17 (PC6 / PC7), sans pont de soudure | **Inaccessible** : dans la maquette, ce bord est à 2 mm de la joue droite (`play`). Voir §7. |
| **Pmod P3** (2×6 coudé) | Même bord que le STMod+ | USART2 ou SPI2 selon les ponts SB31–SB38 | Inaccessible, même raison. |
| CN17 audio, caméra P1 | — | DFSDM, DCMI | Non. |
| Entrée ligne bleue CN10, sortie verte CN11 | Face composants | Analogique (WM8994) | Repli seulement (§7). |

L'Audio Kit garde sa propre alimentation 5 V depuis le convertisseur Bauer. Seule la masse est
commune ; le 3,3 V n'est pas relié entre les cartes.

---

## 3. Broches de l'ESP32-Audio-Kit V2.2

Lu sur le schéma (feuilles *Power* et *Audio*). Le schéma dessine trois connecteurs, P2 (6 broches),
P3 (6) et P4 (2), soit 14 broches : c'est la barrette **2×7** relevée sur la carte dans le projet
MAPA. **L'ordre des broches sur la barrette n'est pas donné par le schéma : à relever sur la
sérigraphie.**

| Broche | Charge sur la carte | Usage ici |
|---|---|---|
| **IO22** | LED D4 vers le 3,3 V | UART ESP32 → radio (la LED clignote avec le trafic) |
| **IO21** | Commande des deux petits amplis HP de la carte, avec tirage à la masse | UART radio → ESP32 |
| **RST** | EN du module, bouton et condensateur | Marche/arrêt par le STM32 |
| GND | — | Masse |
| IO19, IO23, IO18, IO5 | Circuit des touches KEY3–KEY6 : résistance série vers un nœud qui porte un condensateur anti-rebond. **Les valeurs ne figurent pas sur le schéma.** | Non utilisées. À éviter pour tout signal rapide tant que la capacité n'est pas mesurée. |
| RXD0, TXD0, IO0 | UART0 du CH340 (port USB de programmation), broche de démarrage | Non utilisées : la programmation reste possible par l'USB. |
| 3V3 | — | **Non relié** sur le shield. |

Remarque : au repos, une ligne UART est à l'état haut, ce qui active les deux petits amplis de
l'Audio Kit (sans haut-parleur branché : quelques mA). Inverser la polarité de l'UART, option que
les deux microcontrôleurs proposent, les garde éteints.

---

## 4. Le shield et la nappe

**Shield** (circuit imprimé 2 couches, environ 56 × 53 mm, commandable chez JLCPCB) :

- quatre barrettes mâles 2,54 mm (10 + 8 + 8 + 6 broches) vers CN5, CN6, CN8 et CN9 ; seules D0, D1,
  D7 et la masse sont câblées, les autres ne servent qu'à la tenue ;
- une embase HE10 **2×7 coudée**, avec détrompeur, brochée comme la barrette de l'Audio Kit ;
- une résistance série de 100 Ω sur chacune des trois lignes : elle amortit les fronts et rend sans
  danger une nappe branchée à l'envers côté Audio Kit (barrette sans détrompeur) ;
- pastilles de test ; en option, un bornier 2 points sur D8 pour la commande de mise en veille de
  l'ampli TPA3118, déjà prévue.

| Signal | Sens | Broche MCU | Arduino | Audio Kit |
|---|---|---|---|---|
| UART radio → ESP32 | → | PJ8, UART8_TX (AF8) | D1 (CN6-2) | IO21 |
| UART ESP32 → radio | ← | PJ9, UART8_RX (AF8) | D0 (CN6-1) | IO22 |
| Marche/arrêt ESP32 | → | PJ0, drain ouvert | D7 (CN6-8) | RST |
| Masse | — | GND | CN8-6, CN8-7, CN5-7 | GND |

**Nappe** : 14 conducteurs au pas de 1,27 mm, un connecteur HE10 femelle 2×7 à chaque bout, 15 à
20 cm pour pouvoir ouvrir le dos (Discovery sur la façade, ESP32 sur le dos).

**Encombrement** : le shield et son embase coudée ajoutent environ 12 mm derrière les connecteurs
Arduino. D'après les paramètres de la maquette, il reste plus de 30 mm jusqu'à l'ESP32 de la
variante basse (entretoises de 35 mm). À confirmer en ajoutant le shield au modèle.

---

## 5. Fonctionnement

### Chemin audio

- **Téléphone → radio.** L'ESP32 transmet les trames SBC telles qu'il les reçoit, avec la
  configuration négociée (fréquence, mode, bitpool). Le STM32 les décode, ramène le 44,1 kHz à
  48 kHz par un rééchantillonnage à rapport fixe (160/147), et verse le résultat dans le tampon PCM
  existant. La correction de la PLL2 suit alors l'horloge du téléphone comme elle suit celle du DAB.
- **Radio → enceinte.** Le STM32 encode en SBC à 48 kHz le mixage courant, **non retardé**, et envoie
  les trames à sa propre cadence ; l'ESP32 les remet à l'enceinte. La norme A2DP impose aux
  récepteurs d'accepter 44,1 et 48 kHz. Si une enceinte refusait le 48 kHz, le STM32
  rééchantillonnerait vers 44,1 kHz avant d'encoder.
- **Retard du haut-parleur intégré** : réglable (0 à 500 ms, mémorisé par enceinte), appliqué
  seulement à la sortie SAI1 quand une enceinte BT est active. Réglage à l'oreille depuis l'écran.

Le codec SBC (encodeur et décodeur, quelques milliers de lignes de C en virgule fixe) est léger
devant le décodage HE-AAC que le M7 fait déjà.

### Protocole UART

Trames binaires : marqueur, type, longueur, charge utile, CRC-16. Quatre types :

- **commande** (radio → ESP32) et **événement** (ESP32 → radio), en texte ;
- **audio entrant** (trames SBC du téléphone) ;
- **audio sortant** (trames SBC vers l'enceinte), envoyé trame par trame par le STM32, ce qui évite
  de saturer la file de réception de l'ESP32.

Exemples de commandes et d'événements :

```
→ BT VISIBLE 1                       rendre la radio visible (« Tuner 1975 ») pendant 2 min
← EVT PAIR_CONFIRM 482913 "Pixel 8"   le code s'affiche, OK / Annuler à l'écran
→ BT PAIR_REPLY 1
← EVT SINK_CONNECTED 3c:..:9a "Pixel 8"
← EVT SINK_CONFIG sbc 44100 joint 53   configuration du flux entrant
← EVT META "Artiste" "Titre" "Album" 215000   métadonnées AVRCP, affichées comme le DLS
→ AVRCP PLAY | PAUSE | NEXT | PREV     boutons de l'écran vers le téléphone
→ BT SCAN                             recherche d'enceintes
← EVT FOUND 00:..:11 -61 "JBL Flip 5"
→ BT CONNECT_SPK 00:..:11
← EVT SPK_CONNECTED 00:..:11 mtu=672
→ BT FORGET 00:..:11
```

Les clés d'appairage sont gardées en NVS par l'ESP32 ; le STM32 garde les noms, le retard de
synchronisation et l'enceinte préférée dans ses réglages.

### Écran

Nouvel écran plein écran « Bluetooth » (même en-tête, X rouge) :

- **Téléphone** : bouton « Appairer un téléphone » (visibilité + code à confirmer), liste des
  téléphones connus, source « Bluetooth » à côté du DAB sur l'écran radio, avec titre, artiste et
  boutons lecture/pause/suivant.
- **Enceintes** : « Rechercher », liste avec force du signal, connexion d'un appui, curseur
  « Retard du haut-parleur », interrupteur « Haut-parleur intégré » (enceinte seule ou les deux).

### Veille

En veille (Stop), le STM32 tient RST de l'ESP32 à la masse : l'ESP32 et son Bluetooth sont arrêtés.
Au réveil, il le relâche et l'ESP32 se reconnecte à la dernière enceinte si l'option est active.

---

## 6. Limites à connaître

- **Une seule enceinte BT par ESP32.** « Plusieurs enceintes » veut dire ici : le haut-parleur
  intégré **plus une** enceinte BT. Pour davantage : enceintes qui se relaient elles-mêmes (modes
  « party » des marques), ou un ESP32 supplémentaire par enceinte.
- **Téléphone → radio → enceinte en même temps** demande que l'ESP32 soit *sink* et *source* à la
  fois. La documentation ESP-IDF ne dit pas que les deux rôles tiennent ensemble : premier essai à
  faire sur la carte. Sinon, un second ESP32 nu sur un second UART.
- Le DAB → enceinte BT et le téléphone → radio fonctionnent dans tous les cas.
- Le Wi-Fi de l'ESP32 reste coupé (coexistence radio et parasites près du DAB).
- **Repli logiciel** si le passage des trames SBC posait un problème : du PCM sur le même UART à
  3 Mbauds, sans rien changer au shield. La réception de l'ESP32 à ce débit, Bluetooth actif, serait
  alors le point à éprouver.

---

## 7. Variantes écartées

**I2S par le STMod+** (première version de cette étude). I2S2 maître sur PB15 / PB14 / PD3 / PB9,
horloge PLL2P commune avec SAI1, ESP32 esclave. Électriquement propre, mais :

- le connecteur P2 est côté écran, coudé, contre la joue droite : il faudrait élargir le boîtier
  d'environ 10 mm, ou souder quatre fils sur les queues de P2 au dos de la carte ;
- l'ESP32 devrait rééchantillonner dans les deux sens ;
- il faudrait quatre broches rapides sur l'Audio Kit, qui n'en a que deux de sûres (IO21, IO22).

**Tout en analogique** (casque de l'ESP32 → entrée ligne CN10, sortie CN11 → câble en Y → ampli et
entrée ligne de l'ESP32). Rapide à essayer, mais pas de synchronisation possible des deux enceintes,
risque de ronflement par boucle de masse, jacks de l'ESP32 à 7,5 mm du bois.

---

## 8. Étapes proposées

1. Relever sur l'Audio Kit : l'ordre des broches de la barrette 2×7 (sérigraphie) et son pas.
2. Essai sur table avec quatre fils Dupont (D0, D1, D7, GND) avant de dessiner le shield.
3. Firmware ESP32 (ESP-IDF 5.5, comme MAPA) : modem A2DP, trames SBC dans les deux sens, AVRCP,
   appairage ; puis essai du double rôle.
4. STM32 : UART8 en DMA + protocole, codec SBC, source « Bluetooth », sortie vers l'enceinte, retard
   du haut-parleur.
5. Écran Bluetooth dans le simulateur (`sim/`), puis sur la carte.
6. Shield : schéma et routage, ajout au modèle du boîtier, commande.
