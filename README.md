# Radio-réveil DAB+ sur STM32H747I-DISCO

Un radio-réveil DAB+ dont tout le décodage se fait sur le STM32. Plan de conception dans `docs/PLAN.md`, firmware dans `firmware/`, simulateur de l'interface dans `sim/`, essais du dongle en Python dans `dab_test/`.

Le boîtier « Tuner 1975 » est dans `mechanical/` : un U en chêne massif, une façade et un dos en circuit imprimé FR4 noir fabriqués chez JLCPCB (Gerbers et réglages de commande dans `mechanical/facades_pcb/`), dessinés par macro FreeCAD. `mechanical/variante_compacte/` est une version plus basse du même boîtier, `docs/BLUETOOTH_ESP32.md` l'étude de l'ajout d'un ESP32 pour le Bluetooth.

Les fichiers STEP ne sont pas dans ce dépôt (trop volumineux) : la macro du boîtier attend `mechanical/STM32H747I-DISCO.step`, un modèle 3D de la carte, à fournir.

Fiche du projet : https://electro-crea.com/projets/radio-reveil-dab/
