# Replay sur un ESP32 émulé

Le vrai code du replay du module (`replay.c`, `rpapi.c`, `m4a.c`, `chan.c`) tourne sur l'ESP32 de
QEMU, relié à Internet, face aux vrais serveurs de Radio France : Open API, pages du site, fichiers
MP3 et M4A. La radio est tenue par `main/banc.c`, qui envoie ses commandes et reçoit les canaux de
données par son vrai code (`rpchan.c`).

Ce qu'il essaie : les épisodes d'*Affaires sensibles* pour une radio qui ne lit que le MP3 puis pour
une radio qui lit l'AAC ; l'écoute d'un épisode en M4A depuis le début, depuis son milieu, sa fin, et
au-delà, chaque trame reçue étant contrôlée ; une tranche de la journée de France Inter des deux
façons, et l'ouverture de chacune de ses diffusions ; une émission en MP3. Il dit aussi la mémoire
utilisée et la marge des piles.

Ce qu'il n'essaie pas : le Wi-Fi, le Bluetooth en même temps, la vraie liaison, le décodage (fait
par la radio : `tests/replay`).

```sh
python ~/esp/esp-idf/tools/idf_tools.py install qemu-xtensa     # une fois
. ~/esp/esp-idf/export.sh
cd tests/rpqemu && ./lancer.sh                                  # deux minutes
```

La clé de l'Open API est lue dans `.radiofrance_local`, à la racine du dépôt (jamais versionné) ;
elle se retrouve dans le dossier de construction (`build/`, ou celui donné par `BUILD`), nulle part
ailleurs. Une quinzaine de demandes à l'API par passage, sur les mille permises par jour.
