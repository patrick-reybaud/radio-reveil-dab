# Firmware du radio-réveil DAB+ (STM32H747I-DISCO)

Firmware du Cortex-M7 : réception DAB+ par le dongle C100 sur l'USB OTG HS, décodage
HE-AAC v2 (FAAD2) vers le WM8994, interface LVGL sur l'écran DSI tactile, réveils, écoute
différée et basse consommation. Le plan de conception est dans [`../docs/PLAN.md`](../docs/PLAN.md).

## Compiler et flasher

Outils (macOS) : Arm GNU Toolchain dans `/usr/local/arm-gnu-toolchain`, CMake, Ninja,
OpenOCD (flash), STM32CubeIDE (pour `STM32_Programmer_CLI` : options de la puce, `fbdump.sh`).

```sh
cmake -B build -G Ninja && ninja -C build    # build/radio_reveil.elf (~950 Ko de flash)
../scripts/flash/flash.sh                    # recompile, vérifie sonde + UID, programme le M7 et redémarre
../scripts/flash/flash.sh --boot             # idem, et programme aussi le chargeur de démarrage (une fois)
../scripts/flash/flash.sh --check            # vérifie seulement la sonde et l'UID (probes.tsv)
../tools/console.py                          # traces série (115200 bauds), Ctrl-C pour quitter
../tools/cmd.sh status                       # envoie une commande de la console et affiche la réponse
../tools/fbdump.sh ecran.png                 # copie d'écran : lit le framebuffer par SWD
```

**Options de la puce**, réglées une fois par carte avec
`STM32_Programmer_CLI -c port=SWD mode=UR reset=HWrst -ob BCM4=0 FZ_IWDG_SDBY=0`. Sans la connexion
sous reset (`mode=UR`), le micrologiciel d'origine de la carte fait échouer l'écriture. L'outil est
dans STM32CubeIDE ou dans `~/Library/Application Support/stm32cube/bundles/programmer/` (extension
STM32Cube de VS Code). Une carte neuve s'enregistre ensuite dans `scripts/flash/probes.tsv`.

| Option | Valeur | Pourquoi |
|---|---|---|
| `BCM4` | 0 | Le M4 ne démarre pas : le M7 dispose de 1,75 Mo de flash d'un seul tenant, et le domaine D2 peut dormir. Le M4 pourra être relancé par logiciel (Bluetooth, phase 10). |
| `FZ_IWDG_SDBY` | 0 | Le chien de garde est gelé en Standby (arrêt profond), sinon il réveillerait la carte toutes les 32 s. |

L'interface se met au point sur Mac avec le simulateur [`../sim`](../sim/README.md), qui compile
les mêmes sources `App/ui`, `App/app`, `App/clock` et `App/storage`.

## Console série

Les commandes passent par le port série du ST-LINK (`../tools/cmd.sh "<commande>"`) ;
`help` les liste.

