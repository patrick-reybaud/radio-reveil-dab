# Radio-réveil DAB+ — STM32H747I-DISCO

Plan de conception. Matériel de départ :

- carte **STM32H747I-DISCO** (Cortex-M7 480 MHz + Cortex-M4 240 MHz, 1 Mo de RAM interne,
  32 Mo de SDRAM, 2 × 512 Mbit de QSPI, écran 4" 800×480 DSI tactile capacitif,
  codec audio WM8994 sur SAI1, lecteur microSD, joystick 5 directions, bouton bleu *Wakeup* sur PC13) ;
- dongle **DAB+ wRadio C100** (USB `16c0:05dc`, firmware 10, `C2W`) branché sur l'USB OTG HS (PHY ULPI USB3320).
  Le dongle ne fait que la démodulation : il livre le FIC et le MSC bruts. **Tout le décodage DAB+
  (superframes, Reed-Solomon, HE-AAC) est à faire sur le STM32**, exactement comme le fait déjà `dab_test/` en Python.

Documentation de référence : UM2411 (manuel de la carte), RM0399 (manuel de référence du H747),
ETSI EN 300 401 (DAB), ETSI TS 102 563 (DAB+), ETSI TS 102 980 (DL Plus), ETSI TS 101 499 (Slideshow).

---

## 1. Réponses aux questions

