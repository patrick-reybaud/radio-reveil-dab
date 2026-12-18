# Ancien modem, sur la pile Bluetooth d'ESP-IDF (Bluedroid), version 0.3.0

Gardé pour mémoire : il ne tient qu'un rôle A2DP à la fois (téléphone OU enceinte, bascule par
redémarrage), mais sa pile est sous licence Apache 2.0, sans restriction d'usage. BTstack, qui
le remplace, est gratuite pour un usage non commercial seulement.

Pour y revenir : remettre ces fichiers à leur place (`bt.c`, `bt.h`, `audio.c`, `audio.h`,
`link.c` dans `main/`, `main_CMakeLists.txt` en `main/CMakeLists.txt`, `CMakeLists.txt` et
`sdkconfig.defaults` à la racine de `esp32/`), retirer `components/btstack_config`, effacer
`sdkconfig` et le dossier `build`, puis compiler. Côté radio, `btctl.c` comprend encore
« MODE SINK » et « MODE SPK » ; mais `btlink.c` lit maintenant le son en attente chez le modem
dans `space` (tampon de 8 192 trames) : avec ce modem-ci, il faudrait reprendre `fill`.
