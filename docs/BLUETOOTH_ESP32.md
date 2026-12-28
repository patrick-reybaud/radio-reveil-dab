# Bluetooth : liaison ESP32-Audio-Kit ↔ STM32H747I-DISCO (étude, phase 10)

Étude du 7 décembre 2026, quatrième version, suivie des essais sur les cartes le même jour (§9).
La liaison est validée dans les deux sens, et la mise à jour sans fil des deux cartes fonctionne
(§10). Micrologiciels : `firmware/App/bt`, `firmware/boot` et `esp32/`.

> **Ce qui change par rapport à la troisième version.** Elle amenait le bus SPI sur le connecteur
> P1 de l'Audio Kit, donc par un second câble. L'essai montre qu'**un seul connecteur suffit, la
> barrette 2×7**, à condition de ne pas faire passer de données par IO19, qui porte un
> condensateur. Le connecteur P1 passe en variante (§7).

Objectifs :

1. **Téléphone → radio-réveil** (A2DP *sink*) : écouter la musique du smartphone sur le haut-parleur.
   L'appairage se lance depuis l'écran de la Discovery.
2. **Radio-réveil → enceinte Bluetooth** (A2DP *source*) : envoyer la radio (DAB ou téléphone) vers une
   enceinte BT, en plus du haut-parleur intégré.

Sources : UM2411 rév. 8 (figures 5 et 6, tableaux 11, 16, 21, 23 et 26), schéma de la carte MB1248
rév. D-04 (feuilles 6, 11, 14 et 15), fiche technique STM32H747xI (tableau 8, fonctions alternées),
schéma Ai-Thinker ESP32-Audio-Kit V2.2 du 9/4/2019 et fiche du module ESP32-A1S (copies locales :
`Workspace_MAPA/hardware/docs/audiokit/`), ESP-IDF 5.5.6 installé sur le poste (en-têtes A2DP,
exemple `a2dp_source`, pile Bluedroid) et sa documentation du pilote SPI esclave, BSP et firmware
de ce dépôt, maquette `mechanical/`.

---

## 1. Recommandation

**Un shield Arduino sur la Discovery, une nappe vers la barrette 2×7 de l'Audio Kit, et un bus SPI.
Le son y circule non compressé (PCM 16 bits stéréo) dans les deux sens, avec les commandes dans
les mêmes paquets.**

| Fonction | Côté Discovery | Côté Audio Kit (barrette 2×7) |
|---|---|---|
| Son dans les deux sens, commandes et événements | **SPI5** maître sur l'Arduino **D10 à D13** | SPI3 esclave de l'ESP32 : SCK **IO18**, MOSI **IO23**, MISO **IO22**, CS **IO5** |
| PRÊT : l'ESP32 attend un paquet (actif à l'état bas) | **D3** (PF8), entrée | **IO19** |
| Marche/arrêt de l'ESP32 (veille de la radio) | **D7** (PJ0), drain ouvert | **RST** |
| Masse | GND de l'Arduino | GND |

Aucune soudure, ni sur la Discovery ni sur l'Audio Kit, et rien à régler sur l'Audio Kit : sa
microSD et ses interrupteurs restent comme ils sont.

Pourquoi ce bus :

- **SPI5 est le seul bus synchrone complet sur le connecteur Arduino** (§2). L'I2S n'y est pas, et
  le STMod+ qui le porte est inaccessible dans le boîtier.
- **Le débit suffit largement.** Le son non compressé demande 1,536 Mbit/s par sens à 48 kHz. Un
  bus SPI transporte les deux sens en même temps ; à 3,125 MHz il offre le double du besoin.
- **Les deux bouts travaillent en DMA** : le processeur n'intervient qu'une fois par paquet, ce qui
  n'est pas le cas d'un UART sur l'ESP32 (§7).
- **Les broches de la barrette conviennent, mesure à l'appui** (§3, §9) : IO18, IO23 et IO22
  basculent en 0,15 µs. Seule IO19 est lente ; elle porte PRÊT, qui n'a qu'un front par échange.
- **Le codec SBC reste dans l'ESP32.** Sa pile Bluetooth décode ce qui vient du téléphone et encode
  ce qui part vers l'enceinte : c'est le chemin des exemples d'Espressif. Le STM32 n'a plus de
  codec SBC à porter.

Ce que cela coûte par rapport à la deuxième version (UART et trames SBC) :

- cinq signaux au lieu de deux, dans la même nappe ;
- un rééchantillonnage à rapport ajustable sur le STM32 pour le sens radio → enceinte (§5).

**Le son n'est pas meilleur pour autant** : entre l'ESP32 et le téléphone ou l'enceinte, le
Bluetooth reste compressé en SBC, quelle que soit la liaison entre les deux cartes. Le gain est
logiciel.

Les jacks de l'ESP32 ne servent pas : le point ouvert de `mechanical/README.md` sur leur
dégagement disparaît. Le codec ES8388 de l'Audio Kit reste inutilisé.

---

## 2. Ports d'extension de la Discovery

Broches déjà prises par le firmware ou le BSP : USART1 PA9/PA10 (console ST-LINK), USB OTG HS ULPI
(PA3, PA5, PB0, PB1, PB5, PB10–PB13, PC0, PH4, PI11), SAI1 + WM8994 (PE2–PE6, PG7), I2C4 PD12/PD13
(WM8994, tactile), joystick PK2–PK6, tactile INT PK7, Wakeup PC13, LCD PG3/PJ12, SDRAM, QSPI.
**Aucune broche des connecteurs Arduino, STMod+ ou Pmod n'est utilisée.**

| Connecteur | Où il est | Ce qu'il offre | Verdict |
|---|---|---|---|
| **Arduino CN5 / CN6 / CN8 / CN9** (femelles 2,54 mm) | Face composants, tournée vers l'intérieur du boîtier | D0/D1 = **UART8** RX/TX (PJ9/PJ8), D2–D13 en GPIO, SPI5, A0–A5, +5 V, GND | **Retenu.** Accessible, tient un shield par 32 broches. **SPI5 y est complet** : SCK sur D13 (PK0), MOSI sur D11 (PJ10), MISO sur D12 (PJ11), NSS sur D10 (PK1), fonction alternée 5. Pas d'I2S : SPI5 n'a pas ce mode, et aucune interface I2S ou SAI n'a toutes ses broches ici. |
| **STMod+ P2** (2×10 coudé, pas de 2 mm) | Face écran, bord droit de la carte vu de face | I2S2 complet sur les broches 1–4 (ponts par défaut) et aussi sur 8 / 9 / 18 / 19 (PB15 / PB14 / PD3 / PB9) ; USART6 sur 11 / 17 (PC6 / PC7) | **Inaccessible** : dans la maquette, ce bord est à 2 mm de la joue droite (`play`). Voir §7. |
| **Pmod P3** (2×6 coudé, pas de 2,54 mm) | Même bord que le STMod+ | Broches 1–4 = mêmes pistes que les broches 1–4 du STMod+. Ponts par défaut (SB32, SB34, SB36, SB38 fermés) : PA11 / PC3 / PC2 / PA12, soit **I2S2 WS / SDO / SDI / CK** | Inaccessible par devant. Ses queues traversantes sortent côté composants (§7). |
| CN17 audio, caméra P1 | — | DFSDM, DCMI | Non. |
| Entrée ligne bleue CN10, sortie verte CN11 | Face composants | Analogique (WM8994) | Repli seulement (§7). |

L'Audio Kit garde sa propre alimentation 5 V depuis le convertisseur Bauer. Seule la masse est
commune ; le 3,3 V n'est pas relié entre les cartes.

### Pourquoi il n'y a pas d'I2S sur le connecteur Arduino

Sur un STM32, un signal de périphérique ne sort que sur quelques broches fixes (2 à 6 selon le
signal), choisies par le numéro de fonction alternée ; il n'y a pas de matrice libre comme sur
l'ESP32. Relevé broche par broche dans la fiche technique :