| Commande | Effet |
|---|---|
| `status` | heure, mode, état radio, compteurs (AU, Reed-Solomon, sous-débits, dérive en ppm), DLS, différé |
| `list`, `play <n\|SId>`, `stop` | stations, lecture (comme un appui à l'écran), veille |
| `scan [reset]`, `cancel` | scan de la bande III (fusion ou repartir de zéro) |
| `vol <0-100>`, `pause`, `resume`, `live`, `seek <±s>` | son et écoute différée |
| `key up\|down\|left\|right\|enter`, `wake [long]`, `screen <nom>` | joystick, bouton Wakeup, écran de l'interface |
| `tone <n>`, `tone +<n>`, `tone off`, `ring <n>` | sonnerie n seule, sonnerie n superposée à la radio (8 s), arrêt ; déclencher le réveil n |
| `settime AAAA-MM-JJ HH:MM`, `bright <0-100>`, `tasks` | réglage manuel de l'heure, éclairage, tâches FreeRTOS |
| `lp on\|off`, `sleep`, `wut`, `ulpm on\|off`, `audio on\|off`, `deepoff <s>` | essais de la basse consommation (`deepoff` : arrêt complet avec réveil RTC après s secondes ; `rtc` : lecture du RTC) |
| `amp`, `amp on`, `amp off`, `amp auto` | ampli du haut-parleur : état et niveau de sa commande D8 ; forcé allumé ou éteint pour les essais du shield ; retour au pilotage normal |
| `update check`, `update install`, `update cancel` | versions publiées sur GitHub : chercher, installer, abandonner (`App/bt/majauto.c`) ; `update` dit où l'on en est |
| `update`, `update on`, `update off`, `update flash` | mise à jour sans fil : état (dernière réception, version à l'essai ou adoptée, chargeur capable ou non de revenir en arrière) ; lance le mode comme « Par la page web » dans la fenêtre « Mises à jour » (le modem allume son Wi-Fi et sa page web, la clé s'affiche) ; l'arrête ; essai d'écriture et de relecture de la flash externe |
| `replay`, `replay list`, `replay play <n>`, `replay seek <s>`, `replay pause`, `resume`, `stop`, `replay key <clé>` | replay de Radio France : état, liste affichée à l'écran, lecture ; `key` donne au modem la clé de l'API (ou `tools/replay_key.py`) |
| `perf` | réactivité de l'interface : tours de boucle, écart maximal, durée maximale du rendu LVGL |
| `cpu`, `cpu 400`, `cpu 200`, `cpu auto` | vitesse du cœur et charge mesurée (dernière fenêtre, maximum depuis la lecture précédente, accélérations demandées par la charge) ; vitesse imposée pour un essai ; retour au choix selon la charge |
| `bt`, `bt test <s> [diviseur]`, `bt blind <s> [diviseur]`, `bt speed <diviseur>`, `bt send <commande>`, `bt probe`, `bt rate`, `bt reset`, `bt cs <µs> <µs>`, `bt dump [n]` | liaison SPI avec le modem Bluetooth (ESP32) : état et compteurs d'erreurs, essai de débit (`blind` : sans attendre PRÊT, résultat sur la console de l'ESP32), horloge = 100 MHz / diviseur, envoi d'une commande au modem (`BT ON`, `SCAN ON`…), mesure des broches par l'ESP32, débits réels vers l'enceinte sur 60 s (`rate`), reset de l'ESP32, délais de CS, affichage des paquets refusés |

## Organisation

