# Page de configuration sur un ESP32 émulé

Le vrai serveur web du module (`update.c`) et sa logique des sons (`sonscat.c`) tournent sur l'ESP32 de
QEMU. `lancer.sh` l'interroge depuis le Mac avec `curl`, par la carte réseau de l'émulateur : la page,
l'état, la liste des sons, le dépôt d'un MP3 (accepté, refusé pour son nom, sa taille, son contenu, faute
de place), la suppression, la clé Radio France, les deux contrôles qui remplacent la clé de la session
(en-tête de la page, adresse demandée), et le refus d'un micrologiciel hors mode mise à jour. La radio
est simulée (`main/banc.c`) : elle range les sons en mémoire et répond par les messages de la vraie.

Ce qu'il n'essaie pas : le Wi-Fi, la vraie liaison avec la radio, le Bluetooth allumé en même temps, la
radio elle-même (rangement en flash, lecture : `tests/sons`), et la page dans un navigateur
(`tests/page/faux_poste.py`).

```sh
python ~/esp/esp-idf/tools/idf_tools.py install qemu-xtensa     # une fois
. ~/esp/esp-idf/export.sh
cd tests/pageqemu && ./lancer.sh
```

Il construit dans `build/`, ou dans le dossier donné par `BUILD`, et finit par « N échec(s) ».
`SANS_EXT=1 ./lancer.sh` refait l'essai sur un module sans mémoire externe : l'anneau des traces est
alors en mémoire interne (`esp32/main/memoire.c`).
