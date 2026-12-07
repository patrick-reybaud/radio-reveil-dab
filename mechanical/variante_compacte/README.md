# Variante basse du boîtier Tuner 1975 (proposition du 06/12/2026)

Boîtier de **260,5 × 122 × 129 mm** au lieu de 260,5 × 122 × 159 mm : 30 mm de moins en hauteur (−19 %), profondeur et largeur inchangées. Avec les pieds, 137 mm au lieu de 167.

Ce dossier contient toute la variante. Aucun fichier de `mechanical/` n'a été modifié et rien d'autre ne la référence : **pour revenir en arrière, supprimer le dossier `mechanical/variante_compacte`**.

## Ce qui ne change pas

- L'assemblage : U en chêne de 18 mm à coupes droites, planche du bas de 12 mm, feuillures de 7 × 3,6 mm, façade et dos en circuit imprimé FR4 de 1,6 mm (voir `../facades_pcb/`) vissés par six vis.
- La visserie, les pieds et les pièces achetées, à deux exceptions près : les quatre entretoises de l'ESP32 passent de 20 à 35 mm, et le bouton de panneau Gebildet n'est plus utilisé.
- Le panneau qui porte chaque élément : écran et haut-parleur en façade ; tout le reste au dos.
- En façade, l'écran et le haut-parleur gardent leur place, alignés l'un sur l'autre.
- Au dos, le côté audio garde son ordre : ampli en bas à gauche, évent à côté, PCB DAB et antenne en haut.

## Ce qui change

**En façade, il n'y a plus de bouton de panneau** (demande du 06/12/2026). La façade est percée à Ø11,5 devant le bouton B1 de la carte (X 140,35, Z 19,77), sous l'écran, et ce bouton reçoit un capuchon rouge. La position du bouton vient du relevé du 06/12/2026 : 21 mm à droite et 26,5 mm sous le perçage bas gauche de l'écran. Le capuchon est dessiné avec un Ø de 11 mm et 1,5 mm de saillie : ce sont des suppositions, à remplacer par les cotes de la pièce.

**Au dos, l'ESP32 enjambe l'alimentation.** C'est l'empilement à nouveau admis le 06/12/2026 :

- l'ESP32 est sur des entretoises de 35 mm ; son PCB passe 6,5 mm au-dessus de l'IRM-30 ;
- l'IRM-30 reste horizontal, glissé entre les deux rangées d'entretoises ; son bornier secteur dépasse à droite de l'ESP32 et reste accessible, son bornier 12 V est dessous ;
- le convertisseur 5 V est couché sous l'IRM-30, fils 12 V du côté du bornier 12 V ;
- l'embase C8 et le porte-fusible restent en bas à droite, descendus de 10 mm ;
- l'ampli est à 1 mm de la planche du bas, le PCB DAB à 1 mm sous le dessus : 35 mm entre eux, comme la règle de la base le demande.

Pièces à fabriquer :

| Pièce | Base | Variante |
|---|---|---|
| Dessus (chêne 18) | 260,5 × 122 | inchangé |
| Côtés (chêne 18) | 141 × 122 | 111 × 122 |
| Planche du bas (12) | 224,5 × 112 | inchangée |
| Façade et dos (circuit imprimé) | 237,5 × 147 | 237,5 × 117 |

Le plan de découpe et de perçage de la variante est `dibond_compact.dxf`. Les cotes de tous les perçages sont dans `controle_mecanique.json`.

## Contrôles

142 contrôles passés, aucune erreur, aucune collision :

- 123 contrôles de la base (`tools/validate.py`) passent sans adaptation, dont ceux de l'écran (verre de 106,9 × 59,7 mm et vis aux entraxes 116,5 × 37,5 mm relevés, écran centré sur les perçages) ;
- 13 règles de la base décrivaient l'ancienne implantation (bouton de panneau au-dessus de l'écran, façade pleine devant B1, convertisseur debout, aucune emprise qui en recouvre une autre, IRM dans la moitié basse). Elles sont remplacées par 19 contrôles propres à la variante, écrits dans `compact.py`. La liste des règles remplacées est dans `validation.json`.

Ce que vérifient les contrôles propres à la variante :

- seul l'ESP32 enjambe d'autres modules, et seulement l'IRM-30 et le convertisseur ;
- PCB de l'ESP32 à 6 mm au moins au-dessus d'eux, entretoises à 1,5 mm au moins ;
- bornier secteur de l'IRM, porte-fusible et embase C8 hors de l'ESP32, à 8 mm au moins de lui (17 mm mesurés) ;
- 40 mm libres à gauche des micro-USB et de la microSD, 35 mm libres à droite des jacks, carte en place ;
- ouverture Ø11,5 sur l'axe du bouton B1, à 10 mm au moins des vis de la façade, de la fenêtre de l'écran et du bas du panneau (10,2 mm mesurés) ;
- capuchon rouge posé sur B1, dans l'ouverture sans toucher la façade ;
- sur la face extérieure du dos, aucune tête de vis sous la collerette de l'évent, la bride C8, le capuchon du fusible ou l'antenne.