```
CM7/                 démarrage, main.c (tâche principale = interface), interruptions, script de lien
App/drivers/         log (console), display (DSI mode commande + LVGL + tactile), input (joystick,
                     Wakeup), shell (console de commandes)
App/usb/             hôte USB (OTG HS + PHY ULPI) et classe « C100 » (bulk 0x02 / 0x82)
App/radio/           c100.c (protocole du dongle, portage de dab_test/c100.py), radio.c (moteur :
                     tâches radio et audio, API radio.h), slide.c (JPEG/PNG du diaporama)
App/dab/             bibliothèque DAB portable : FIC, superframes, Reed-Solomon, PAD (DLS, DL+, MOT)
App/audio/           audio_out.c (SAI1 → WM8994, volume numérique, dérive par PLL2), timeshift.c,
                     eq.c (égaliseur du haut-parleur : somme des deux voies, filtres, limiteur ;
                     préréglages eq_presets.h générés par ../tools/egalisation.py ; étude : ../docs/EGALISEUR.md),
                     amp.c (commande du 12 V de l'ampli),
                     duo.c (poste et enceinte Bluetooth ensemble : retard du haut-parleur du poste,
                     partage des voies gauche et droite ; fenêtre ../App/ui/ui_duo.c ; essai : make -C ../tests/duo),
                     bips.c (bips de mesure pour régler le retard et les volumes avec le micro d'un téléphone),
                     fx.c (effets sur la radio : bande des 21 dernières secondes, tête de lecture à
                     vitesse et sens variables, boucle, scratch, mode Ambient ; ../docs/EFFETS.md)
App/clock/           clock_rtc.c (RTC en UTC), tz_europe.c (heure de Paris)
App/storage/         réglages et stations (blocs CRC), storage_flash.c (journal en flash)
App/app/             logique applicative portable : modes, réveils, snooze, minuterie
App/ui/              écrans LVGL et polices
App/power/           veilles en mode Stop (heure affichée ; écran éteint, que le bouton rallume et qu'un
                     toucher peut réveiller le temps de montrer l'heure ; arrêt complet), chien de garde,
                     services platform.h ;
                     cpugov.c (vitesse du cœur selon la charge, logique seule) et cpuclk.c (mesure de la
                     charge, changement d'horloge) ; ethphy.c (circuit Ethernet de la carte mis en sommeil
                     au démarrage, par son bus de gestion piloté à la main ; essai : make -C ../tests/ethernet)
App/bt/              btlink.c (liaison SPI5 avec le modem Bluetooth ESP32, tâche « btlink »), btlink_proto.h
                     (format des paquets, commun avec ../esp32), btaudio.c et resample.c (son du téléphone),
                     btspk.c (son vers une enceinte : conversion 48 → 44,1 kHz et régulateur qui suit l'horloge
                     du modem ; essais : make -C ../tests/btspk), btctl.c (état Bluetooth pour l'interface, API
                     btctl.h, simulée par ../sim/bt_sim.c), wifictl.c (réseau Wi-Fi du modem, réglé sur
                     l'écran : API wifictl.h, simulée par ../sim/wifi_sim.c), fwupdate.c et fw_stage.h (mise à jour sans fil : sauvegarde de la
                     version en place, réception, mise à l'essai ; API fwupdate.h, simulée par ../sim/maj_sim.c),
                     majauto.c (versions publiées sur GitHub : quand chercher, quand installer),
                     duoctl.c (profil de l'enceinte reliée, storage/spkprof.c : retard du poste et volume de chaque
                     côté ; messages SYNC de la page de mesure du modem ; partagé avec le simulateur),
                     telctl.c (télécommande : les ordres de la page du modem, exécutés comme un geste à l'écran, et
                     l'état que montre l'écran, redit à chaque changement tant que la page est ouverte ; messages TEL ;
                     essai : make -C ../tests/tel),
                     bugctl.c (déclarer un bug : le titre saisi à l'écran part au modem, qui en fait un ticket
                     GitHub avec le journal ; API bugctl.h, simulée par ../sim/bug_sim.c ; essai : make -C ../tests/bug) ;
                     étude : ../docs/BLUETOOTH_ESP32.md
App/replay/          émissions en replay : rpcat.c (catalogue, partagé avec le simulateur), rpplayer.c (MP3,
                     minimp3), rpchan.c (réception des données du modem) ; API replay.h ; étude : ../docs/REPLAY_WIFI.md
boot/                chargeur de démarrage : premier secteur de la flash, installe l'image reçue sans fil et
                     remet la précédente si elle ne se confirme pas
Middlewares/         FreeRTOS, ST USB Host, LVGL 9.2.2, FAAD2 2.11.2, minimp3 (domaine public)
Drivers/             HAL, CMSIS, BSP de la carte (copiés du package STM32Cube H7 1.13)
```

### Tâches (M7, FreeRTOS)

