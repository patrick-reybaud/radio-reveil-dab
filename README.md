# Radio-réveil DAB+ sur STM32H747I-DISCO

Un radio-réveil DAB+ dont tout le décodage se fait sur le STM32, dans un boîtier en teck fermé par
deux circuits imprimés noirs. Un ESP32 lui apporte le Bluetooth, le replay de Radio France par le
Wi-Fi et la mise à jour sans fil.

| Dossier | Contenu |
|---|---|
| [`firmware/`](firmware/README.md) | Micrologiciel de la radio (STM32H747, FreeRTOS, LVGL, FAAD2) et son chargeur de démarrage |
| [`esp32/`](esp32/README.md) | Micrologiciel du modem (ESP32-Audio-Kit, ESP-IDF, BTstack) : Bluetooth, Wi-Fi, mise à jour |
| [`sim/`](sim/README.md) | Simulateur Mac de l'interface, captures de tous les écrans |
| [`tests/`](tests/) | Essais sur Mac : DAB, veille, mise à jour, modem, replay, ampli |
| [`mechanical/`](mechanical/README.md) | Boîtier « Tuner 1975 » : macros FreeCAD, façade et dos en circuit imprimé, bouton imprimé |
| [`hardware/shield_discovery/`](hardware/shield_discovery/README.md) | Shield de la Discovery (KiCad) : alimentations, liaison avec l'ESP32, commande de l'ampli |
| [`docs/`](docs/) | Plan de conception, étude Bluetooth, replay, câblage, montage de la nappe, revue |
| [`dab_test/`](dab_test/README.md) | Essais du dongle DAB+ en Python, sur le Mac |
| `scripts/`, `tools/` | Programmation des cartes, console, capture d'écran |

Le boîtier fabriqué est dans `mechanical/variante_compacte/` : un U de teck massif de 18 mm, une
façade et un dos en FR4 noir de 1,6 mm commandés chez JLCPCB (Gerbers dans
`mechanical/facades_pcb/`), 260,5 × 122 × 129 mm.

Les modèles 3D (`*.step`, `*.FCStd`, `*.stl`) sont rangés par Git LFS : `git lfs install` avant de
cloner.

Fiche du projet : https://electro-crea.com/projets/radio-reveil-dab/