| Question | Réponse |
|---|---|
| Heure et date automatiques via le DAB ? | **Oui.** Le FIC transporte la date et l'heure UTC (**FIG 0/10** : jour julien modifié + heure, à la minute ou à la milliseconde selon la forme) et le décalage local (**FIG 0/9**). On recalcule nous-mêmes l'heure de Paris (règles UE de changement d'heure) plutôt que de faire confiance au décalage diffusé. Tous les multiplex ne diffusent pas l'heure : c'est à vérifier dès la phase 0 sur les multiplex de Marseille. Si aucun ne la diffuse, on garde le réglage manuel. |
| Pause pour écouter en différé ? | **Oui.** On garde le flux **compressé** (unités AAC, environ 11 ko/s à 88 kbit/s) dans un tampon circulaire. 16 Mo de SDRAM donnent à peu près **24 min** de différé, et la microSD permettrait plusieurs heures. Le texte (DLS) et les images sont conservés avec le son, si bien que l'écran reste synchronisé avec ce qu'on entend. |
| Bouton Wakeup pour allumer/éteindre ? | **Oui.** PC13 est la broche de réveil **WKUP4** du H747 : elle sort la carte du mode Stop comme du mode Standby. |
| Basse consommation à l'arrêt ? | **Oui, avec deux niveaux** (voir §5) : appui court sur Wakeup = veille avec l'heure affichée, appui long = tout s'éteint. Le dongle est mis hors tension en coupant le 5 V de l'OTG. Il y a une limite : sur une carte Discovery, le ST-LINK, la SDRAM et les autres composants consomment toujours un peu. |
| Scan et mémorisation ? | **Oui.** On balaye la bande III (canaux 5A à 13F), on lit le FIC de chaque multiplex verrouillé et on enregistre en flash, avec le même principe de fusion que `dabtest.py scan`. |
| Boutons de stations favorites ? | **Oui.** 6 à 8 présélections sur l'écran principal. Un appui long sur une présélection lui attribue la station en cours. |
| Voir le programme en cours ? | **Oui.** On affiche le nom de la station, celui du multiplex, le genre (PTy, FIG 0/17), le **texte défilant DLS** (titre, artiste, émission), les champs **DL Plus** (artiste et titre séparés) et le **diaporama MOT** (pochettes et logos, en JPEG décodé par le décodeur JPEG matériel du H7). Le guide des programmes (EPG/SPI) est rarement diffusé en France : il reste en option. |
| Bluetooth plus tard ? | **Prévu dans l'architecture.** La chaîne audio est découpée en *sources* (DAB, BT-in, sonnerie) et *sorties* (codec, BT-out). Les broches UART et I2S destinées au futur module sont réservées dès maintenant (§8). |

---

## 2. Architecture matérielle

```
                         ┌──────────────────── STM32H747I-DISCO ─────────────────────┐
 Antenne ─ Dongle C100 ──┤ USB OTG HS (ULPI)                                          │
   (rallonge USB)        │                                                            │
                         │  Cortex-M7 (FreeRTOS) ──── SDRAM 32 Mo : framebuffer,       │
                         │                            tampon différé                  │
                         │                       ──── QSPI 128 Mo : polices, images,  │
                         │                            sonnerie (mappé en mémoire)     │
                         │  Cortex-M4 : en attente (réservé au Bluetooth)              │
                         │                                                            │
  Écran 800×480 ◄────────┤ DSI (mode commande + ULPM)   Tactile ◄── I2C4              │
  Casque / ampli ◄───────┤ SAI1 ─► WM8994                                             │
                         │ PC13 Wakeup (WKUP4)  Joystick (volume / présélections)     │
                         │ RTC + LSE 32,768 kHz  microSD (différé long, en option)    │
  Module BT (plus tard) ◄┤ UART + I2S/SAI via le connecteur Arduino ou STMod+          │
                         └────────────────────────────────────────────────────────────┘
```

**Attention à la réception.** La réception est déjà limite à Marseille (7A et 8C verrouillent par
intermittence). Or la carte génère du bruit dans la bande III (174–240 MHz) : SDRAM, DSI, ULPI.
Il faut donc éloigner le dongle et son antenne avec une **rallonge USB** et mesurer le signal
carte allumée.

---

## 3. Architecture logicielle

### Choix techniques

| Domaine | Choix | Pourquoi |
|---|---|---|
| Outils | STM32CubeMX + STM32CubeCLT (CMake, gcc-arm) + VS Code, ou STM32CubeIDE | Tout fonctionne sous macOS. |
| Système | FreeRTOS sur le M7, à 400 MHz | Plusieurs flux temps réel : USB, audio, interface. 400 et non 480 MHz : la carte est alimentée en SMPS directe, qui interdit le mode VOS0. |
| Interface graphique | **LVGL v9** | TouchGFX Designer ne tourne que sous Windows. LVGL s'écrit entièrement en C, sans outil graphique, ce qui convient au *vibe coding*, et exploite le DMA2D. Les écrans (`App/ui/`) n'appellent que LVGL et une API `radio_*` : ils se compilent aussi dans le **simulateur LVGL sur Mac** (SDL2, 800×480), avec une radio simulée, pour itérer sur l'interface sans flasher la carte. |
| USB | Bibliothèque ST USB Host + une **classe « C100 »** maison (bulk 0x02 / 0x82) | C'est la pile la plus éprouvée sur l'OTG HS en ULPI. |
| Décodeur AAC | **FAAD2** (HE-AAC v2 : SBR + PS), réduit au DAB+ | Les stations de Marseille sont toutes en DAB+ à 88 kbit/s. FAAD2 reçoit l'AudioSpecificConfig (trames de 960 échantillons), pas de l'ADTS. |
| Reed-Solomon | RS(120,110) maison en C, sur GF(2⁸) avec le polynôme 0x11D | Simple portage de `dabplus.py`. |
| Stockage | Réglages, stations et réveils en **flash interne** (2 secteurs de 128 Ko en fin de banque 2, journal à double secteur). Ressources graphiques en **QSPI mappé en mémoire**. | On évite de sortir le QSPI du mode mappé pendant les écritures. |
| Décodage d'images | Décodeur JPEG matériel du H7 (diaporama), lodepng pour le PNG | |

### Tâches (sur le M7)

```
 usb_host ──► dab_rx ──► superframe ──► AU + PAD ──► timeshift (SDRAM) ──► aac_dec ──► audio_out (SAI DMA)
                │  FIC        RS, CRC              ▲ écriture    lecture ▲     │
                ▼                                  │                     │     ▼
             fic_parser ──► service_db, horloge    pad_decoder (DLS, DL+, MOT) ──► ui (LVGL)
                                                                                    ▲
                     alarm_mgr ◄── RTC        power_mgr ◄── WKUP, tactile, joystick ┘
```

| Tâche | Rôle | Priorité |
|---|---|---|
| `audio_out` | Double tampon DMA vers SAI1 et WM8994, PCM 48 kHz stéréo | la plus haute |
| `dab_rx` | Lecture du MSC par CIF de 24 ms (débit × 3 octets), lecture du FIC | haute |
| `aac_dec` | AU → PCM, mixage avec la sonnerie, rampe de volume | haute |
| `dab_proc` | Synchro des superframes (fire code), RS, découpage des AU, extraction du PAD | moyenne |
| `ui` | LVGL à environ 30 i/s, rafraîchissement DSI de la zone modifiée seulement | moyenne |
| `alarm_mgr`, `power_mgr`, `storage` | Logique système | basse |

**Dérive d'horloge audio.** L'horloge de l'émetteur DAB et celle du codec ne sont jamais exactement
identiques (écart de ±50 ppm, soit environ 180 ms par heure). On surveille donc le remplissage du
tampon PCM et on corrige la fréquence de la **PLL3 (mode fractionnaire, FRACN)** qui cadence le SAI,
de quelques ppm. La correction est inaudible et ne nécessite pas de rééchantillonnage.

### Arborescence prévue

```
firmware/
  CM7/Core/…            (généré par CubeMX)
  CM4/Core/…            (minimal : le M4 reste en attente)
  Drivers/              HAL + BSP STM32H747I-DISCO (écran, tactile, WM8994, SDRAM, QSPI)
  Middlewares/          FreeRTOS, ST USB Host, LVGL, FAAD2, FatFS
  App/
    dab/      usbh_c100.c  c100.c  fic.c  superframe.c  rs.c  pad.c  dls.c  mot.c  scan.c
    audio/    audio_out.c  aac_dec.c  timeshift.c  mixer.c  tone.c  clock_trim.c
    clock/    rtc.c  tz_europe.c  alarm.c
    power/    power.c
    storage/  settings.c  stations.c
    ui/       ui_main.c  scr_radio.c  scr_standby.c  scr_stations.c  scr_alarms.c
              scr_settings.c  scr_scan.c  scr_ringing.c  theme.c
```

---

## 4. Interface (écran tactile 800×480)

**Radio allumée** (écran principal)
```
┌──────────────────────────────────────────────────────────────────────────┐
│ 07:42  mar. 27 oct.          ⏰ 06:45            ▂▄▆ signal   🔊 ━━━━○── │
├───────────────┬──────────────────────────────────────────────────────────┤
│               │  FIP                                    [Jazz]           │
│   [ image     │  MARSEILLE 8C                                            │
│    diaporama ]│  ▸ Miles Davis — So What  (texte DLS qui défile)         │
│   240×180     │                                                          │
│               │  ⏸ EN DIFFÉRÉ  −03:12   ━━━━━━━━━━━━○━━  [ DIRECT ▶▶ ]   │
├───────────────┴──────────────────────────────────────────────────────────┤
│ [ 1 FIP ] [ 2 Inter ] [ 3 Culture ] [ 4 Nova ] [ 5 ICI Prov ] [ 6 —  ]   │
│ [ ⏯ Pause ]  [ ☰ Stations ]  [ ⏰ Réveils ]  [ ⚙ Réglages ]  [ ⏱ Minuteur ] │
└──────────────────────────────────────────────────────────────────────────┘
```

**Veille** (radio éteinte) : heure en très grand, date, prochain réveil, luminosité faible
(réglages jour et nuit). Toucher l'écran donne accès aux menus sans allumer la radio.

**Sonnerie** : deux grands boutons, **SNOOZE** (toute la surface de l'écran) et **ARRÊTER**.
Le bouton Wakeup arrête aussi la sonnerie.

| Écran | Contenu |
|---|---|
| Stations | Liste défilante triée par nom, filtre par multiplex, étoile = favori. Un appui lance l'écoute, un appui long ouvre le menu « assigner à la présélection n ». |
| Réveils | 4 réveils. Pour chacun : heure, jours (L M M J V S D), réveil avec la radio (dernière station ou station choisie) ou avec une sonnerie (réveil à cloches, réveil digital 80, synthé planant, carillon, bip, avec bouton « Écouter »), volume, montée progressive (0 à 120 s), durée du snooze. La sonnerie choisie sert aussi de secours si la radio ne capte pas. |
| Réglages | Heure (auto DAB ou manuelle), date, luminosité jour et nuit avec horaires, mode de veille (§5), volume max, scan, diagnostic (signal, corrections RS, AU en erreur, version du dongle). |
| Scan | Barre de progression canal par canal, nombre de stations trouvées, choix entre « fusionner » et « repartir de zéro ». |

| Commande physique | Action |
|---|---|
| Wakeup, appui court | Radio allumée ↔ veille (et arrêt de la sonnerie quand elle retentit) |
| Wakeup, appui long (3 s) | Arrêt profond (Standby, écran noir) |
| Joystick haut / bas | Volume |
| Joystick gauche / droite | Présélection précédente / suivante |
| Joystick, appui central | Pause / direct |

**Minuteur de cuisine** (⏱) : compte à rebours de 1 à 60 min (réglable à la minute), accessible radio allumée ou en veille ; à la fin, sa sonnerie (au choix dans Réglages › Son) se superpose à la radio, baissée pendant ce temps, et une alerte plein écran l'arrête. Il remplace la minuterie d'endormissement, jugée peu utile.

---

## 5. Gestion de l'énergie

| État | Écran | Processeur | Dongle | Sortie de l'état |
|---|---|---|---|---|
| **RADIO** | allumé, plein éclairage | Run à 480 MHz | en réception | — |
| **VEILLE** (radio éteinte, Wakeup appui court) | heure affichée, éclairage faible | **Stop**. Le RTC réveille le processeur chaque minute pour redessiner l'heure (environ 50 ms), puis il se rendort. | hors tension (5 V OTG coupé) | Wakeup, tactile, joystick, alarme RTC |
| **ARRÊT PROFOND** (Wakeup appui long) | éteint | **Standby** (RTC et SRAM de sauvegarde conservés) | sans alimentation | Wakeup (WKUP4), alarme RTC |

Pour que l'écran reste affiché pendant que le processeur dort, on pilote l'écran en
**mode commande DSI** : l'écran garde l'image dans sa propre mémoire. Le lien DSI passe en
**ULPM** (veille du lien). ST fournit des exemples pour cette carte (`DSI_CmdMode_*`, `DSI_ULPM_*`).
On utilise ce mode dès le départ, pas uniquement pour la veille.

**Réveil depuis la veille ou l'arrêt profond.** L'alarme RTC est programmée **90 s avant**
l'heure du réveil. Le temps de démarrer l'USB, d'accorder le multiplex et de remplir le tampon,
le son peut monter progressivement à l'heure exacte. Si le multiplex n'est pas verrouillé à
l'heure prévue, on joue la **sonnerie de secours** stockée en QSPI. Un réveil ne doit jamais
rester muet. Le chien de garde (IWDG) est actif en permanence.

---

## 6. Heure automatique

1. À chaque accord sur un multiplex, `fic.c` décode la FIG 0/10 (et la FIG 0/9).
2. Au premier changement de minute reçu, on règle le RTC en UTC. La précision obtenue est
   meilleure que 0,1 s.
3. L'heure locale est calculée par `tz_europe.c` : UTC+1, et UTC+2 du dernier dimanche de mars
   01:00 UTC au dernier dimanche d'octobre 01:00 UTC.
4. Si la radio reste éteinte, on resynchronise une fois par nuit (réveil à 03:30, accord, lecture
   du FIC pendant 2 s, retour en veille). On peut aussi mesurer la dérive pour calibrer le RTC
   (calibration fine du H7).
5. La carte n'a pas de pile de sauvegarde : après une coupure de courant, l'heure est retrouvée
   au premier multiplex reçu.

---

## 7. Écoute différée (timeshift)

- **Tampon circulaire** en SDRAM, de 16 Mo par défaut. Chaque entrée contient
  `{horodatage, longueur, AU AAC, PAD}`.
- **Direct** : le pointeur de lecture suit celui d'écriture, avec environ 0,5 s d'avance d'écriture.
- **Pause** : la sortie audio se tait, mais l'écriture continue. Une fois le tampon plein, on
  continue d'écrire en écrasant le plus ancien, et le décalage est plafonné à environ 24 min
  (l'interface l'indique).
- **Reprise** : la lecture repart du point de pause. Un indicateur « −mm:ss » et un bouton
  **DIRECT** permettent de rattraper le direct. Option ultérieure : saut de ±30 s.
- Changer de station vide le tampon (avec confirmation si on est en différé).
- **Évolution** : passer à la microSD (FatFS, écriture de 11 ko/s) pour plusieurs heures de
  différé, voire pour enregistrer une émission.

---

## 8. Bluetooth (phase ultérieure)

- **Module conseillé** : un **ESP32 classique** (WROOM-32E, pas S3 ni C3, qui n'ont pas le
  Bluetooth classique). Il fait **A2DP sink** (le téléphone envoie la musique vers la radio)
  et **A2DP source** (la radio envoie vers une enceinte), un mode à la fois. Il se pilote par
  UART (commandes texte) et échange l'audio en I2S. Alternative clé en main : un module Qualcomm
  ou Feasycom en commandes AT.
- **Préparation dès maintenant** : réserver dans CubeMX un UART et un SAI ou I2S libres sur le
  connecteur Arduino ou STMod+ (à vérifier dans UM2411, car SAI1 est pris par le WM8994).
  Le code audio passe par des interfaces `audio_source` et `audio_sink`.
- Le M4 pourra piloter le module BT, en communiquant avec le M7 par mémoire partagée et HSEM.
- **Étude de câblage et premier essai du 7/12/2026** (ESP32-Audio-Kit relié par un shield Arduino ;
  bus SPI5 vers la barrette 2×7 de l'Audio Kit, son non compressé dans les deux sens) : voir
  [BLUETOOTH_ESP32.md](BLUETOOTH_ESP32.md). Liaison validée dans les deux sens, son du téléphone
  vers la radio, mise à jour sans fil des deux cartes (chargeur de démarrage `firmware/boot`,
  mode mise à jour Wi-Fi du modem). Micrologiciels : `firmware/App/bt` et `esp32/`.
- **Alimentations et shield** (7/12/2026) : câblage général du 12 V, du 5 V et du 3,3 V, et
  schéma de principe du shield (borniers, interrupteur du 12 V de l'ampli sur D8, 5 V de la
  Discovery, 3,3 V et liaison série de l'ESP32) : voir
  [cablage_shield_alimentation.html](cablage_shield_alimentation.html). Projet KiCad du shield
  (schéma et circuit routé, 8/12/2026) : [`hardware/shield_discovery/`](../hardware/shield_discovery/README.md).

---

## 9. Données mémorisées

```c
typedef struct { uint16_t sid; uint16_t eid; uint32_t khz; uint8_t subch; uint16_t bitrate;
                 char label[17]; char short_label[9]; uint8_t pty; uint8_t last_signal; } station_t;
typedef struct { bool on; uint8_t hh, mm, days; uint8_t source; uint16_t sid;
                 uint8_t volume, fade_s, snooze_min; } alarm_t;
typedef struct { uint16_t presets[8]; alarm_t alarms[4]; uint8_t volume;
                 uint8_t bright_day, bright_night; uint8_t night_from, night_to;
                 uint8_t standby_mode; bool auto_time; uint16_t last_sid; } settings_t;
```

---

## 10. Phases de réalisation

État au 27 octobre 2026 : le firmware est dans [`firmware/`](../firmware/README.md), le simulateur
dans [`sim/`](../sim/README.md).

| # | Phase | Livrable vérifiable | État |
|---|---|---|---|
| **0** | **Validation sur Mac** (Python, `dab_test/`) : heure (FIG 0/9, 0/10), FIG 0/17, PAD | Savoir quels multiplex diffusent l'heure, le DLS et le diaporama. Le code Python sert de **référence** pour le portage en C. | Fait. Le PAD a été validé directement sur la carte (DLS et diaporama de FIP, France Inter, France Culture). |
| 1 | Socle : CMake, M7 seul (M4 arrêté par l'option BCM4 = 0), 400 MHz, SDRAM, FreeRTOS, console série, LVGL en mode commande DSI avec le tactile ; simulateur LVGL sur Mac | Écran et tactile fonctionnels, mêmes écrans dans le simulateur | Fait |
| 2 | USB Host et classe C100 : énumération sur l'OTG HS, echo, version, identify, accord, lecture du FIC | Les services du multiplex 5B s'affichent dans les traces | Fait (5B verrouillé en 0,6 s) |
| 3 | Chaîne DAB+ : superframes, RS, AU, FAAD2, SAI et WM8994, correction de dérive par la PLL2 | **Premier son** sur le jack | Fait (0 AU en erreur, 0 sous-débit) |
| 4 | Scan, base de stations, présélections, écran radio | Radio utilisable au quotidien | Fait (73 stations en 50 s) |
| 5 | Infos programme : DLS, DL+, PTy, diaporama | Titre et pochette affichés | DLS et diaporama faits (JPEG par tjpgd, PNG par lodepng). DL+ corrigé, à confirmer sur un flux réel. |
| 6 | Heure automatique : RTC, fuseau horaire, écran de veille, remise à l'heure nocturne (03:30) | Mise à l'heure sans intervention | Fait |
| 7 | Réveils : moteur d'alarmes, snooze, montée progressive, sonnerie de secours, minuteur de cuisine | Réveil fiable | Fait (logique testée sur Mac) ; à essayer sur une vraie nuit |
| 8 | Écoute différée : tampon SDRAM, pause, direct, interface | Pause et reprise | Fait |
| 9 | Énergie : états, bouton Wakeup, Stop, Standby, coupure de VBUS, chien de garde | Consommation mesurée dans chaque état | Veille Stop, arrêt complet (Stop, écran en sommeil, réveil par Wakeup ou alarme RTC ; le Standby s'est révélé inutilisable avec le M4 arrêté), coupure du VBUS et chien de garde faits. Restent : ULPM (désactivé), mesure au cavalier IDD. |
| 10 | Bluetooth : module, UART + I2S, A2DP sink et source, routage audio | Musique du téléphone et enceinte BT | Fait : [`BLUETOOTH_ESP32.md`](BLUETOOTH_ESP32.md) |
| 11 | Replay des émissions de Radio France par le Wi-Fi du modem | Depuis le direct de France Inter, réécouter une émission passée | Écrit et essayé sur Mac le 16 décembre 2026, **pas encore sur les cartes** : [`REPLAY_WIFI.md`](REPLAY_WIFI.md) |
| 12 | Son, horloges et veille (radio 0.7.1, module 0.6.0) : égaliseur calculé pour le coffret, somme des deux voies, cœur à 200 MHz tant que la charge le permet, recherche du bruit de fond à l'oreille ; veille écran éteint réglable, avec l'heure montrée par un toucher ; codec de l'Audio Kit et circuit Ethernet de la Discovery en sommeil | Un son rééquilibré ; la source du bruit de fond localisée ; l'écran éteint la nuit | Écrit et essayé sur Mac les 18 et 19 décembre 2026, **pas encore sur les cartes** : [`EGALISEUR.md`](EGALISEUR.md), [`MISE_A_JOUR_0.7.md`](MISE_A_JOUR_0.7.md) |
| 13 | Écran principal et effets (radio 0.8.0) : retour de 10 s, pause et avance de 10 s à côté du direct, réveils et minuteur côte à côte ; fenêtre « Effets » : vitesse de ×0,5 à ×2, lecture à l'envers, boucle, scratch tactile, mode Ambient | La radio en direct manipulée comme une bande, à la manière du TP-7 | Écrit et essayé sur Mac le 19 décembre 2026 (moteur : `tests/effets` ; écran et son : simulateur), **pas encore sur les cartes** : [`EFFETS.md`](EFFETS.md) |
| 14 | Wi-Fi à l'écran et recherche (radio 0.8.0, module 0.7.0) : le réseau de la maison se choisit dans Réglages → Wi-Fi, mot de passe au clavier tactile, et sert au replay comme à la mise à jour ; plus de point d'accès ni de formulaire web ; clé Radio France collée dans la page de mise à jour ; recherche d'émissions par mots dans le replay | Wi-Fi réglable boîtier fermé ; *Affaires sensibles* trouvée par la recherche | Écrit et essayé sur Mac (`make -C tests/wifi`, `make -C tests/replay`, simulateur), **pas encore sur les cartes** : [`MISE_A_JOUR_0.8.md`](MISE_A_JOUR_0.8.md) |
| 15 | Retouches après l'essai de la 0.8.0 (radio 0.8.1, module 0.7.1) : émissions favorites dans le replay, gardées par la radio ; son de touche au relâchement dans les listes qui défilent et sur les molettes ; la nuit, un toucher en veille laisse l'éclairage au niveau de nuit ; « Bruit de fond » retiré des Infos | Retrouver *Affaires sensibles* en deux touches ; faire défiler sans « clic » | Écrit et essayé sur Mac le 19 décembre 2026 (`make -C tests/replay`, essais de l'application, simulateur), **pas encore sur les cartes** : [`MISE_A_JOUR_0.8.1.md`](MISE_A_JOUR_0.8.1.md) |
| 16 | Toucher (radio 0.8.2) : un doigt qui quitte un bouton annule l'appui, un doigt posé à côté puis glissé dessus ne le déclenche plus | Un bouton n'agit que si le doigt s'y pose et s'y lève | Écrit et essayé sur Mac le 19 décembre 2026 (`sim/tests/test_touch.py`), **pas encore sur les cartes** : [`MISE_A_JOUR_0.8.2.md`](MISE_A_JOUR_0.8.2.md) |
| 17 | Mises à jour automatiques (radio 0.9.0, module 0.8.0) : versions publiées sur GitHub, fiche signée ; la radio cherche une fois par jour en veille, annonce, et installe sur demande ou toute seule selon le réglage ; le module confirme lui-même sa nouvelle version en retrouvant GitHub | Recevoir une version sans ordinateur | Écrit le 19 décembre 2026, essayé sur Mac (`make -C tests/majauto`, `tests/veille`, simulateur) et sur ESP32 émulé face au vrai GitHub (`tests/majqemu`), **pas encore sur les cartes** : [`MISE_A_JOUR_0.9.md`](MISE_A_JOUR_0.9.md) |
| 18 | Volume et ampli (radio 0.10.0) : molette relative à la place du curseur, niveau affiché à la place de l'heure pendant le réglage, butées visibles ; ampli du haut-parleur coupé sous un seuil de volume réglable ; son des touches au niveau de l'écoute ; sauts de 10 s en replay comme en direct ; l'écran ne se redessine plus quand rien ne change (il l'était vingt fois par seconde) | Régler le son sans viser un curseur, ne plus entendre le souffle de l'ampli à bas volume | Écrit et essayé sur Mac le 24 décembre 2026 (essais de l'application, 61 cas dans le simulateur, textes coupés), **pas encore sur les cartes** : [`MISE_A_JOUR_0.10.md`](MISE_A_JOUR_0.10.md) |
| 19 | Replay des émissions publiées seulement en M4A (radio 0.11.0, module 0.9.0) : le module lit dans la page de la diffusion l'adresse de son fichier, en lit la table et envoie les trames AAC étiquetées en ADTS ; la radio les décode avec FAAD2 | Écouter *Affaires sensibles* et les chroniques, que l'Open API ne donne pas en MP3 | Écrit le 24 décembre 2026, essayé sur Mac (`make -C tests/replay`) et sur ESP32 émulé face aux vrais serveurs (`tests/rpqemu`), **pas encore sur les cartes** : [`MISE_A_JOUR_0.11.md`](MISE_A_JOUR_0.11.md) |
| 20 | Liste des épisodes complète (module 0.10.0, radio inchangée) : le module lit la liste d'épisodes du site de Radio France, par pages de vingt, et la complète par celle de l'Open API (même heure de diffusion des deux côtés) ; une émission que l'API donne en entier en MP3 reste lue par elle | Écouter les rediffusions, avoir chaque jour d'antenne, feuilleter les épisodes plus anciens en une à deux secondes | Écrit le 24 décembre 2026, essayé sur Mac (`make -C tests/replay`) et sur ESP32 émulé face aux vrais serveurs (`tests/rpqemu`), **pas encore sur les cartes** : [`MISE_A_JOUR_MODULE_0.10.md`](MISE_A_JOUR_MODULE_0.10.md) |
| 21 | Radios en ligne (radio 0.12.0, module 0.11.0) : le module interroge l'annuaire libre radio-browser.info (recherche par nom, plus écoutées de France) et ne rend que les stations que le poste lit (MP3, AAC et HE-AAC en flux direct) ; il lit le flux d'une station, en retire les titres et l'envoie à la radio, qui le joue par le lecteur du replay (pause, retour en arrière, retour au direct). Favorites gardées par la radio ; un réveil peut en jouer une, préparée 90 s avant l'heure | Écouter des radios qui ne sont pas dans le DAB+, se réveiller avec l'une d'elles ; sans Wi-Fi ou si elle ne vient pas 20 s après l'heure, la sonnerie du réveil prend le relais | Écrit le 24 décembre 2026, essayé sur Mac (`make -C tests/replay`, et `make web` face aux vrais serveurs ; `test_app` du simulateur pour les réveils) et sur ESP32 émulé face au vrai annuaire et à de vraies stations (`tests/wrqemu`, 102 contrôles), **pas encore sur les cartes** : [`MISE_A_JOUR_0.12.md`](MISE_A_JOUR_0.12.md) |
| 22 | Présélections en ligne et Bluetooth à deux (radio 0.13.0, module 0.12.0) : une touche de présélection garde une station DAB+ ou une radio en ligne, et l'écran d'une radio en ligne est celui du DAB+ (mêmes lignes, mêmes touches du différé, mêmes présélections) ; côté module, quatre défauts corrigés dans la connexion d'une enceinte pendant qu'un téléphone est relié (réponses de la pile envoyées au mauvais appareil, redémarrage sur une enceinte déjà prise, enceinte revenue d'elle-même restée muette, refus passé inaperçu), et la cause d'un échec affichée par la radio | Mémoriser ses radios en ligne comme les autres ; écouter le téléphone sur une enceinte Bluetooth ; boîtier fermé, savoir pourquoi une enceinte ne se relie pas | Écrit le 25 décembre 2026, essayé sur Mac (`make -C tests/btduo`, banc du vrai `bt.c` et de BTstack face à des appareils simulés : 21 scénarios ; `test_app` du simulateur pour les présélections), **pas sur les cartes** : [`MISE_A_JOUR_0.13.md`](MISE_A_JOUR_0.13.md) |

## 11. Points à vérifier et risques

1. **Coupure du 5 V de l'OTG HS** : c'est possible. Il reste à identifier dans le schéma (UM2411)
   la broche qui commande l'interrupteur de puissance, puis à vérifier que le dongle se
   réénumère proprement à la remise sous tension (délai d'initialisation de 8 à 10 s).
2. **Version de l'écran** : la dalle peut être une OTM8009A ou une NT35510 selon la révision
   (MB1166). Le BSP détecte laquelle est montée. Il faut vérifier que le mode commande et l'ULPM
   fonctionnent avec la nôtre.
3. **Parasites radio de la carte** sur la bande III (cf. §2) : rallonge USB et mesure du signal
   à faire tôt, dès la phase 3.
4. **Heure non diffusée** sur certains multiplex : on la prend sur n'importe quel multiplex
   verrouillé qui la diffuse, sinon on règle à la main.
5. **Licence** : FAAD2 est sous GPL : les fichiers publiés doivent être accompagnés de leurs sources.
   Composants et licences : [`LICENCES.md`](../LICENCES.md).
   Helix (RPSL) est l'alternative.
6. **Le protocole C100** n'est connu que par rétro-ingénierie, et l'identité `C2W` n'est pas
   documentée. Il faut porter fidèlement les délais et les séquences de `c100.py` (par exemple
   le délai d'attente de 8 à 10 s à l'initialisation).