| Tâche | Prio | Rôle |
|---|---|---|
| `audio` | 5 | tampon différé → FAAD2 → PCM ; PAD (DLS, DL+, diaporama) au moment de l'écoute ; sonnerie ; régulation de dérive. Pile de 96 Ko en DTCM : FAAD2 met ~60 Ko de tableaux sur la pile en SBR + PS. |
| `radio` | 4 | USB et dongle, FIC (services, heure), MSC → superframes → AU → tampon différé, scan |
| `main` | 3 | LVGL (seule tâche à l'utiliser), `app_tick`, `ui_tick`, entrées, console, veille |
| `btlink` | 4 | échanges SPI avec le modem Bluetooth : un paquet toutes les 100 ms au repos, en continu quand du son ou des données circulent |
| `shell` | 2 | réception des lignes de commande |
| temporisateurs | 6 | toutes les 250 ms, mesure de la charge et choix de la vitesse du cœur (`cpuclk.c`) |

### Mémoire

| Zone | Contenu |
|---|---|
| Flash (2 Mo) | chargeur de démarrage (0x08000000, 128 Ko) ; application, code et polices (0x08020000, 1 664 Ko) ; réglages et stations dans les deux derniers secteurs (0x081C0000, 256 Ko) |
| Flash externe QSPI (128 Mo) | image de la dernière mise à jour reçue et sauvegarde de la version qu'elle a remplacée (`App/bt/fw_stage.h`) |
| DTCM (128 Ko) | pile principale, pile de la tâche audio (96 Ko) |
| AXI SRAM (512 Ko) | tas FreeRTOS 208 Ko (FAAD2 en prend ~125 Ko), tampons de rendu LVGL (2 × 38 Ko), données |
| SRAM D2 (non cachable) | tampon DMA du SAI |
| SDRAM (32 Mo) | framebuffer RGB565, tas LVGL (3 Mo), tampon différé (16 Mo ≈ 24 min), tampon du replay (4 Mo), PCM (2 s), diaporama |

### Décisions et écarts par rapport au plan

- **400 MHz** et non 480 : la Discovery est alimentée en SMPS directe, qui interdit le mode VOS0.
- **Le cœur à 200 MHz tant que la charge le permet** (0.6.0). La PLL reste à 400 MHz ; seuls deux
  diviseurs s'échangent (cœur / 2 et bus / 1, au lieu de cœur / 1 et bus / 2), si bien que les bus
  gardent 200 et 100 MHz : aucun périphérique ne voit la différence. La charge est mesurée par le
  temps laissé à la tâche de repos ; le cœur reprend 400 MHz dès qu'on touche l'écran ou que la
  charge dépasse 90 % (75 % deux fois de suite), et revient à 200 après une minute sous 30 %.
  La tâche de repos ne met pas le processeur en sommeil : son courant reste constant, sans
  battement au rythme des interruptions, ce qui compte pour un ampli branché sur la même masse.
  Essai de la logique : `make -C ../tests/horloge`. **Jamais mesuré sur la carte** : `cpu` donne la
  charge réelle, à relever en écoute HE-AAC v2 avec diaporama.
- **Égaliseur et somme des deux voies** (0.6.0) dans l'interruption de la sortie audio, en
  flottants simple précision : `../docs/EGALISEUR.md`. Essai : `make -C ../tests/egaliseur`.
- **Effets sur la radio** (0.8.0) : le son décodé est aussi couché sur une bande en SDRAM ; quand un
  effet est demandé, la tâche audio alimente la sortie par la tête de lecture de cette bande, avec
  un tampon de sortie ramené à 50 ms. Hors effets, le chemin du son est celui d'avant. Le retour au
  direct et les sauts sont faits par la tâche audio. `../docs/EFFETS.md` ; essai :
  `make -C ../tests/effets`, qui fait aussi tourner la tâche audio elle-même (son texte est extrait
  de `radio.c`, à partir du commentaire « Effets (fx.h) : tampon de sortie court » : ne pas le
  déplacer sans adapter le Makefile). **Jamais tourné sur la carte.**
- **FAAD2 reçoit l'AudioSpecificConfig** (`dab_sf_asc`) et non de l'ADTS : seul l'ASC signale
  les trames de 960 échantillons du DAB+.
- **Volume numérique** dans l'interruption DMA : le codec reste à volume fixe, car son bus I2C4
  est partagé avec le tactile (pas d'accès concurrent depuis deux tâches).
- **ULPM désactivé** en veille : la sortie d'ULPM après un mode Stop échoue (rafraîchissement DSI
  bloqué). Le lien reste dans l'état LP-11, le gain perdu est faible. À reprendre (`ulpm on`).
- **Toucher** : un doigt qui glisse hors d'un bouton annule l'appui, avec 24 points de marge
  (`press_check`, `App/ui/ui.c`), sauf sur les curseurs, les molettes et les objets marqués
  `UI_FLAG_DRAG`. Le drapeau `PRESS_LOCK` de LVGL est gardé : sans lui, le bouton voisin prendrait
  l'appui. Il ne peut d'ailleurs pas être retiré par un thème, le constructeur de LVGL le remet
  ensuite. Essai : `sim/tests/test_touch.py`. Le
  tactile est lu toutes les 10 ms, l'I2C4 tourne à 400 kHz, et la tâche radio attend l'USB sur
  notification d'interruption au lieu de boucler. Un son de touche (désactivable dans Réglages ›
  Son ; son niveau suit le volume d'écoute, `audio_out_click`) est mixé dans la sortie audio dès l'appui (au relâchement dans une liste qui défile ou sur une
  molette), seulement sur les boutons, commandes et objets
  marqués `UI_FLAG_CLICK_ZONE` (rangées, cartes) : pas sur le fond d'un écran ni d'une fenêtre.
- **Rien ne se redessine au repos** : chaque rafraîchissement de LVGL envoie une image entière à la
  dalle. Les fonctions de LVGL redessinent l'objet à chaque appel, même à valeur égale ; ce qu'un
  écran repose à chaque tour passe donc par `ui_set_text` (qui reconnaît aussi un texte coupé par
  « … », `App/ui/ui_text.c`), `ui_set_text_color`, `ui_set_bg_color`, `ui_set_border_width` et
  `ui_set_hidden`. Essais : `sim/tests/test_label.c`, et les cas « repos » de `sim/tests/test_touch.py`.
- **Notifications** (`ui_toast`) : chaque écran leur réserve une place (`ui_notif_slot`) où elles
  remplacent l'heure (radio), le titre (menus) ou s'insèrent entre l'heure et la date (veille).
- **Fin du minuteur** : réveil dessiné à la main (`LV_EVENT_DRAW_MAIN`, lignes et arcs) dont le
  marteau frappe les cloches, cadre qui bat ; seules les bandes du cadre et le dessin sont
  invalidés à chaque image. À l'arrêt, le marteau s'amortit (τ = 0,45 s) puis l'alerte s'efface.
- **Sonneries** (`App/audio/tones.c`) : synthétisées en temps réel, sans fichier son ; réveil à
  cloches (résonateurs modaux frappés par un marteau), réveil digital 80 (buzzer 3,15 kHz en
  salves), synthé planant (nappe de dents de scie filtrée, arpège, écho ping-pong), carillon, bip.
  `tests/tones/render` les enregistre en WAV et vérifie leurs niveaux. Le minuteur et le bouton
  « Écouter » passent par une voie superposée, mixée dans l'interruption DMA, qui baisse la radio
  de 12 dB pendant qu'elle sonne ; le réveil en sonnerie, lui, remplace la radio.
- **Arrêt complet** (appui long sur Wakeup) : mode Stop, comme la veille, mais écran en sommeil
  et seuls le bouton (EXTI13, avec anti-rebond : bouton relâché depuis 300 ms avant de dormir,
  encore enfoncé au réveil) et l'alarme RTC d'un réveil le relancent. Le Standby n'est pas
  utilisé : le M4 étant arrêté, seul le domaine D1 y entre, et la sortie par la broche WKUP4
  n'était pas fiable. Le RTC est lu sans registres ombre (périmés après un Stop). Attention :
  les horodatages de la console comptent les ticks FreeRTOS, figés pendant le Stop.
- **Mise à jour sans fil, boîtier fermé** : lancée à l'écran (Réglages → Infos), transportée par le
  Wi-Fi du modem. La version en place est sauvegardée en flash externe avant d'être remplacée ; la
  nouvelle est à l'essai jusqu'à ce que l'interface tourne et que le modem réponde, sinon le chargeur
  remet la sauvegarde (trois démarrages, ou B1 tenu 5 s à la mise sous tension). Depuis la 0.9.0, la
  radio trouve elle-même les versions publiées sur GitHub (`make -C tests/majauto`). Le chargeur se
  flashe par câble (`scripts/flash/flash.sh --boot`) et ne se met pas à jour sans fil. Essai sur Mac,
  coupures de courant comprises : `make -C tests/btmaj`. Veille de la radio et réveils :
  `make -C tests/veille`. Revue complète du 18/12/2026, corrections et points ouverts :
  ../docs/REVUE_2026-12-18.md. Détails, limites et vérifications à faire
  sur les cartes : ../docs/BLUETOOTH_ESP32.md, §10.
- **Ampli du haut-parleur** : son 12 V passe par un interrupteur du shield, commandé par D8 (PJ5,
  actif à 3,3 V, éteint tant que la broche n'est pas pilotée). `App/audio/amp.c` l'allume quand le
  poste doit se faire entendre (radio allumée, réveil, minuteur, essai d'une sonnerie, téléphone en
  lecture) : son retenu 0,3 s le temps qu'il démarre, puis fondu. Il l'éteint 3 s après le dernier
  besoin, après un fondu ; toujours avant le mode Stop et quand le son part vers une enceinte
  Bluetooth. En veille, la première touche le rallume sans s'entendre. Essai sur Mac :
  `make -C tests/ampli`.
- **Modem Bluetooth en veille** : éteint avant chaque entrée en Stop (`BT OFF`, puis RST à la masse)
  et rallumé au réveil par l'utilisateur ou l'alarme, pas aux réveils brefs du RTC ; en mode mise à
  jour, ni lui ni la radio ne dorment. `power_poll()` rappelle `btlink_suspend()` jusqu'à ce qu'il dorme, sans
  bloquer l'interface. Essai sur Mac : `make -C tests/btveille`. Détails et vérifications à faire sur
  la carte : ../docs/BLUETOOTH_ESP32.md, « Veille ».
- **Bus I2C4** (tactile + codec) : verrouillé autour de chaque usage (`App/drivers/i2c_bus.c`),
  délai de transaction ramené de 1 s à 20 ms. Une panne vue une fois — horloges I2C4 et APB du
  RTC coupées dans `RCC->APB4ENR` (0x00000002), cause inconnue — figeait la boucle principale
  (1 s par lecture du tactile), qui ne voyait plus les appuis courts du bouton. Elle est
  maintenant détectée (après chaque Stop et à chaque erreur du tactile), réparée et signalée
  dans la console : « horloges APB4 coupées (APB4ENR=…) ».
- **Dérive d'horloge** : régulateur PI sur le retard total (PCM + AU en attente), filtré, qui agit
  sur le fractionnaire de la PLL2 (±150 ppm max, 0,35 ppm par pas).

## État (27 octobre 2026)

Vérifié sur la carte : énumération et protocole du dongle, scan (6 multiplex, 73 stations à
Marseille en 50 s), lecture HE-AAC v2 sans erreur ni sous-débit, DLS, diaporama JPEG,
heure réglée par le DAB, différé, stockage en flash, interface complète, veille Stop avec
réveil RTC / tactile / bouton.

Arrêt profond et réveil par alarme RTC vérifiés. À vérifier : réveil de l'arrêt profond par le
bouton, consommation (cavalier IDD), DL Plus sur un flux réel (bit de liaison corrigé).
