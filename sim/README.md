# Simulateur Mac du radio-réveil

Fait tourner l'interface LVGL (`firmware/App/ui`) et la logique applicative
(`firmware/App/app`, `clock`, `storage`) sur le Mac, avec une radio simulée.

```sh
brew install sdl2 cmake ninja
cmake -B build -G Ninja && ninja -C build
./build/radio_sim                 # fenêtre 800×480, la souris joue le rôle du doigt
SIM_RADIO=1 ./build/radio_sim     # radio allumée d'emblée : on l'entend, avec ses effets
(cd build && ctest)               # tests : fuseau horaire (vs zoneinfo), réveils, toucher (20 s)
./screenshots.sh                  # captures de tous les écrans dans screenshots/
```

Sons de l'utilisateur (musiques du réveil et du minuteur) : `SIM_SON=un.mp3,deux.mp3` les dépose comme
le ferait la page de configuration, par le vrai chemin de réception ; ils restent dans la flash
externe simulée (`~/.radio-reveil-sim/flash_externe.bin`) d'un lancement à l'autre, `SIM_SON_VIDE=1`
les efface d'abord. Ils se choisissent et s'écoutent ensuite comme sur le poste.

Capture d'une séquence : `SIM_TAP="400,412" SIM_SHOTS=0,200,400,800 ./build/radio_sim
--screenshot timer_done f.png` touche ARRÊTER une fois le minuteur en sonnerie, puis enregistre
`f_0000.png`, `f_0200.png`… (`SIM_BUS=170000` fait comme si ce réglage d'essai de la fréquence des bus était en service, `SIM_TOAST=<texte>` affiche une notification, `SIM_TIMER=<s>`
lance le minuteur, `SIM_SID=F201` écoute cette station, `SIM_LIVE=1` laisse l'écran `radio` en
direct au lieu de le mettre en pause). Écran `replay` ; `SIM_REPLAY=play`, `pause` ou `load` : une
émission en écoute. Écrans Bluetooth : `settings_bt`, `bt_scan`. Égaliseur : `eq`. Recherche du
bruit de fond du haut-parleur : `bruit`. Effets sur la radio : `fx`. Mise à jour sans fil : `maj`
(`SIM_MAJ=start`, `transfer`, `save`, `install`, `error`, `old`, `refused`, `essai` ou `module`
fige un état ; `nowifi`, `injoignable` : le réseau de la maison manque ; `ancien` : module d'avant
la 0.7.0, avec son point d'accès). Mises à jour par GitHub :
`github` (`SIM_GITHUB=nouvelle`, `module`, `echec`, `refus` ou `ancien` : ce que répond le module
simulé). Wi-Fi : `settings_wifi`, `wifi` (choix du réseau), `clavier`
(`SIM_WIFI=aucun`, `ancien`, `relie`, `echec` ou `essai` ; `SIM_WIFI_VITE=1` : la liste des réseaux
est là tout de suite). Déclarer un bug : `bug` (le clavier du titre ; `SIM_BUG=envoi`, `fait` ou `echec` :
la fenêtre de suivi, en cours, ticket créé ou refusé ; `SIM_BUG=jeton`, `wifi`, `refus`, `droit` ou `muet` : ce
qui fait échouer un envoi lancé à la main). Poste et enceinte ensemble : `duo` (la fenêtre ouverte depuis
l'onglet Bluetooth ; `SIM_BT=speaker` pour voir sa touche sous une enceinte reliée). Recherche du replay : `replay_find` ; émissions favorites : `replay_favs`.
Radios en ligne : `web` (les favorites), `web_find` (une recherche), `web_top` (les plus écoutées) ;
`SIM_REPLAY=web`, `web_pause` ou `web_load` : une radio en ligne en écoute sur l'écran `radio`, en
retard sur le direct, ou en connexion ; `SIM_WEB_FAIL=WIFI` (ou `FILE`, `FORMAT`) : elle ne vient pas ;
`SIM_WEB_FAVS=1` : quelques favorites sur n'importe quel écran (`alarm_edit`) ; `SIM_WEB_PRESETS=1` :
des radios en ligne sur trois touches de présélection, dont deux au nom long ; `SIM_WEB_OLD=1` :
module d'avant la 0.11.0.
Un doigt qui glisse : `SIM_TAP="300,300>300,120"` (`>` répétable ; `300,300+600` : il y reste
600 ms ; `SIM_HOLD=1` : il reste posé pour la capture) ; avec `SIM_DEBUG=1`, la capture dit combien de
sons de touche ont été joués, le volume, et si l'ampli du haut-parleur serait allumé. La molette du
volume se tourne ainsi : `SIM_TAP="620,36>680,36" SIM_HOLD=1` monte de vingt pas et laisse le niveau
affiché. `SIM_REPOS=3000` (avec `SIM_DEBUG=1`) laisse ensuite l'écran tranquille trois secondes et
compte ses redessins, qui doivent être nuls quand rien ne change ; `SIM_REPOS_ZONES=1` dit lesquels.

Clavier : flèches = joystick (haut/bas volume, gauche/droite présélection), Entrée = pause /
reprise (ou snooze), W = bouton Wakeup (Maj+W = appui long), R = déclencher le réveil 1,
Échap = quitter. L'éclairage est simulé en assombrissant la fenêtre.

La radio s'entend : un air synthétique, ou le fichier donné par `SIM_WAV=<fichier.wav>` (16 bits,
48 kHz, lu en boucle), passe par le moteur d'effets de la carte (`App/audio/fx.c`), nourri comme le
fait sa tâche audio. La pause, le retard sur le direct, les sauts de 10 s et la fenêtre « Effets »
(vitesse, envers, boucle, scratch à la souris sur le disque, Ambient) s'essaient donc à l'oreille.
L'égaliseur du haut-parleur, lui, n'est pas appliqué.

Au premier lancement, les stations viennent de `dab_test/stations.json`. Les réglages
sont gardés dans `~/.radio-reveil-sim/` (ou `$RADIO_SIM_DIR`).

| Fichier | Rôle |
|---|---|
| `radio_sim.c` | API `radio.h` simulée : démarrage, accord, DLS, diaporama, différé, scan ; son de la radio par le moteur d'effets |
| `bt_sim.c` | API `btctl.h` simulée : `SIM_BT=phone` (téléphone qui joue), `SIM_BT=speaker` (enceinte reliée), `SIM_BT=both` (les deux) ou `SIM_BT=echec` (enceinte gardée qu'on n'a pas pu joindre ; `SIM_BT_CAUSE=04`, `67`, `A3`, `F1`… : la cause) ; la recherche fait apparaître quatre appareils un à un |
| `replay_sim.c` | faux modem pour le catalogue du replay (`App/replay/rpcat.c`, le vrai), recherche par mots comprise, et lecteur simulé ; `SIM_REPLAY_FAIL=WIFI` fait échouer les listes. Il tient aussi l'annuaire des radios en ligne (`App/replay/wrcat.c`, le vrai, face à une vingtaine de stations) et l'écoute d'un direct |
| `bug_sim.c` | API `bugctl.h` simulée : un bug déclaré devient le ticket n° 42 en six secondes, ou échoue selon `SIM_BUG` |
| `wifi_sim.c` | API `wifictl.h` simulée : six réseaux apparaissent un à un ; une connexion aboutit en 3 s, sauf avec le mot de passe « mauvais123 » (refusé) |
| `clock_sim.c` | heure du Mac + réglage manuel |
| `platform_sim.c` | temps, éclairage, journal de la basse consommation et du réveil RTC |
| `storage_file.c` | stockage des réglages et des stations dans des fichiers |
| `fonts_src/gen_fonts.sh` | régénère les polices `App/ui/fonts/` (Montserrat + FontAwesome) |
| `tests/` | tests hôte de `tz_europe.c` et `app.c` |