## Points à connaître avant de retenir la variante

- **Ordre de montage.** Le bornier 12 V de l'IRM-30 et le convertisseur sont sous l'ESP32 : il faut les câbler avant de poser la carte, et la déposer pour y revenir.
- **Échauffement.** L'alimentation chauffe sous la carte ESP32, avec 6,5 mm d'air entre les deux, dans un coffret fermé. Non calculé.
- **CEM.** L'alimentation à découpage est directement sous l'ESP32. L'antenne du module reste en haut, 18 mm au-dessus du bord de l'IRM-30. Non mesuré.
- **Capuchon rouge.** Avec les cotes supposées, il a 0,25 mm de jeu radial dans l'ouverture : le centrage de la carte derrière la façade compte.
- **Jeux serrés.** Ampli à 1 mm de la planche du bas (10 mm dans la base), PCB DAB à 1 mm sous le dessus, entretoises de l'ESP32 et convertisseur à 2 mm de l'IRM-30, cadre du haut-parleur à 0,9 mm sous le dessus.
- **Jacks de l'ESP32.** Il y a maintenant 47 mm à droite des jacks, contre 7,5 mm dans la base : une fiche droite se branche.

## Acoustique

Le coffret perd un quart de son volume. Modèle idéal de `tools/acoustics.py`, sans pertes, à confirmer par la mesure.

| | Base | Variante |
|---|---|---|
| Volume de charge net | 2,96 L | 2,21 L |
| Accord de l'évent (tube de 80 mm, Ø30 supposé) | 84 Hz | 97 Hz |
| Bosse de la réponse | +5,5 dB à 145 Hz | +6,9 dB à 149 Hz |
| Niveau à 80 Hz | +4,7 dB | +2,5 dB |
| Coupure basse à −3 dB | 64,2 Hz | 71,2 Hz |

Chaque centimètre de profondeur en plus rendrait 0,22 L.

## Pourquoi pas plus bas, ni plus étroit

**Hauteur : 129 mm est le minimum de la façade telle qu'elle est dessinée.** Le cadre du haut-parleur (78 mm), centré sur l'écran, arrive à 0,9 mm sous le bois du dessus. Le dos, lui, tiendrait dans moins.

Sans bouton de panneau, plus rien n'occupe la bande sous le haut-parleur. Descendre vers 124 mm demanderait de le baisser de 5 mm, il ne serait plus centré sur l'écran, et de recouper l'évent, dont le tube rencontrerait l'aimant. Non fait.

**Largeur : pas de gain.** En façade, le haut-parleur (cadre de 78 mm) et la carte (129,5 mm avec son connecteur) sont côte à côte ; au dos, toute la largeur est occupée. En rognant trois jeux on gagnerait 6 mm au plus, avec le cadre du haut-parleur à 1,5 mm du bois.

**Sans empilement**, la hauteur ne descendait qu'à 150 mm : l'ESP32 devait rester au-dessus de l'IRM-30 dans le même plan.

## Fichiers

| Fichier | Contenu |
|---|---|
| `compact.py` | script de la variante : valeurs modifiées, construction, contrôles, vues |
| `radio_reveil_compact.FCStd` | modèle FreeCAD, paramétrique comme la base |
| `dibond_compact.dxf` | découpe et perçages des deux panneaux |
| `comparaison_base_compact.png` | silhouettes de la base et de la variante à la même échelle |
| `compact_face.png`, `compact_iso_face.png`, `compact_dos.png`, `compact_dos_interieur.png`, `compact_ecorche.png` | vues |
| `validation.json` | contrôles, mesures, avertissements, règles remplacées |
| `controle_mecanique.json` | rapport de construction, cotes des perçages, valeurs de tous les paramètres |
| `etude_acoustique.json` | réponse calculée, base et variante |

L'export STEP (environ 160 Mo) n'est pas produit par défaut ; l'option `--step` l'ajoute.

## Reconstruire

Depuis la racine du dépôt :

```sh
PY=/Applications/FreeCAD.app/Contents/Resources/bin/python
LANG=fr_FR.UTF-8 $PY mechanical/variante_compacte/compact.py build
LANG=fr_FR.UTF-8 $PY mechanical/variante_compacte/compact.py audit
LANG=fr_FR.UTF-8 $PY mechanical/variante_compacte/compact.py render
LANG=fr_FR.UTF-8 $PY mechanical/variante_compacte/compact.py compare
```

Le script importe la macro de base : une modification des pièces ou des composants dans `radio_reveil_tuner.py` se retrouve dans la variante à la reconstruction suivante. Les valeurs de `OVERRIDES`, le capuchon rouge et le convertisseur couché restent ceux de la variante.
