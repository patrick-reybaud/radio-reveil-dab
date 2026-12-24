# Radios en ligne sur un ESP32 émulé

Le vrai code du module (`replay.c`, `wradio.c`, `chan.c`) tourne sur l'ESP32 de QEMU, relié à
Internet, face aux vrais serveurs : l'annuaire radio-browser.info et les flux de quelques stations.
La radio est tenue par `main/banc.c`, qui envoie ses commandes et reçoit les canaux de données par
son vrai code (`rpchan.c`).

Ce qu'il essaie : les plus écoutées de France, une recherche par nom (avec espace et accent), une
recherche sans résultat ; l'écoute de stations en MP3 et en AAC (dont du HE-AAC et du MP3 à
22,05 kHz), par HTTPS et par HTTP, derrière une redirection, avec les titres glissés dans le flux ;
ce qui ne se lit pas (HLS, page web, adresse morte, adresse dont un morceau s'est perdu) ; une pause
de 50 s puis la reprise ; l'arrêt, et la mémoire rendue. Chaque trame reçue est suivie : un titre
mal retiré du flux romprait aussitôt l'enchaînement.

Ce qu'il n'essaie pas : le Wi-Fi, le Bluetooth en même temps, la vraie liaison, le décodage (fait
par la radio : `tests/replay`).

```sh
python ~/esp/esp-idf/tools/idf_tools.py install qemu-xtensa     # une fois
. ~/esp/esp-idf-v5.5.6/export.sh
cd tests/wrqemu && ./lancer.sh                                  # quatre minutes
```

Aucune clé n'est nécessaire. Le banc finit par « == N échec(s) == » mais l'émulateur ne s'arrête pas
seul : l'arrêter ensuite (Ctrl-A puis X, ou par son numéro de processus). `BUILD=<dossier>` construit
ailleurs que dans `build/`.

Les stations écoutées sont de vraies radios : si l'une change d'adresse ou cesse d'émettre, son
contrôle échoue sans que le module y soit pour rien. Leurs adresses sont en tête de `app_main`.
