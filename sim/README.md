# Simulateur Mac du radio-réveil

Fait tourner l'interface LVGL (`firmware/App/ui`) et la logique applicative
(`firmware/App/app`, `clock`, `storage`) sur le Mac, avec une radio simulée.

```sh
brew install sdl2 cmake ninja
cmake -B build -G Ninja && ninja -C build
./build/radio_sim                 # fenêtre 800×480, la souris joue le rôle du doigt
(cd build && ctest)               # tests : fuseau horaire (vs zoneinfo), réveils
./screenshots.sh                  # captures de tous les écrans dans screenshots/
```

Capture d'une séquence : `SIM_TAP="400,412" SIM_SHOTS=0,200,400,800 ./build/radio_sim
--screenshot timer_done f.png` touche ARRÊTER une fois le minuteur en sonnerie, puis enregistre
`f_0000.png`, `f_0200.png`… (`SIM_TOAST=<texte>` affiche une notification, `SIM_TIMER=<s>`
lance le minuteur, `SIM_SID=F201` écoute cette station, `SIM_LIVE=1` laisse l'écran `radio` en
direct au lieu de le mettre en pause). Écran `replay` ; `SIM_REPLAY=play`, `pause` ou `load` : une
émission en écoute. Écrans Bluetooth : `settings_bt`, `bt_scan`. Égaliseur : `eq`. Recherche du
bruit de fond du haut-parleur : `bruit`. Mise à jour sans fil : `maj`
(`SIM_MAJ=start`, `transfer`, `save`, `install`, `error`, `old`, `refused`, `essai` ou `module`
fige un état).

Clavier : flèches = joystick (haut/bas volume, gauche/droite présélection), Entrée = pause /
reprise (ou snooze), W = bouton Wakeup (Maj+W = appui long), R = déclencher le réveil 1,
Échap = quitter. L'éclairage est simulé en assombrissant la fenêtre.

Au premier lancement, les stations viennent de `dab_test/stations.json`. Les réglages
sont gardés dans `~/.radio-reveil-sim/` (ou `$RADIO_SIM_DIR`).

| Fichier | Rôle |
|---|---|
| `radio_sim.c` | API `radio.h` simulée : démarrage, accord, DLS, diaporama, différé, scan |
| `bt_sim.c` | API `btctl.h` simulée : `SIM_BT=phone` (téléphone qui joue), `SIM_BT=speaker` (enceinte reliée) ou `SIM_BT=both` (les deux) ; la recherche fait apparaître quatre appareils un à un |
| `replay_sim.c` | faux modem pour le catalogue du replay (`App/replay/rpcat.c`, le vrai) et lecteur simulé ; `SIM_REPLAY_FAIL=WIFI` fait échouer les listes |
| `clock_sim.c` | heure du Mac + réglage manuel |
| `platform_sim.c` | temps, éclairage, journal de la basse consommation et du réveil RTC |
| `storage_file.c` | stockage des réglages et des stations dans des fichiers |
| `fonts_src/gen_fonts.sh` | régénère les polices `App/ui/fonts/` (Montserrat + FontAwesome) |
| `tests/` | tests hôte de `tz_europe.c` et `app.c` |
