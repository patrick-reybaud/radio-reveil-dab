# Mise à jour par GitHub sur un ESP32 émulé

Le vrai code du module (`majnet.c`, `majfiche.c`, `update.c`, `trial.c`) tourne sur l'ESP32 de QEMU,
relié à Internet, et va chercher la vraie version publiée sur GitHub : redirections, HTTPS avec les
certificats du module, signature, téléchargement des deux fichiers, écriture en flash, redémarrage sur
la nouvelle version. La radio est simulée (`main/banc.c`).

Ce qu'il n'essaie pas : le Wi-Fi, la vraie liaison avec la radio, le Bluetooth. Le module publié, une
fois démarré dans QEMU, n'y trouve pas son matériel radio.

```sh
python ~/esp/esp-idf/tools/idf_tools.py install qemu-xtensa     # une fois
. ~/esp/esp-idf/export.sh
cd tests/majqemu && ./lancer.sh                                 # la dernière version publiée
MAJ_TAG=v0.9.0 ./lancer.sh                                      # une version d'essai (prerelease)
```

`lancer.sh` construit dans `build/`, ou dans le dossier donné par `BUILD`. Il écrit en tête la version
essayée et ne s'arrête pas de lui-même : après la ligne « N échec(s) », le module redémarre sur la
version publiée, et il faut arrêter l'émulateur (Ctrl-A puis X).
