# Radio-réveil DAB+ sur STM32H747I-DISCO

Un radio-réveil DAB+ dont tout le décodage se fait sur le STM32, dans un boîtier en teck fermé par
deux circuits imprimés noirs. Un ESP32 lui apporte le Bluetooth, le replay de Radio France par le
Wi-Fi et la mise à jour sans fil.

| Dossier | Contenu |
|---|---|
| [`firmware/`](firmware/README.md) | Micrologiciel de la radio (STM32H747, FreeRTOS, LVGL, FAAD2) et son chargeur de démarrage |
| [`esp32/`](esp32/README.md) | Micrologiciel du modem (ESP32-Audio-Kit, ESP-IDF, BTstack) : Bluetooth, Wi-Fi, mise à jour |
| [`sim/`](sim/README.md) | Simulateur Mac de l'interface, captures de tous les écrans |
| [`tests/`](tests/) | Essais sur Mac : DAB, veille, mise à jour, modem, replay, ampli, égaliseur, vitesse du processeur, codec de l'ESP32, circuit Ethernet |
| [`mechanical/`](mechanical/README.md) | Boîtier « Tuner 1975 » : macros FreeCAD, façade et dos en circuit imprimé, bouton imprimé |
| [`hardware/shield_discovery/`](hardware/shield_discovery/README.md) | Shield de la Discovery (KiCad) : alimentations, liaison avec l'ESP32, commande de l'ampli |
| [`docs/`](docs/) | Plan de conception, étude Bluetooth, replay, câblage, montage de la nappe, revue |
| [`dab_test/`](dab_test/README.md) | Essais du dongle DAB+ en Python, sur le Mac |
| `scripts/`, `tools/` | Programmation des cartes, console, capture d'écran |

Ce que fait le poste : radio DAB+ avec texte et pochettes, pause et écoute en différé, quatre réveils
et un minuteur, heure reçue du DAB, veille basse consommation (heure affichée, ou écran éteint
qu'un toucher rallume quelques secondes), Bluetooth dans les deux sens
(téléphone vers le poste, poste vers une enceinte), replay des émissions de Radio France, égaliseur
calculé pour le coffret ([`docs/EGALISEUR.md`](docs/EGALISEUR.md)), mise à jour sans fil avec retour
à la version précédente ([`docs/BLUETOOTH_ESP32.md`](docs/BLUETOOTH_ESP32.md), §10). Dernières
versions : radio 0.7.1, module ESP32 0.6.0 ([`docs/MISE_A_JOUR_0.7.md`](docs/MISE_A_JOUR_0.7.md)).
Ce qui a tourné sur les cartes et ce qui n'a été essayé que sur Mac est dit dans
[`docs/PLAN.md`](docs/PLAN.md), §10.

Le boîtier fabriqué est dans `mechanical/variante_compacte/` : un U de teck massif de 18 mm, une
façade et un dos en FR4 noir de 1,6 mm commandés chez JLCPCB (Gerbers dans
`mechanical/facades_pcb/`), 260,5 × 122 × 129 mm.

Les modèles 3D (`*.step`, `*.FCStd`, `*.stl`) sont rangés par Git LFS : `git lfs install` avant de
cloner.

Fiche du projet : https://electro-crea.com/projets/radio-reveil-dab/