| Broches Arduino | Port | Fonctions audio série disponibles |
|---|---|---|
| D0, D1, D2, D4, D6, D7, D8, D9, D10, D11, D12, D13 | PJ et PK | Aucune. Ces ports ne portent que l'écran parallèle (LTDC), des timers, UART8 (D0/D1) et SPI5 (D10–D13). SPI5 n'a pas de mode I2S : seuls SPI1, SPI2 et SPI3 l'ont. |
| A0 | PA4 | I2S1_WS, I2S3_WS |
| D5 | PA6 | I2S1_SDI |
| A4, A5 | PC2_C, PC3_C | I2S2_SDI, I2S2_SDO (à travers l'interrupteur analogique interne, fermé par SYSCFG) |
| D3 | PF8 | SAI1_SCK_B, SAI4_SCK_B |
| A2, A3 | PA0_C, PA1_C | SAI2_SD_B, SAI2_MCLK_B |
| D14, D15 | PD13, PD12 | SAI2_SCK_A, SAI2_FS_A, mais ce sont les lignes I2C4 du codec et du tactile |

**Aucune horloge bit I2S n'arrive sur le connecteur** : I2S1_CK est sur PA5, PB3 ou PG11, I2S2_CK
sur PA9, PA12, PB10, PB13, PD3 ou PI1, I2S3_CK sur PB3 ou PC10. On trouve donc des morceaux de trois
interfaces (deux données d'I2S2, la sélection de mot et une donnée d'I2S1), jamais une interface
entière. Côté SAI, la seule paire d'horloges présente est prise par l'I2C4.

Ponts de soudure du connecteur Arduino : SB6 / SB23 et SB7 / SB24 (A4 et A5 vers l'ADC ou vers une
copie de l'I2C4) et SB5 (LED sur D13). Aucun n'amène une horloge audio.

Autres pistes vérifiées sur le schéma : la deuxième interface audio du codec WM8994 (AIF2, avec
conversion de fréquence intégrée) n'est pas câblée, ses billes sont en l'air sous le boîtier ;
l'entrée S/PDIF (RCA CN3 → PD7) ne donnerait qu'un sens.

---

## 3. Broches de l'ESP32-Audio-Kit V2.2

Lu sur le schéma (feuilles *Audio* et *Power*), qui ne donne pas la valeur des composants, et
mesuré sur la carte le 7 décembre 2026 : l'ESP32 pilote lui-même chaque broche et chronomètre son
changement d'état (§9).

Le schéma dessine trois connecteurs, P2 (6 broches), P3 (6) et P4 (2), soit les 14 broches de la
barrette 2×7. Le schéma ne donne pas leur ordre ; il a été **relevé sur la sérigraphie le
7 décembre 2026** :

| Rangée | De gauche à droite |
|---|---|
| Haut, rangée intérieure (broches 2, 4, … 14) | GND, IO5, IO18, IO23, IO19, IO22, IO21 |
| Bas, rangée du bord de la carte (broches 1, 3, … 13) | **3V3**, 3V3, RX0, TX0, RST, IO0, GND |

La carte est vue côté composants, le bord qui longe la barrette en bas. La broche 1 est le 3V3 du
coin de la carte, à côté du trou de fixation ; la numérotation est celle d'un connecteur HE10,
donc celle des fils de la nappe : impaires sur la rangée du bord, paires sur la rangée
intérieure, la 2 en face de la 1. Une première version numérotait les rangées à l'envers, ce
qui donnait sur le shield l'image miroir de la barrette ; corrigé le 8 décembre 2026. La rangée du haut est le connecteur P2 du schéma, la rangée du
bas son connecteur P3, complétées par les deux broches de P4 (3V3 et GND).

| Broche | Charge sur la carte (schéma) | Temps de basculement mesuré | Usage ici |
|---|---|---|---|
| **IO18** | Touche KEY5 | 0,15 µs : libre | SCK (broche native du SPI3) |
| **IO23** | Touche KEY4 | 0,15 µs : libre | MOSI (broche native) |
| **IO5** | Touche KEY6 | non mesuré ; les échanges passent | CS (broche native) |
| **IO22** | LED D4 vers le 3,3 V | 0,15 µs : libre | MISO, par la matrice GPIO de l'ESP32 |
| **IO19** | Touche KEY3 et LED D5 | 8,2 µs en montée, 3,7 µs en descente : condensateur | PRÊT |
| **RST** | EN du module, bouton et condensateur | — | Marche/arrêt par le STM32 |
| GND | — | — | Masse |
| IO21 | Commande des deux petits amplis HP de la carte, avec tirage à la masse | — | Non relié : les amplis restent éteints |
| RXD0, TXD0, IO0 | UART0 du convertisseur USB-série de la carte (brochage de CP2102, port micro-USB « UART »), broche de démarrage | — | En option : mise à jour de l'ESP32 par le STM32 (§4) |
| 3V3 (deux broches) | Rail du module ESP32-A1S | — | **Alimentation de l'Audio Kit** par le régulateur du shield (§4) |

Le schéma met un condensateur anti-rebond sur chacune des touches KEY3 à KEY6. Sur la carte
mesurée, seule IO19 en montre l'effet. IO19 est la broche MISO native du SPI3 ; MISO passe donc
par IO22, au prix d'un passage par la matrice GPIO (§6).

Une touche KEY3 à KEY6 enfoncée tire à la masse une ligne de la liaison : sans conséquence dans le
boîtier, où ces touches sont inaccessibles.

---

## 4. Le shield et la nappe

**Depuis le 7 décembre 2026 au soir, le shield porte aussi les alimentations du poste.** Le
câblage général, le schéma de principe, les valeurs et les vérifications sont dans
[cablage_shield_alimentation.html](cablage_shield_alimentation.html) ; ce paragraphe n'en garde
que l'essentiel.

**Le projet KiCad est fait** (8 décembre 2026) : schéma et circuit routé dans
[`hardware/shield_discovery/`](../hardware/shield_discovery/README.md), contrôles de KiCad sans
remarque.

**Shield** (circuit imprimé 2 couches de 65,7 × 55,2 mm, au gabarit Arduino Uno raccourci à
droite devant la prise Ethernet de la Discovery, commandable chez JLCPCB) :

- quatre barrettes mâles 2,54 mm (10 + 8 + 8 + 6 broches) vers CN5, CN6, CN8 et CN9 ;
- une embase HE10 **2×7 droite**, avec détrompeur, brochée comme la barrette de l'Audio Kit ;
- une résistance série sur chaque ligne (100 Ω sur le bus) : elle amortit les fronts et limite
  le courant en cas d'erreur de branchement ;
- **quatre borniers** : entrée 12 V (IRM-30), départ 12 V vers le convertisseur 5 V, retour 5 V
  du convertisseur, 12 V coupé de l'ampli TPA3118 ;
- **l'interrupteur du 12 V de l'ampli** : MOSFET canal P commandé par D8 (PJ5), à démarrage
  progressif (0,35 A d'appel pour 1 000 µF, simulé), éteint tant que D8 n'est pas pilotée ; la
  radio le commande depuis le 18/12/2026 (`firmware/App/audio/amp.c`) ;
- **l'alimentation de la Discovery** par la broche +5V du connecteur Arduino (CN8-5), cavalier
  JP6 sur U5V : plus de fils sur CN14 ;
- **le 3,3 V de l'Audio Kit** : régulateur linéaire de 1 A pris sur le 5 V, relié aux deux
  broches 3V3 de la barrette. Le câble micro-USB de l'Audio Kit disparaît. Le 3,3 V de la
  Discovery ne sert pas à cela ;
- pastilles de test.

| Signal | Sens | Broche MCU | Arduino | Audio Kit |
|---|---|---|---|---|
| SCK | → | PK0, SPI5_SCK (AF5) | D13 (CN5-6) | IO18 |
| MOSI | → | PJ10, SPI5_MOSI (AF5) | D11 (CN5-4) | IO23 |
| MISO | ← | PJ11, SPI5_MISO (AF5), sans tirage | D12 (CN5-5) | IO22 |
| CS | → | PK1, sortie | D10 (CN5-3) | IO5 |
| PRÊT | ← | PF8, capture TIM13_CH1, tirage haut | D3 (CN6-4) | IO19 |
| Marche/arrêt ESP32 | → | PJ0, drain ouvert | D7 (CN6-8) | RST |
| Série, radio → ESP32 | → | PJ8, UART8_TX, haute impédance hors secours | D1 (CN6-2) | RXD0 |
| Série, ESP32 → radio | ← | PJ9, UART8_RX | D0 (CN6-1) | TXD0 |
| Mode chargeur de l'ESP32 | → | PJ3, drain ouvert | D2 (CN6-3) | IO0 |
| Alimentation de l'Audio Kit | → | régulateur du shield | — | 3V3 (deux broches) |
| 12 V de l'ampli | → | PJ5, sortie | D8 (CN5-1) | — |
| Masse | — | GND | CN8-6, CN8-7, CN5-7 | GND (deux broches) |

Le front de PRÊT est capté par un timer (TIM13_CH1 sur D3). Une ligne d'interruption externe ne
convenait pas : celles de ces broches servent au réveil de la radio (joystick, tactile) et sont
masquées hors veille.

**D12 et D3 sont interchangeables.** PF8 (D3) sait aussi être SPI5_MISO, et PJ11 (D12) entrer sur
un timer (TIM1_CH2). Tant que la liaison n'est pas établie, la radio essaie les deux attributions
et garde celle qui répond. Le montage d'essai est câblé à l'inverse du tableau (IO22 sur D3, IO19
sur D12) et fonctionne ainsi, sans fil déplacé.

**La liaison série est retenue** (D1 → RXD0, D0 ← TXD0 et D2 → IO0, par la même nappe) : trois
pistes et trois résistances, qui peuvent rester non montées. L'UART8 de la Discovery atteint alors
le chargeur de démarrage de l'ESP32 : c'est la voie de secours de la mise à jour sans fil, boîtier
fermé, et un accès à la console de l'ESP32. RXD0 est aussi tenue par le convertisseur USB de
l'Audio Kit, à travers une résistance : D1 reste en haute impédance hors secours, derrière 1 kΩ.
Le micrologiciel correspondant reste à écrire.

**À faire avant de commander** : un essai de l'Audio Kit alimenté par ses broches 3V3 (son
convertisseur est alors alimenté par sa sortie), et le gabarit papier du shield présenté sur la
Discovery. L'ordre des broches de la barrette est relevé
(§3) : l'embase du shield le reprend broche pour broche. La barrette de l'Audio Kit n'a pas de
détrompeur : une nappe retournée met le 3,3 V sur IO22 et IO21, à repérer avant de brancher.

**Nappe** : 14 conducteurs au pas de 1,27 mm, un connecteur HE10 femelle 2×7 à chaque bout, 15 à
20 cm pour pouvoir ouvrir le dos (Discovery sur la façade, ESP32 sur le dos).

**Encombrement** : le shield est dans le modèle du boîtier (`mechanical/variante_compacte`,
8/12/2026). Avec ses borniers, il arrive à 27 mm derrière le circuit de la Discovery ; il reste
33 mm jusqu'à l'ESP32 de la variante basse (entretoises de 35 mm) et aucune collision n'est
détectée. L'embase droite de la nappe est plus basse que les borniers ; sa fiche, la nappe et les
quatre paires de fils qui vont du dos à la façade ne sont pas dessinées.

---

## 5. Fonctionnement

### Bus SPI

- **STM32 maître, ESP32 esclave**, les deux en DMA. Mode SPI 1 : le pilote esclave de l'ESP32
  l'impose en DMA (modes 1 ou 3).
- **Horloge 3,125 MHz** : les 100 MHz de l'horloge du périphérique divisés par 32. MISO sort par
  la matrice GPIO de l'ESP32, dont le retard de sortie (68,75 ns d'après Espressif) limite
  l'horloge à 7,2 MHz ; 6,25 MHz reste donc à essayer.
- **Paquets de taille fixe, 1 024 octets, échangés dans les deux sens à la fois** (le DMA de
  l'ESP32 veut des longueurs multiples de 4 octets) :
  - un en-tête de 16 octets : marqueur, numéro, nombre d'échantillons, fréquence d'échantillonnage,
    remplissage du tampon de l'émetteur, longueur du message, CRC-16 ;
  - jusqu'à 960 octets de son, soit 240 échantillons stéréo de 16 bits (5 ms à 48 kHz) ;
  - 48 octets pour un message, commande ou événement.
- **Cadence** : un paquet dure 2,6 ms sur le bus. Il en faut 200 par seconde à 48 kHz et 184 à
  44,1 kHz ; le bus en passe environ 340. Sans son, le STM32 interroge l'ESP32 toutes les 20 ms
  pour relever les événements.
- **Signal PRÊT**, actif à l'état bas : l'ESP32 le tire à la masse quand son prochain paquet est
  armé et le relâche à la fin de l'échange. Le STM32 ne lance un échange que sur un nouveau front
  descendant. Au repos ou ESP32 en reset, un tirage côté STM32 tient la ligne à « pas prêt ».
- Un paquet au CRC faux est ignoré : 5 ms de son perdues, comblées par un fondu.

### Chemin audio

- **Téléphone → radio.** La pile Bluetooth de l'ESP32 décode le SBC et remet du PCM
  (`esp_a2d_sink_register_data_callback`), à la fréquence négociée avec le téléphone, 44,1 kHz le
  plus souvent. L'ESP32 le range dans un tampon et le met dans les paquets. Le STM32 ramène le
  44,1 kHz à 48 kHz par un rééchantillonnage à rapport fixe (160/147) et verse le résultat dans le
  tampon PCM existant. La correction de la PLL2 suit alors l'horloge du téléphone comme elle suit
  celle du DAB.
- **Radio → enceinte.** Le STM32 prend le mixage courant, **non retardé**, à 48 kHz, et le convertit
  à 44,1 kHz : c'est la fréquence que la pile de l'ESP32 attend en entrée (lu dans son code source).
  L'ESP32 le range dans un tampon où la pile vient puiser (`esp_a2d_source_register_data_callback`)
  pour l'encoder en SBC.
- **Rattrapage d'horloge vers l'enceinte.** La pile de l'ESP32 consomme le son au rythme de son
  propre quartz, qui diffère de l'horloge audio du STM32 de quelques dizaines de millionièmes. Le
  STM32 ajuste donc finement le rapport de sa conversion 48 → 44,1 kHz d'après le remplissage du
  tampon que l'ESP32 annonce dans chaque paquet. C'est un seul rééchantillonneur, à rapport
  variable.
- **Retard du haut-parleur intégré** : réglable (0 à 500 ms, mémorisé par enceinte), appliqué
  seulement à la sortie SAI1 quand une enceinte BT est active. Réglage à l'oreille depuis l'écran.

**Version d'ESP-IDF.** Dans la version 5.5.6 installée, ces deux fonctions PCM existent
(`esp_a2dp_legacy_api.h`) et l'exemple `a2dp_source` s'en sert, mais elles sont marquées
obsolètes : Espressif annonce le retrait du codec interne de la pile. Le jour où il disparaît, le
codec SBC passe dans l'application de l'ESP32 ; la liaison entre les cartes ne change pas.

### Messages

Les commandes (radio → ESP32) et les événements (ESP32 → radio) sont en texte, un par paquet ; un
message plus long que 48 octets est découpé sur plusieurs paquets.

```
→ BT VISIBLE 1                       rendre la radio visible (« Tuner 1975 ») pendant 2 min
← EVT PAIR_CONFIRM 482913 "Pixel 8"   le code s'affiche, OK / Annuler à l'écran
→ BT PAIR_REPLY 1
← EVT SINK_CONNECTED 3c:..:9a "Pixel 8"
← EVT SINK_CONFIG 44100               fréquence du flux entrant
← EVT META "Artiste" "Titre" "Album" 215000   métadonnées AVRCP, affichées comme le DLS
→ AVRCP PLAY | PAUSE | NEXT | PREV     boutons de l'écran vers le téléphone
→ BT SCAN                             recherche d'enceintes
← EVT FOUND 00:..:11 -61 "JBL Flip 5"
→ BT CONNECT_SPK 00:..:11
← EVT SPK_CONNECTED 00:..:11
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

Le modem dort exactement quand le STM32 dort. Écrit le 17/12/2026, essayé sur Mac seulement
(`make -C tests/btveille`, modem simulé). Tout se passe côté radio : le modem n'a pas besoin d'être
mis à jour.

- **Endormissement** : 20 s après l'extinction de la radio, ou à l'arrêt complet. La radio envoie
  `BT OFF`, attend la réponse (1,5 s au plus) pour que le téléphone et l'enceinte voient une
  déconnexion normale, puis met RST à la masse (D7) et entre en Stop. Un toucher pendant ce délai
  annule la veille ; le modem redémarre.
- **Pendant la veille** : RST reste à la masse, y compris pendant les réveils brefs du RTC (toutes
  les 15 s) et la remise à l'heure de 3 h 30. Aucun échange sur la liaison.
- **Réveil** par un toucher, le bouton, le joystick, ou l'alarme RTC 90 s avant un réveil : RST est
  relâché, le modem redémarre et rappelle l'enceinte choisie. Il ne rappelle pas le téléphone :
  c'est au téléphone de se reconnecter.
- **Mode mise à jour** : ni la radio ni le modem ne dorment (§10). Endormie, la radio ne recevrait
  plus rien du modem ; coupé, le modem abandonnerait la mise à jour de son propre micrologiciel.
- **Le téléphone joue** : pas de veille non plus, elle couperait la musique.
- **Menu ou fenêtre à l'écran** : la radio ne dort que sur l'horloge nue. Une recherche d'enceintes
  laissée ouverte se referme seule après 2 min.

Code : `btlink_suspend()` et `btlink_resume()` (`App/bt/btlink.c`), appelées par `App/power/power.c`.

**Programmer l'ESP32 par USB demande une radio éveillée** (`lp off` sur sa console, ou le fil de D7
débranché) : endormie, elle tient RST et `esptool` ne peut pas s'y connecter.

À vérifier sur les cartes :

- [ ] console : `bt status` donne la liaison établie, puis `sleep` écrit « ← BT OFF » et « modem en
      veille » ; la console USB de l'ESP32 se tait ; au réveil, « modem rallumé » puis « liaison
      établie » ;
- [ ] téléphone et enceinte reliés : les deux se déconnectent à l'endormissement, l'enceinte revient
      au réveil ;
- [ ] un réveil programmé sonne, enceinte choisie ;
- [ ] courant de l'Audio Kit, modem éteint : son codec, son régulateur et ses voyants restent
      alimentés. Depuis le modem 0.6.0, le codec est mis en veille au démarrage (`esp32/main/board.c`) ;
      tenu en reset, l'ESP32 ne peut plus lui parler ; le codec devrait garder l'état de sa dernière
      écriture tant que la carte reste alimentée (non vérifié).

---

## 6. Limites à connaître

- **Une seule enceinte BT par ESP32.** « Plusieurs enceintes » veut dire ici : le haut-parleur
  intégré **plus une** enceinte BT. Pour davantage : enceintes qui se relaient elles-mêmes (modes
  « party » des marques), ou un ESP32 supplémentaire par enceinte.
- **Téléphone et enceinte tiennent ensemble depuis le passage à BTstack (§12).** La pile A2DP
  d'ESP-IDF 5.5 n'a qu'un bloc de contrôle et un seul indicateur d'initialisation (`btc_av_cb`,
  `g_a2dp_on_init` dans `btc_av.c` et `esp_a2dp_api.c`) : récepteur ou émetteur, pas les deux ;
  le premier modem basculait donc d'un rôle à l'autre en redémarrant (§11).
- **Licence de BTstack** : gratuite pour un usage non commercial seulement. Pour un produit
  vendu : licence BlueKitchen, ou retour au modem Bluedroid (retiré du dépôt, dans l'historique :
  `git show 3213a20:esp32/ancien_bluedroid/LISEZMOI.md`).
- Le Wi-Fi de l'ESP32 est coupé, sauf pendant une mise à jour (§10) et, depuis la version 0.5.0,
  pendant l'usage du replay, Bluetooth allumé ([`REPLAY_WIFI.md`](REPLAY_WIFI.md)). Les parasites
  éventuels sur le DAB restent à mesurer.
- **MISO ne sort pas par sa broche native.** Le passage par la matrice GPIO de l'ESP32 abaisse
  la fréquence maximale de 11,4 à 7,2 MHz d'après Espressif. Sans effet à 3,125 MHz.
- **Un seul bus SPI esclave à la fois sur l'ESP32.** En armer deux bloque le pilote après un
  échange incomplet (§9).

---

## 7. Variantes écartées

**UART et trames SBC** (deuxième version de cette étude). Une seule liaison UART8 sur D0 / D1 vers
IO22 / IO21, à 921 600 bauds, une seule nappe sur la barrette 2×7. L'ESP32 ne décode rien : il
passe les trames SBC telles quelles (`esp_a2d_sink_register_audio_data_callback`,
`esp_a2d_source_audio_data_send`) et le STM32 porte le codec SBC. Le débit tombe à 45 ko/s environ
par sens et le STM32 cadence lui-même l'envoi vers l'enceinte, sans rééchantillonnage variable.
Écartée parce que le son n'y circule que compressé. Elle reste le repli le plus simple à câbler.

**UART et son non compressé.** Le même UART à 2,5 ou 3 Mbauds a le débit voulu. Mais l'UART de
l'ESP32 n'a pas de DMA : sa file de réception de 128 octets se remplit en une demi-milliseconde
environ à ce débit, et la pile Bluetooth peut retarder l'interruption qui la vide. Des pertes
sont à craindre ; le SPI n'a pas ce défaut.

**Bus sur le connecteur P1** (troisième version de cette étude). IO14 (SCK), IO13 (MOSI), IO12
(MISO) et IO15 (CS) sont les lignes de la carte microSD et les broches natives du SPI2 ; PRÊT
reste sur IO22. Le schéma n'y montre aucun condensateur. Il faut alors un second câble (P1 a
quatre broches et pas de masse), régler les interrupteurs S1 (1, 2, 3 ouverts ; 4 et 5 fermés),
laisser le logement microSD vide, et veiller à IO12, lue au démarrage, qui doit rester basse ou
en l'air. Le micrologiciel de l'ESP32 reconnaît ce câblage tout seul. Pas essayé : la barrette
2×7 suffit.

**MISO sur IO19, sa broche native.** Possible en retirant de l'Audio Kit le condensateur de la
touche KEY3 ou la résistance qui y mène. La fréquence maximale remonterait à 11,4 MHz. Sans
intérêt à 3,125 MHz.

**SPI5 en bus compatible I2S.** SCK continu à 1,536 MHz, pris sur PLL2Q (inutilisée ; même PLL que
SAI1, donc synchrone du codec), mots de 16 bits qui se suivent sans pause, soit du PCM stéréo
entrelacé dans le tampon DMA. Le signal WS, que SPI ne fournit pas, vient de TIM8 (libre) : il
compte les fronts de SCK par son entrée ETR (A2, reliée à D13 sur le shield) et sort SCK / 32 sur
D9 (TIM8_CH2). L'ESP32 y voit de l'I2S justifié à gauche. Montage hors des sentiers battus, **à
valider à l'analyseur logique**, et les commandes demandent quand même une seconde liaison. Les
paquets du §5 font le même travail sans ce risque.

**Liaison USB.** L'ESP32 classique, le seul à faire du Bluetooth audio, n'a pas d'USB. Le port
micro-USB « UART » de l'Audio Kit est un convertisseur USB-série (brochage de CP2102) vers UART0,
donné pour 921 600 bauds au plus, avec le montage DTR / RTS qui commande RST et IO0. Une liaison USB
serait donc un UART transporté par USB, la Discovery en hôte :

- gains : un câble micro-USB standard, la remise à zéro et le mode de programmation de l'ESP32
  commandés par le STM32 (il pourrait le reflasher), et peut-être l'alimentation de l'Audio Kit par
  le même câble (selon R77, à vérifier sur la carte) ;
- obstacle : la Discovery porte trois prises micro-USB, mais une seule est un port hôte. CN1 est le
  port du STM32H747 (hôte ou périphérique), pris par le récepteur DAB. CN2 appartient à la sonde
  ST-LINK, un second microcontrôleur qui n'est que périphérique : l'Audio Kit étant lui aussi un
  périphérique, les deux ne peuvent pas dialoguer. CN14 n'a que l'alimentation (broches de données
  non câblées, UM2411 table 16) et c'est l'entrée 5 V de la carte dans ce boîtier ;
- avec un hub sur CN1 : la pile hôte ST du projet ne gère ni les hubs ni plusieurs périphériques
  (classes fournies : AUDIO, CDC, HID, MSC, MTP). Il faudrait changer de pile, au risque de la chaîne
  DAB qui fonctionne. TinyUSB annonce les hubs, les convertisseurs CP210x et un pilote hôte pour
  le contrôleur USB de la famille STM32 (dwc2) ; le mode hôte sur H7 avec le PHY ULPI reste à
  confirmer et rien n'a été essayé sur cette carte. Le 5 V de CN1 est limité à 500 mA
  pour le hub, le récepteur DAB et l'Audio Kit réunis, et le micrologiciel le coupe en veille ;
- avec le second contrôleur USB (OTG_FS sur PA11 / PA12) : ces broches ne sortent que sur le Pmod et
  le STMod+, donc des fils soudés sur les queues du Pmod (D−, D+, masse), plus un 5 V, une seconde
  instance de la pile hôte et un pilote CP210x à écrire ;
- débit plafonné : audio compressé seulement, pas de PCM.

Plus de matériel modifié et plus de logiciel que le shield, sans le son non compressé.

**I2S par le Pmod, relié directement à l'ESP32.** Électriquement, rien ne s'y oppose : les deux
cartes sont en logique 3,3 V, sans adaptation de niveau. Le Pmod P3 porte par défaut l'I2S2 complet
sur ses broches 1 à 4 (WS sur PA11, sortie des données sur PC3, entrée sur PC2, horloge sur PA12),
la masse en broches 5 et 11, le 3,3 V en broches 6 et 12, et deux broches d'usage général en 7
(PC6) et 8 (PJ3). L'I2S2 serait maître à 48 kHz, sur la même horloge PLL2P que SAI1, et l'ESP32
esclave sur les quatre lignes du connecteur P1. Trois obstacles :

- **l'accès** : le Pmod est du côté de l'écran et s'ouvre à 2 mm de la joue droite, aucune fiche
  n'y entre. Il reste ses queues traversantes, au pas de 2,54 mm, qui sortent côté composants :
  cinq fils à souder sur la Discovery. L'autre voie est une poche dans la joue, derrière la
  façade, pour loger une fiche ;
- **les horloges** : l'I2S tourne à 48 kHz au rythme du STM32, alors que la pile Bluetooth de
  l'ESP32 travaille à 44,1 kHz au rythme du téléphone ou de son propre quartz. L'ESP32 devrait
  rééchantillonner dans les deux sens, avec un rapport variable. Les paquets du §5 laissent ce
  travail au STM32, qui a déjà le mécanisme pour le DAB ;
- **les commandes** : le Pmod n'a pas d'UART en plus de l'I2S (l'USART2 prend les mêmes broches 1
  à 4). Il faudrait les glisser dans les mots I2S, ou garder un UART par le shield.

Le 3,3 V du Pmod ne doit pas alimenter l'Audio Kit : celui-ci garde son 5 V et son propre
régulateur, et seule la masse est commune. Le shield peut prévoir cette variante sans coût, par
une empreinte 5 points pour les fils du Pmod.

**Tout en analogique** (casque de l'ESP32 → entrée ligne CN10, sortie CN11 → câble en Y → ampli et
entrée ligne de l'ESP32). Rapide à essayer, mais pas de synchronisation possible des deux enceintes,
risque de ronflement par boucle de masse, jacks de l'ESP32 à 7,5 mm du bois.

---

## 8. Étapes

1. Fait le 7/12/2026 : liaison SPI validée dans les deux sens (§9), son du téléphone vers la
   radio (A2DP, `btaudio.c`), mise à jour sans fil des deux cartes (§10).
2. À faire : radio → enceinte Bluetooth (A2DP source), AVRCP, essai du double rôle ; retard du
   haut-parleur. ESP32 tenu en reset pendant la veille : écrit le 17/12/2026, à essayer (§5,
   « Veille »).
3. Écrans « Bluetooth » (§11) et « Mise à jour sans fil » (§10 ; écrit le 18/12/2026 avec le retour
   à la version précédente, à essayer sur les cartes). La console garde ses commandes (`bt …`,
   `update …`).
4. Shield : schéma de principe et câblage des alimentations faits le 7/12/2026
   ([cablage_shield_alimentation.html](cablage_shield_alimentation.html)) ; schéma et circuit
   routé dans KiCad faits le 8/12/2026 (`hardware/shield_discovery/`). Restent les vérifications
   listées dans son README, l'ajout au modèle du boîtier et la commande.

---

## 9. Essai sur table du 7 décembre 2026

Montage : huit fils Dupont entre les connecteurs Arduino et la barrette 2×7, avec MISO sur IO19
et PRÊT sur IO22 (premier câblage). Micrologiciels : `firmware/App/bt` (commande `bt` de la
console) et `esp32/`.

| Mesure | Résultat |
|---|---|
| Temps de basculement d'IO18, IO23, IO22 (piloté et chronométré par l'ESP32, `bt probe`) | 0,15 µs, le plancher de la mesure |
| Temps de basculement d'IO19 | 8,2 µs en montée, 3,7 µs en descente |
| Radio → ESP32, paquets de 1 024 octets de données aléatoires, sans attendre PRÊT | 5 094 reçus, 0 erreur, à 3,125, 6,25 et 12,5 MHz |
| ESP32 → radio sur IO19 | Rien d'exploitable : données lissées, même à 390 kHz |
| Aller-retour avec MISO sur IO22, radio DAB en lecture, 10 s par essai | 0 erreur dans les deux sens à 3,125 MHz (300 paquets/s) et à 6,25 MHz (500 paquets/s), y compris Bluetooth en recherche d'appareils |
| ESP32 → radio à 12,5 MHz | Ne passe plus (MISO par la matrice GPIO), comme prévu |
| Reset de l'ESP32 par D7 | Fonctionne |

Ce que l'essai a appris, au-delà des chiffres :

- **IO19 ne peut pas porter MISO** sur une carte non retouchée. D'où le câblage du §1.
- **L'ESP32 clôt un échange dès que les 1 024 octets sont passés**, sans attendre la remontée
  de CS. Si la radio relâche CS en retard (tâche préemptée), l'ESP32, déjà réarmé, voit un
  échange vide. La radio remonte donc CS dans l'interruption de fin de transfert, et l'ESP32
  compte à part les échanges de 0 bit.
- **Deux bus SPI esclaves armés ensemble bloquent l'ESP32.** Après un échange incomplet, son
  pilote attend que l'autre canal DMA soit au repos pour se réinitialiser ; un second bus
  toujours armé l'en empêche. Le micrologiciel choisit donc le câblage avant d'armer un bus, en
  regardant sur quelle broche CS la radio lance un échange.
- **Après un tour de fermetures et de réouvertures du bus, l'ESP32 refusait tous les paquets.**
  Vu une fois, cause non recherchée. Le bus est maintenant ouvert une seule fois.
- **La radio démarre en veille et s'endort** (mode Stop) : la liaison ne tourne que radio
  éveillée (`lp off` pour les essais), et la sonde ne s'y connecte plus sans passer par un reset.

---

## 10. Mise à jour sans fil des deux cartes

Essayée le 7 décembre 2026 : le modem puis la radio ont été mis à jour par Wi-Fi, de la version
0.2.0 à la version 0.3.0.

Complétée le 18 décembre 2026 pour un boîtier qu'on ne rouvre pas (radio 0.5.0, chargeur 2) : le
mode se lance à l'écran, et une version de la radio qui ne marche pas est remplacée d'elle-même par
la précédente. **Cette partie est écrite et essayée sur Mac seulement** (`make -C tests/btmaj`,
`make -C tests/btveille`, simulateur) : ni le nouveau chargeur ni l'écran n'ont tourné sur les
cartes. La liste des vérifications est à la fin de cette section.

Le transport reste le Wi-Fi du modem, et non le Bluetooth : une page web suffit, depuis n'importe
quel téléphone ou ordinateur, sans application ni appairage, et 1 Mo passe en 5 s. En Bluetooth
classique (port série SPP), il faudrait un programme d'envoi sur l'ordinateur et une à deux minutes
par fichier.

### Principe

1. La radio lance le **mode mise à jour** : Réglages → Infos → « Mise à jour sans fil » (console :
   `update on`). Elle tire une clé de 10 chiffres et affiche le réseau, la clé et l'adresse de la
   page. Tant que la fenêtre est ouverte, la radio ne s'endort pas et l'écran reste éclairé. La
   fermer par sa croix arrête le mode ; il s'arrête seul après 15 min sans fichier. Un réveil, le
   minuteur ou le bouton du poste ferment la fenêtre sans arrêter le mode : un envoi en cours va
   au bout.
2. Le modem redémarre sans Bluetooth et rejoint le réseau Wi-Fi de la maison, celui qui se règle
   sur l'écran de la radio (Réglages → Wi-Fi). Il sert une page web à l'adresse qu'il annonce à la
   radio, qui l'affiche. Depuis sa version 0.7.0 il n'ouvre plus de point d'accès : avant, c'était
   « Tuner-1975 » (mot de passe : la clé), page à `http://192.168.4.1`. Sans réseau réglé, ou
   réseau injoignable, la fenêtre de la radio le dit et propose de le régler ; le modem réessaie
   toutes les 15 s. Détail de la version 0.8.0 : [`MISE_A_JOUR_0.8.md`](MISE_A_JOUR_0.8.md).
3. On y dépose `bt_modem.bin` (`esp32/build/`) ou `radio_reveil.bin` (`firmware/build/`), avec
   la clé. En ligne de commande :
   `curl -H "X-Update-Key: <clé>" --data-binary @radio_reveil.bin http://<adresse>/radio`
   (`/esp32` pour le modem).
4. **Modem** : il écrit la nouvelle version dans sa seconde zone de flash et redémarre dessus, à
   l'essai (ci-dessous). Elle n'est gardée que si elle retrouve GitHub, ou si la page web est
   rouverte avec la clé ; la page restée ouverte le fait d'elle-même en retrouvant le modem.
5. **Radio** : le modem lui passe le fichier par la liaison SPI. La radio le range en flash
   externe, le relit, le vérifie (CRC-32, carte d'identité de l'image), copie alors la version en
   place dans une sauvegarde, et redémarre. Le chargeur de démarrage le recopie alors en flash
   interne, le vérifie et lance l'application, à l'essai (ci-dessous).
6. Fermer la fenêtre, `update off` ou le redémarrage de la radio font revenir le modem au
   Bluetooth.

### Depuis GitHub, sans ordinateur (radio 0.9.0, module 0.8.0)

Le mode ci-dessus sert aussi à des mises à jour que la radio va chercher seule. Notice et publication :
[`MISE_A_JOUR_0.9.md`](MISE_A_JOUR_0.9.md). **Essayé sur Mac et sur ESP32 émulé, pas sur les cartes.**

- **Publication** : une « release » GitHub porte les deux fichiers et une fiche, `maj.txt` : versions,
  tailles, empreintes SHA-256, et une signature ECDSA P-256 de l'ensemble (`scripts/publier_maj.py`).
  La clé privée reste sur le Mac ; la clé publique est dans le module (`esp32/main/maj_cle.pem`).
- **Recherche** (`MAJ CHECK`) : une fois par jour, en veille et hors de la nuit, la radio rallume le
  module, qui lit la fiche de la dernière version et en vérifie la signature. Rien n'est installé.
- **Installation** (`MAJ GET M`, `MAJ GET R`) : la radio lance le mode mise à jour, puis demande le
  fichier du module et, une fois celui-ci confirmé, le sien. Les fichiers suivent le même chemin que
  ceux de la page web, avec deux contrôles de plus avant que rien ne soit installable : la version et
  l'empreinte sont celles de la fiche signée.
- **Qui décide** : `firmware/App/bt/majauto.c` (logique essayée sur plusieurs jours simulés, pannes
  comprises : `make -C tests/majauto`). **Qui exécute** : `esp32/main/majnet.c` (essayé face au vrai
  GitHub : `tests/majqemu`).
- **Adresse** : le dépôt est écrit dans le micrologiciel du module. Le renommer, ou changer de compte,
  demande une version installée par la page web.

### Boîtier fermé : une version qui ne marche pas s'efface d'elle-même

Plus aucun câble n'atteint les cartes. Une version n'est gardée que si elle permet d'installer la
suivante.

- **Mise à l'essai.** Après l'installation, la nouvelle version a trois démarrages pour se
  confirmer. Le chargeur les compte en flash externe et arme le chien de garde (32 s) avant de la
  lancer : une version qui se bloque redémarre, ce qui compte pour un essai.
- **Confirmation.** La version se confirme quand la boucle de l'interface tourne et que la liaison
  avec le modem tient depuis 10 s (attendu : une vingtaine de secondes après le retour de l'écran,
  à mesurer) : c'est par l'interface qu'on relance le mode, et par le modem qu'arrive le fichier.
  La radio ne s'endort pas avant. L'écran annonce « Radio mise à jour : version … ».
- **Refus.** Sans liaison au bout de 90 s, la version demande elle-même le retour. Au quatrième
  démarrage sans confirmation, le chargeur remet la sauvegarde. L'écran annonce alors « Version …
  refusée, précédente remise ».
- **Retour forcé.** Bouton B1 (façade) tenu 5 s pendant qu'on branche la radio : le chargeur remet la
  sauvegarde, même si la version s'était confirmée. Pour une version qui démarre et parle au modem
  mais dont l'écran ou le tactile ne marche plus. Sans effet si la version courante est déjà la
  sauvegarde.
- **Réglages effacés.** B1 tenu 15 s en branchant : le chargeur efface en plus les réglages et les
  stations. C'est l'issue si ce sont eux qui empêchent l'application de démarrer ; elle marche même
  sans aucune mise à jour reçue.
- **Relecture avant lancement.** Le chargeur relit toute l'image installée avant de la lancer. Un
  mot de flash devenu illisible est ainsi pris chez lui, où il mène à une réinstallation, et non
  dans l'application, où il la ferait redémarrer sans fin.
- **Modem : mise à l'essai** (`esp32/main/trial.c`, depuis le 18 décembre). Une version reçue
  démarre sans Bluetooth, attend la liaison avec la radio (90 s), puis que la radio redemande le
  mode mise à jour (20 s), démarre le Wi-Fi et la page, et attend une preuve qu'elle saura recevoir la
  suivante (20 min) : avoir relu sur GitHub la fiche signée et le début d'un fichier (depuis le module
  0.8.0, il essaie toutes les 30 s), ou qu'un client fasse une requête avec la clé. Alors seulement
  elle est confirmée. Sinon l'ancienne version revient, que ce soit par un
  délai, par la fermeture de la fenêtre, ou par un plantage (retour du chargeur de l'ESP32). Avant
  le 18 décembre, la version se confirmait dès que la liaison répondait : une version au Wi-Fi
  cassé aurait été gardée pour toujours.
- **Modem : retour manuel.** Dans la fenêtre, « Module : version précédente » (deux appuis) fait
  reprendre au modem la version de son autre zone, elle aussi à l'essai.
- **Modem : garde-fous au démarrage** (`esp32/main/main.c`). Une mémoire des réglages illisible
  est effacée au lieu d'arrêter le modem ; une mémoire externe en panne est écartée ; après trois
  arrêts sur erreur de suite, le Bluetooth reste éteint pour que la liaison et le mode mise à jour
  restent joignables. Côté radio, un modem muet depuis 30 s est relancé par son reset, trois fois
  au plus.
- **Règle pour les versions à venir** : chaque micrologiciel doit continuer de parler à la version
  précédente de l'autre carte (présentation `HELLO`, messages `UPDATE` et `FILE`). Deux versions qui
  ne se comprennent qu'entre elles ne pourraient pas s'installer l'une après l'autre : la première
  serait refusée faute de liaison.

Format et états : `firmware/App/bt/fw_stage.h`. Chargeur : `firmware/boot/boot.c`. Sauvegarde,
réception, confirmation : `firmware/App/bt/fwupdate.c`. Fenêtre : `firmware/App/ui/ui_maj.c`.

### Organisation de la mémoire

| Carte | Zone | Contenu |
|---|---|---|
| Discovery, flash interne | 0x08000000, 128 Kio | Chargeur de démarrage (`firmware/boot`), jamais réécrit par une mise à jour |
| | 0x08020000, 1 664 Kio | Application |
| | 0x081C0000, 256 Kio | Réglages et stations, inchangés |
| Discovery, flash externe QSPI | 0x000000 | En-tête de l'image reçue : taille, CRC-32, puis son état (à installer, à l'essai, confirmée, refusée) |
| | 0x020000 | Image reçue |
| | 0x200000 | En-tête de la sauvegarde |
| | 0x220000 | Sauvegarde : l'application qui tournait quand la dernière mise à jour est arrivée |
| ESP32, flash de 4 Mo | 0x20000 et 0x200000, 1,9 Mo chacune | Deux zones d'application : l'active et celle de rechange |

**À installer par câble une dernière fois, avant de fermer le boîtier** : le chargeur de démarrage
(`scripts/flash/flash.sh --boot`) et la table de partitions de l'ESP32 (`idf.py flash`). Les cartes
d'essai portent le chargeur du 7 décembre, qui installe les mises à jour mais ne sait ni compter les
essais ni revenir en arrière : il est à reflasher. Tant que ce n'est pas fait, la fenêtre de mise à
jour l'écrit en ambre, et la commande `update` répond « retour en arrière : non ».

### Sécurités

- **Coupure de courant** : le chargeur n'est jamais réécrit, les deux images restent en flash
  externe, et une demande (installer, revenir) n'est effacée qu'une fois satisfaite : elle est
  rejouée au démarrage suivant. Le premier mot de l'application est écrit en dernier. Essayé sur Mac
  en coupant à chaque étape d'une mise à jour (7 000 coupures sur 36 000 opérations de flash, bonne
  et mauvaise version, première et seconde mise à jour). Non essayé en coupant vraiment le courant.
- **Mot de flash à moitié écrit** : sur le H7, le relire lève une faute. Le chargeur ne relit donc
  jamais l'application entre le début et la fin d'une recopie ; l'essai sur Mac le contrôle. S'il
  prend une faute malgré tout, il redémarre et réinstalle sans relire.
- **Mauvais fichier** : refusé avant toute écriture en flash interne. Essayé sur les cartes le
  7 décembre dans les deux sens (fichier du modem envoyé à la radio et l'inverse). Une image mal
  relue en flash externe a aussi été refusée, sans rien installer (c'était le défaut des cycles
  d'attente, ci-dessous).
- **Accès** : les envois exigent la clé affichée par la radio, qui est aussi le mot de passe du
  point d'accès. Essayé le 7 décembre avec une mauvaise clé (refus). Depuis le 18, la clé fait 10
  chiffres : 8 se cassaient en quelques minutes à partir d'une connexion captée. (Le Wi-Fi sert
  aussi au replay, Bluetooth allumé : voir REPLAY_WIFI.md.)
- **Transfert interrompu** : la radio l'abandonne après 20 s sans données, ou si le modem
  redémarre ; rien n'est alors installé. Ajouté après un cas réel, pas réessayé depuis.
- **Veille** : ni la radio ni le modem ne dorment pendant le mode, un transfert ou la mise à
  l'essai. Un appui long sur B1 (arrêt complet) arrête le mode ; pendant un transfert ou la mise à
  l'essai, l'arrêt attend.

### Mesures (7 décembre, sans la sauvegarde)

| Mesure | Résultat |
|---|---|
| Mise à jour du modem (1,33 Mo) | 9,5 s d'envoi, puis redémarrage et retour en mode mise à jour en 5 s environ |
| Mise à jour de la radio (1,0 Mo) : envoi, transfert par la liaison, vérification | 5,5 s |
| Installation par le chargeur, du redémarrage au retour de la radio | 13,7 s, écran éteint |
| Redémarrage ordinaire après une mise à jour | L'application repart en moins d'une seconde : l'image n'est pas réinstallée |

La sauvegarde ajoute, après le transfert, l'effacement et l'écriture de 1 Mo en flash externe, puis
sa relecture : durée à mesurer. Le modem attend le verdict de la radio 60 s avant d'abandonner.

### Deux pièges rencontrés

- **La flash externe relisait décalé de 2 octets.** Le pilote de la carte lit avec 8 cycles
  d'attente alors que la puce en attend 10. Corrigé dans `CM7/Core/Inc/mt25tl01g_conf.h` ;
  `update flash` refait l'essai d'écriture et de relecture.
- **Passer au Wi-Fi en démontant le Bluetooth à chaud** a fait redémarrer l'ESP32 une fois, un
  téléphone étant connecté. Le modem redémarre maintenant pour entrer dans le mode, avec un
  Bluetooth jamais allumé.

### Limites

- **Le chargeur ne se met pas à jour sans fil.** Un défaut du chargeur ne se corrige que par câble.
  Ce qui est figé avec lui est listé dans `fw_stage.h`.
- **Le modem n'a pas de voie de secours.** Si une version confirmée perd plus tard la liaison ou
  ne démarre plus, rien ne permet de la remplacer : la liaison série de secours du shield (§4)
  n'a pas de micrologiciel. Le chargeur et la table de partitions de l'ESP32 ne se changent pas
  non plus sans fil.
- **Un défaut que la confirmation ne voit pas** (écran noir, tactile muet, son absent) laisse la
  version en place : il reste le retour forcé par B1.
- **Un seul niveau de retour.** La sauvegarde est remplacée à chaque mise à jour reçue en entier et
  vérifiée ; un envoi raté la laisse en place.
- **Les réglages ne suivent pas le retour.** Si une version change le format des réglages ou des
  stations puis est refusée, la précédente ne les relit pas (`App/storage/blob.c` refuse une version
  de bloc qu'il ne connaît pas) et repart des valeurs d'origine.
- **Pas de retour sans fil à une version d'avant la 0.5.0** : elle ne sait pas se confirmer, et
  serait refusée au quatrième démarrage.
- **Flash par câble** : l'en-tête en flash externe décrit toujours la dernière mise à jour sans fil.
  Après un flash par la sonde, B1 tenu 5 s remettrait la sauvegarde de cette mise à jour-là.
- La radio démarre en veille : après sa mise à jour, il faut la rallumer.
- Le mot de passe du réseau de la maison est gardé dans la mémoire du modem (NVS), en clair.
- Les fichiers envoyés par la page web ne sont pas signés, exprès : c'est la voie de secours. La clé de
  session et le contrôle d'intégrité y protègent d'une erreur, pas d'un attaquant qui aurait la clé.
  Ceux qui viennent de GitHub le sont.

### À vérifier sur les cartes

- [ ] `scripts/flash/flash.sh --boot`, puis `update` sur la console : « retour en arrière : oui » ;
- [ ] ESP32 : supprimer `esp32/sdkconfig`, recompiler, `idf.py flash` (chargeur compris). Les
      options ont changé (`sdkconfig.defaults`) ; la compilation s'arrête si le fichier est périmé ;
- [ ] faute de flash : reprogrammer deux fois le mot 0x08020000 avec des données différentes ; le
      chargeur doit réinstaller (LED verte 15 s) et non se bloquer. Toute la reprise repose sur ce
      comportement du H7, jamais observé ici ;
- [ ] vingt mises sous tension à froid, version à l'essai : « démarrage n sur 3 » avance ;
- [ ] options de la puce avant fermeture : protection en écriture (WRP) du secteur 0, `IWDG1_SW` à 1 ;
- [ ] Réglages → Infos → « Mise à jour sans fil » : réseau, clé et adresse s'affichent en une dizaine
      de secondes ; la radio, laissée en veille, ne s'endort pas ; fermer la fenêtre ramène le
      Bluetooth ;
- [ ] envoi de `radio_reveil.bin` par la page : barre de réception, durée de la vérification
      (sauvegarde comprise), écran noir une vingtaine de secondes, puis « Radio mise à jour : version … » ;
      `update` répond « dernière mise à jour adoptée » ;
- [ ] envoi de `bt_modem.bin`, radio en veille au départ : le modem redémarre, l'écran annonce la
      version à l'essai, la page restée ouverte la confirme, l'écran écrit « Module mis à jour :
      version …, confirmée » ;
- [ ] même envoi, page fermée aussitôt : l'ancienne version du modem revient (au plus tard à la
      fermeture de la fenêtre) et l'écran le dit ;
- [ ] version du modem qui s'arrête au début de `app_main` (`abort()`) : l'ancienne revient au
      second démarrage. C'est la preuve que le chargeur flashé a le retour arrière ;
- [ ] « Module : version précédente » : le modem reprend l'autre version, à l'essai ;
- [ ] B1 tenu 15 s en branchant : réglages et stations effacés, l'application repart ;
- [ ] retour forcé : B1 tenu 5 s en branchant, la version d'avant revient ;
- [ ] version défectueuse (par exemple compilée sans `btlink_init()`) : elle est refusée après
      90 s et la précédente revient, avec son annonce à l'écran ;
- [ ] courant coupé pendant l'écran noir de l'installation : la radio repart à la remise sous
      tension.

---

## 11. Téléphone, enceinte et écran (7 décembre 2026, au soir)

### Ce que l'utilisateur voit

- **Écran radio** : une icône Bluetooth dans le bandeau, grise quand un appareil est seulement
  connecté, ambre quand du son passe. Pendant que le téléphone joue, son nom remplace celui de la
  station (« Bluetooth · son du téléphone ») et le cadre de l'image montre le symbole Bluetooth.
  Avec une enceinte, la ligne sous la station se termine par son nom.
- **Réglages › Bluetooth** : le téléphone connecté (ou le nom à choisir sur le téléphone), et
  l'enceinte : « Rechercher une enceinte » ouvre une fenêtre qui liste les appareils audio trouvés,
  les plus proches d'abord ; un appui sur un nom s'y connecte. « Déconnecter l'enceinte » (rouge)
  ramène le poste au téléphone.
- **Notifications** : téléphone connecté ou déconnecté, son envoyé vers l'enceinte, enceinte
  perdue ou injoignable.

### Deux rôles, une bascule

*Remplacé le 8 décembre par le double rôle (§12) ; décrit ici pour mémoire.*

Le modem est récepteur par défaut (le téléphone s'y connecte). Choisir une enceinte envoie
`SPK CONNECT <adresse> <nom>` : le modem enregistre l'enceinte en NVS et redémarre en émetteur,
puis s'y connecte (trois essais à 4 s d'intervalle). S'il n'y arrive pas, il revient au
récepteur et le signale (`SPK FAIL`). `SPK OFF` le ramène au récepteur. Redémarrer plutôt que
démonter la pile à chaud : un redémarrage intempestif avait été vu en démontant le Bluetooth avec
un téléphone connecté (§10).

Pendant qu'une enceinte joue, le haut-parleur du poste se tait, sauf pendant un réveil : une
enceinte éteinte ou hors de portée ne doit pas faire manquer la sonnerie.

### Chemin du son vers l'enceinte

1. La sortie audio de la radio recopie, dans son interruption DMA, ce qui part vers le codec :
   48 kHz, volume et sons superposés compris (`audio_out_tap`).
2. La tâche de liaison le convertit à 44,1 kHz (la pile de l'ESP32 n'accepte que cette fréquence
   en émetteur) : filtre polyphase de 32 points, 128 phases interpolées. Le rapport se corrige
   (±1 000 ppm) pour garder 100 ms d'avance : l'ESP32 consomme au rythme de son quartz.
3. Les paquets radio → modem portent ce son (`BL_FLAG_SPK`) ; le modem annonce dans les siens la
   place libre et le son en attente, et la radio lui en garde ~93 ms d'avance.
4. La pile de l'ESP32 vient le chercher (`esp_a2d_source_register_data_callback`), l'encode en
   SBC et l'envoie. Sans son disponible, elle reçoit du silence. (Depuis le §12 : BTstack, un
   minuteur de 10 ms et l'encodeur SBC de BTstack.)

### Microcoupures du son du téléphone

L'utilisateur entendait des coupures régulières : 59 en 4 minutes de flux. Le téléphone envoie
le son par rafales ; entre deux, le modem n'avait rien, et la radio retombait à un échange toutes
les 100 ms, laissant le son s'accumuler chez le modem. Corrigé : pendant un flux, la radio
échange en continu (toutes les 3 ms quand le modem n'a rien), et le retard visé passe de 200 à
250 ms. La console (`bt`) donne maintenant, depuis le début du flux, le niveau le plus bas du
tampon, le plus long intervalle entre deux arrivées de son et le remplissage du modem ; chaque
coupure est écrite avec ces valeurs. À confirmer à l'écoute.

Radio 0.20.0 (28/12/2026) : ce retard visé s'adapte, de 250 à 750 ms, à chaque coupure ; les
coupures dues à un trou plus long que l'avance, qui passaient pour une pause, sont écrites au
journal ; et les deux conversions de fréquence se font pendant que les paquets passent sur le
bus, la liaison n'ayant plus de marge quand une enceinte joue en même temps
(`MISE_A_JOUR_0.20.0.md`).

### Le morceau du téléphone à l'écran

Le modem écoute aussi AVRCP (contrôleur) : à la connexion et à chaque changement de morceau, il
demande au téléphone le titre, l'artiste et l'album, et les transmet (`META T`, `META A`,
`META B`, 40 octets au plus, coupés sans casser un caractère UTF-8), ainsi que lecture et pause
(`META STATE`). Pendant que le téléphone joue, l'écran radio montre son nom à la place de la
station, l'album sur la ligne du dessous, l'artiste et le titre à la place de ceux du DAB. La
commande `AVRC PLAY | PAUSE | NEXT | PREV` pilote le lecteur du téléphone (pas encore de bouton à
l'écran).

### Vue « téléphone » de l'écran radio

Pendant que le téléphone joue, l'écran radio change de visage : le nom du téléphone passe en petit
en haut, le titre du morceau en grand, puis l'artiste (ambre) et l'album. Les présélections
laissent leur place à quatre touches : précédent, lecture/pause, suivant (commandes AVRCP envoyées
au téléphone) et « Revenir à la radio », en rouge, qui déconnecte le téléphone
(`SINK DISCONNECT`). La pause annoncée par le téléphone (AVRCP) rend la main à la radio même s'il
continue d'envoyer du silence, ce que font beaucoup de téléphones.

### Enceinte muette au premier essai

L'enceinte (« PatSound ») recevait bien le son, 44 185 trames par seconde sans trou, mais avec une
crête de 500 sur 32 768 (−36 dBFS) : la recopie était prise après le volume du poste, dont la
courbe va de −50 à 0 dB (−33,5 dB au volume 33). Elle a maintenant son propre gain, pris avant le
volume du poste, de −25 à 0 dB : l'enceinte règle le reste avec son propre volume. Les sonneries
et le minuteur y partent aussi ; le son des touches non.

### Non vérifié à ce jour

- Le niveau sonore sur l'enceinte après la correction du gain (connexion et flux vérifiés le
  7/12 au soir : format SBC 44,1 kHz stéréo joint, bitpool 2 à 53, 44 185 trames/s demandées).
- L'affichage du morceau avec un vrai téléphone.
- La disparition des microcoupures.

---

## 12. Téléphone et enceinte ensemble : passage à BTstack (8 décembre 2026)

### Essai de faisabilité

Un programme autonome sur l'ESP32 (hors du dépôt), avec BTstack : téléphone → décodage SBC →
tampon → encodage SBC → enceinte (PatSound). Deux obstacles, levés :

- **L'enceinte refusait notre configuration** (AVDTP `SET_CONFIGURATION` rejeté, code 0x29
  « configuration non prise en charge »), puis interrogeait le poste pour trouver un récepteur
  audio et raccrochait. En cause : la classe d'appareil « haut-parleur ». L'enceinte prenait le
  poste pour l'autre moitié d'une paire stéréo (TWS). Le poste se présente maintenant en
  téléphone (0x5A020C) le temps d'appeler l'enceinte, puis redevient haut-parleur (0x240414)
  pour que les téléphones le trouvent.
- **Le son n'arrivait qu'au dixième du débit** : les traces de BTstack, ligne à ligne sur la
  console série à 115 200 bauds, bloquaient la pile. Elles sont coupées.

Avec un téléphone, les deux flux ont tenu ensemble : 44 100 trames/s dans chaque sens. Les
coupures entendues venaient du petit tampon de l'essai (190 ms) : le téléphone envoie par
rafales, et l'essai jetait puis manquait du son.

### Organisation retenue

La radio reste le centre, comme au §11 : quand le téléphone joue et qu'une enceinte est reliée,
son son fait téléphone → modem → radio → modem → enceinte. La radio y applique son volume, son
rattrapage d'horloge (§11) et la priorité des réveils, sans rien de nouveau. Le modem
(`esp32/main/bt.c`) fait tourner BTstack dans sa propre tâche (cœur 0) ; la liaison SPI reste sur
le cœur 1.

- **Paquets** : le son du téléphone et celui de l'enceinte circulent dans les mêmes paquets. Du
  modem vers la radio : son du téléphone dans la zone PCM, son en attente dans `fill` ; enceinte
  reliée (`BL_FLAG_SPK`), la place libre pour son son dans `space`, dans un tampon de
  `BL_SPK_RING_FRAMES` (8 192 trames) : la radio en déduit ce qui attend et en garde ~93 ms
  d'avance. Échanges en continu tant que l'enceinte est reliée ou que le téléphone joue.
- **Messages** : `MODE` répond `MODE DUAL` puis l'état complet des deux côtés. Nouveaux :
  `SPK CFG`, `SPK FAIL BUSY` (l'enceinte sert déjà un autre appareil), `SPK WAIT` (enceinte
  gardée mais absente).
- **Enceinte** : SBC 44,1 kHz, stéréo conjointe, bitpool 53, comme les téléphones. Reliée une
  fois, elle est gardée en NVS (mêmes clés que le premier modem) : rappelée au démarrage, trois
  essais annoncés à 4 puis 8 s, puis un essai discret par minute, sauf pendant que le téléphone
  joue (appeler un appareil absent occupe la radio jusqu'à 5 s). L'écran la montre alors
  « absente, rappel automatique », avec la touche pour l'oublier. Une enceinte rallumée qui
  revient d'elle-même est reprise.
- **Téléphone** : SBC 44,1 ou 48 kHz, AVRCP en contrôleur seulement (titre, artiste, album,
  lecture et pause, commandes du lecteur). Sans rôle de cible AVRCP, le téléphone garde la main
  sur le volume et l'applique lui-même. Un appareil audio qui se connecte de lui-même (classe
  d'appareil audio) n'est pas pris pour un téléphone.
- **Appairage** : clés en NVS (espace « BTstack »). Un téléphone appairé avec l'ancien modem doit
  être oublié puis appairé à nouveau ; un téléphone appairé pendant l'essai (« Relais essai »,
  même adresse) est reconnu.
- **Construction** : BTstack à `~/esp/btstack`, version 8084741 (`esp32/README.md`). Le composant
  BTstack de l'ESP32 ne compile sa partie classique qu'avec le contrôleur en mode double
  (classique + BLE) ; il compile aussi ses sources BLE et de maillage, inertes. L'IRAM manquait
  de 6,8 Ko : les optimisations IRAM du Wi-Fi, qui ne sert qu'aux mises à jour, sont retirées.
  Binaire de 1,1 Mo (zones de 1,9 Mo), 18 Ko d'IRAM libres.

### Mesures (8 décembre, nuit)

- Radio → PatSound : 44 100 trames/s, aucun silence ni saut après les premières secondes, avance
  chez le modem stable entre 3 300 et 3 950 trames, aucune erreur de paquet sur la liaison.
- Après un redémarrage du modem (mise à jour), PatSound est revenue d'elle-même au premier essai.
  Une fois, elle a refusé pendant plus d'une minute (`SPK FAIL BUSY`) : elle s'était sans doute
  reconnectée au téléphone de l'utilisateur pendant que le modem était en Wi-Fi.

- Premier essai avec le téléphone (vers 00 h 50) : appairage, connexion et lecture passent,
  puis le modem redémarre à la première liaison AVRCP, ouverte par lui ou par le téléphone
  (assertion de BTstack : le rôle de cible AVRCP doit être initialisé, même inutilisé ; 4
  redémarrages). Corrigé : cible initialisée, sans enregistrement SDP ni événement.

### Non vérifié à ce jour

- Téléphone et enceinte ensemble avec le modem définitif, après la correction AVRCP. Signalé en
  panne le 25 décembre 2026 (téléphone relié, l'enceinte ne se relie pas) : quatre défauts trouvés
  sur un banc et corrigés dans le module 0.12.0, toujours sans essai sur le poste
  ([`MISE_A_JOUR_0.13.md`](MISE_A_JOUR_0.13.md), `tests/btduo`).
- Le titre du morceau lu par AVRCP avec BTstack, et les touches du lecteur.
- La tenue de la liaison radio de l'ESP32 quand le téléphone et l'enceinte sont loin.
