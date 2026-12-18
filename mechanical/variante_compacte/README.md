# Boîtier Tuner 1975, version basse : la version fabriquée

Boîtier de **260,5 × 122 × 129 mm** en teck de 18 mm (159 mm pour la version haute). Avec les pieds, 137 mm.

**C'est la version retenue** : sa façade et son dos en circuit imprimé ont été envoyés en fabrication chez JLCPCB (`../facades_pcb/`). Le 07/12/2026, les sorties de la version haute (159 mm : modèle, STEP, DXF, vues, rapports) ont été supprimées de `mechanical/` ; elles restent dans l'historique git (commit `2290423`). La macro `../radio_reveil_tuner.py` reste : ce script s'en sert pour construire le modèle.

## Mise à jour du 14/12/2026 : teck de 18 mm, saignées, shield, nappe et fils

**Bois.** L'utilisateur a approvisionné une planche de **teck de 18 mm** : toutes les pièces de bois sont en 18 mm, et la planche du bas passe de 12 à 18 mm.

- **La planche du bas s'épaissit vers le haut**, de 6 mm (paramètre `t_bh`) : son dessous reste à fleur du bas des panneaux, qui sont fabriqués et ne bougent pas (demande de l'utilisateur). Le boîtier garde 129 mm de haut, 137 mm avec les pieds ; les pieds et les côtés ne changent pas.
- **Trois saignées débouchantes** (pas de découpe sélective, demande de l'utilisateur), de 6 mm de profondeur : elles ramènent le bois à Z 12, le dessus de l'ancienne planche de 12 mm, sous les pièces fixées aux panneaux qui descendent plus bas que 18 mm. Il reste 12 mm de bois dessous. Les deux sens sont mélangés pour enlever le moins de bois possible (choix de l'utilisateur) : 41 % du dessus de la planche, 64 cm³, contre 89 % avec deux saignées dans la longueur seulement.
  - **Avant**, dans la longueur, sur toute la largeur : du chant avant jusqu'à 21,4 mm en arrière (Y 3,6 à 25). Elle loge le bas de la carte (bord à Z 13), le capuchon du bouton B1 et le câble audio derrière la carte.
  - **Arrière**, dans la longueur, sur toute la largeur : du chant arrière jusqu'à 17 mm en avant (Y 101,4 à 118,4). Elle loge l'ampli, le convertisseur et l'embase C8 (1 mm devant elle).
  - **Évent**, dans la profondeur, de la saignée avant à la saignée arrière : 27 mm de large, de 56,5 à 83,5 mm du bout gauche de la planche (X 74,5 à 101,5), centrée sur l'axe du tube couché sur 76 mm. Le tube passe à 2,2 mm de ses joues.
  - Les saignées s'ouvrent sur les chants, cachés par la façade et le dos : rien ne se voit de l'extérieur. Il reste deux blocs à 18 mm d'épaisseur, de part et d'autre de la saignée de l'évent. Vue de la planche seule : `compact_planche_bas.png`.
- **Pas de fiche jack** : une fiche coudée sur CN11 descendrait à 13 mm sous le bord de la carte, jusqu'au bas des panneaux, et aucune saignée ne pourrait la loger sans couper la planche. Les sorties de CN11 sont soudées directement sur la prise de la carte (choix de l'utilisateur du 14/12/2026).
- **CN11 n'est pas dans le modèle de la carte** (modèle SolidWorks simplifié) : supposée en X 175 (paramètre `cn11_x`), elle ne sert qu'au départ du câble audio. **À relever sur la carte.**

**Boutons de la carte et bouton imprimé** (14/12/2026, le reste du modèle figé à la demande de l'utilisateur). Le STEP de la Discovery plaçait B1 à 2,15 mm du perçage en X et 1,23 mm en Z, avec le dessus de son poussoir 3,11 mm derrière la face avant de la façade. Le perçage est exact, selon l'utilisateur. Les deux interrupteurs du STEP sont donc retirés de la carte et redessinés (`Boutons_carte`) :
- B1, poussoir bleu Ø4,5 sur l'axe du perçage (X 140,35, Z 19,77), dessus à 2,5 mm sous la face avant (relevés de l'utilisateur) ;
- B2 (reset, noir) à 12,33 mm à gauche, entraxe lu dans le STEP ;
- corps 6 × 6 × 3,43 posés sur la face avant du PCB.

Le bouton imprimé s'y emboîte : le fond de son logement repose sur le poussoir de B1, la tête passe dans le perçage avec 0,35 mm de jeu radial, la collerette reste à 0,8 mm derrière la façade et à 3,1 mm de B2. Paramètres : `b1_depth`, `b1_d`, `b2_dx`, `sw_size`, `sw_h`.

**Shield.** C'est la carte envoyée en fabrication, routage repris à la main le 08/12/2026 : `compact.py build` exporte `hardware/shield_discovery/shield_discovery.kicad_pcb` tel quel, avec ses composants traversants (borniers Phoenix MKDS 1,5, embase HE10 J5, barrettes).

**Câblage** (`cablage.py`, conteneur `Cablage`). Les extrémités sont lues sur les pièces du modèle, les trajets passent dans les espaces libres. Longueurs mesurées sur les tracés, sans la réserve de dénudage :

| Liaison | Fils | Longueur |
|---|---|---|
| Nappe J5 du shield → barrette 2 × 7 de l'Audio Kit | 14 fils au pas de 1,27, deux fiches HE10 serties, fil 1 (liseré rouge) sur le 3V3 du coin | 138 mm d'une fiche à l'autre |
| J1 « 12V IN » ← bornier 12 V de l'IRM-30 | rouge / noir 1 mm², sous l'ESP32 | 165 / 160 mm |
| J2 « 12V>5V » → amorces 12 V du convertisseur | rouge / noir 1 mm², sous l'ESP32 | 130 / 126 mm |
| J3 « 5V IN » ← amorces 5 V du convertisseur | jaune / noir 1 mm², à droite de l'ESP32 | 124 / 126 mm |
| J4 « 12V AMP » → bornier d'alimentation de l'ampli | rouge / noir 1 mm², au-dessus du bois plein, devant le tube de l'évent et sous l'aimant du HP | 253 / 241 mm |
| Ampli → haut-parleur | rouge / noir 0,75 mm² | 142 / 143 mm |
| Sortie CN11 de la carte → entrée de l'ampli | câble blindé Ø3,5 soudé sur la prise, dans la saignée avant derrière la carte, puis le long du côté gauche | 257 mm |
| Secteur : C8 → porte-fusible → IRM-30 (phase), C8 → IRM-30 (neutre) | marron / bleu 0,75 mm² 300/500 V | 62 + 74 / 59 mm |

Les fils partent vers le bas des borniers du shield, chaque paire dans son couloir : J1 et J2 passent sous l'ESP32, J3 à sa droite, J4 devant le tube de l'évent. Au-dessus du bois plein de la planche du bas, ils passent à 0,5 mm au moins. Contrôlé dans le modèle : aucun câble dans le bois, les panneaux ou une pièce qu'il ne relie pas, aucun câble dans un autre ; fils secteur à 11,8 mm au moins de la basse tension et de l'ESP32 ; 40 mm toujours libres à gauche des micro-USB de l'ESP32.

**Non dessinés** : le câble USB de la carte au dongle DAB (ni la prise CN1 de la carte ni les connecteurs du PCB DAB ne sont dans le modèle) et les fils de l'Audio Kit, qui n'en a pas d'autres que la nappe.

**À relever avant de couper les fils** : la position de CN11, l'entrée audio de l'ampli (dessinée comme un connecteur blanc supposé sur son bord gauche) et la polarité du bornier 12 V de l'IRM-30.

## Mise à jour du 08/12/2026

- **Le shield de la Discovery est dans le modèle.** `compact.py build` exporte la carte KiCad de `../../hardware/shield_discovery/` avec les modèles 3D de ses composants (`kicad-cli`) et la pose sur les connecteurs Arduino de la Discovery : conteneur `Shield`, rangé dans celui de la carte, qu'il suit. La broche D15 du shield est calée sur celle de la carte (x 6,0 et z −22,95 dans le STEP de la Discovery) ; le plastique de ses barrettes repose sur le dessus des connecteurs.
- **Encombrement** : 65,7 × 55,2 mm, 24 mm d'épaisseur du bout des barrettes au dessus des borniers, soit 27 mm derrière le circuit de la Discovery (Y 19,7 à 43,7 dans le boîtier). Jeux mesurés dans le modèle : 33 mm jusqu'à l'ESP32, 46 mm jusqu'à l'IRM-30, 27 mm jusqu'au haut-parleur, 15 mm entre le bas du shield et la planche du bas (c'est par là que sortent les fils des borniers), 52 mm jusqu'au côté, devant l'embase de la nappe.
- **Le contrôle des collisions le compare à tout le boîtier**, sauf à la Discovery qui le porte (ses barrettes entrent dans les connecteurs) : aucune collision. Les fils et la nappe sont dessinés depuis le 14/12/2026.

## Mise à jour du 07/12/2026

- **Onglets à 45° entre le dessus et les côtés**, à la demande de l'utilisateur, à la place des coupes droites du 06/12. Le dessus fait 260,5 mm et les côtés 129 mm à la pointe ; l'arrondi R8 de chaque arête du haut est à cheval sur l'onglet.
- **Les vis de coin du haut tombent dans les onglets.** Les perçages des panneaux sont fabriqués et ne bougent pas : sur chaque panneau, les deux vis de coin du haut (X 14,5 et 246, Z 114,5) ont leur axe exactement dans le plan de l'onglet, moitié dans le dessus, moitié dans le côté. C'est ce que les coupes droites évitaient. Il faut coller et laisser sécher avant de percer les avant-trous, puis serrer modérément. Les huit autres vis restent chacune dans une seule planche.
- **La 3D montre les panneaux JLCPCB eux-mêmes** : `compact.py build` exporte les cartes KiCad de `../facades_pcb/` avec `kicad-cli` (FR4, cuivre ENIG, vernis noir, sérigraphie blanche) et les pose sur la façade et le dos. Les panneaux PartDesign restent dans le document, masqués : les contrôles et le DXF portent sur eux. Un contrôle vérifie que contour et découpes coïncident. Seul écart : 0,21 mm² sur le dos, les quatre coins R0,5 de la découpe C8 laissés par la fraise.
- **Bouton d'appui blanc** : depuis le 14/12/2026, c'est la pièce envoyée à JLC3DP, `../bouton_poussoir/bouton_poussoir.step` importé sans modification (empreinte contrôlée) : tête Ø10,8 avec 1 mm de saillie, collerette Ø14 derrière la façade, manchon emboîté sur le poussoir de B1. Le capuchon rouge supposé disparaît.

## Ce qui ne change pas

- L'assemblage : U de 18 mm assemblé d'onglet à 45° (teck depuis le 14/12/2026, chêne auparavant), planche du bas de 18 mm entaillée de trois saignées (12 mm jusqu'au 13/12/2026), feuillures de 7 × 3,6 mm, façade et dos en circuit imprimé FR4 de 1,6 mm (voir `../facades_pcb/`) vissés par six vis.
- La visserie, les pieds et les pièces achetées, à deux exceptions près : les quatre entretoises de l'ESP32 passent de 20 à 35 mm, et le bouton de panneau Gebildet n'est plus utilisé.
- Le panneau qui porte chaque élément : écran et haut-parleur en façade ; tout le reste au dos.
- En façade, l'écran et le haut-parleur gardent leur place, alignés l'un sur l'autre.
- Au dos, le côté audio garde son ordre : ampli en bas à gauche, évent à côté, PCB DAB et antenne en haut.

## Ce qui change

**En façade, il n'y a plus de bouton de panneau** (demande du 06/12/2026). La façade est percée à Ø11,5 devant le bouton B1 de la carte (X 140,35, Z 19,77), sous l'écran. Ce bouton reçoit le bouton d'appui blanc imprimé de `../bouton_poussoir/`. La position du bouton vient du relevé du 06/12/2026 : 21 mm à droite et 26,5 mm sous le perçage bas gauche de l'écran.

**Au dos, l'ESP32 enjambe l'alimentation.** C'est l'empilement à nouveau admis le 06/12/2026 :

- l'ESP32 est sur des entretoises de 35 mm ; son PCB passe 6,5 mm au-dessus de l'IRM-30 ;
- l'IRM-30 reste horizontal, glissé entre les deux rangées d'entretoises ; son bornier secteur dépasse à droite de l'ESP32 et reste accessible, son bornier 12 V est dessous ;
- le convertisseur 5 V est couché sous l'IRM-30, fils 12 V du côté du bornier 12 V ;
- l'embase C8 et le porte-fusible restent en bas à droite, descendus de 10 mm ;
- l'ampli est à 1 mm de la planche du bas, le PCB DAB à 1 mm sous le dessus : 35 mm entre eux, comme la règle de la base le demande.

Pièces à fabriquer :

| Pièce | Cotes | Coupes |
|---|---|---|
| Dessus (teck 18) | 260,5 × 122 à la pointe | onglets à 45° aux deux bouts |
| Côtés (teck 18) | 2 × 129 × 122 à la pointe | onglet à 45° en haut, équerre en bas |
| Planche du bas (teck 18) | 224,5 × 114,8 | équerre, entre les côtés ; trois saignées de 6 mm de profondeur, débouchantes : 21,4 mm depuis le chant avant et 17 mm depuis le chant arrière, sur toute la longueur ; 27 mm de large dans la profondeur, entre les deux, de 56,5 à 83,5 mm du bout gauche |
| Façade et dos (circuit imprimé FR4 1,6) | 237,5 × 117 | JLCPCB |

Le plan de découpe et de perçage de la variante est `dibond_compact.dxf`. Les cotes de tous les perçages sont dans `controle_mecanique.json`.

## Contrôles

153 contrôles passés, aucune erreur, aucune collision :

- 122 contrôles de la base (`tools/validate.py`) passent sans adaptation, dont ceux de l'écran (verre de 106,9 × 59,7 mm et vis aux entraxes 116,5 × 37,5 mm relevés, écran centré sur les perçages) et ceux des onglets ;
- 13 règles de la base décrivaient l'ancienne implantation (bouton de panneau au-dessus de l'écran, façade pleine devant B1, convertisseur debout, aucune emprise qui en recouvre une autre, IRM dans la moitié basse). Elles sont remplacées par 23 contrôles propres à la variante, écrits dans `compact.py`. La liste des règles remplacées est dans `validation.json`.
- 8 contrôles du 14/12/2026, écrits dans `cablage.py` : teck de 18 mm, panneaux inchangés et à fleur du dessous, saignées, pièces au-dessus du bois (0,75 mm au plus près), vis sous le fond des saignées, câbles sans collision, distance du secteur, sens de la nappe.

Ce que vérifient les contrôles propres à la variante :

- seul l'ESP32 enjambe d'autres modules, et seulement l'IRM-30 et le convertisseur ;
- PCB de l'ESP32 à 6 mm au moins au-dessus d'eux, entretoises à 1,5 mm au moins ;
- bornier secteur de l'IRM, porte-fusible et embase C8 hors de l'ESP32, à 8 mm au moins de lui (17 mm mesurés) ;
- 40 mm libres à gauche des micro-USB et de la microSD, 35 mm libres à droite des jacks, carte en place ;
- ouverture Ø11,5 sur l'axe du bouton B1, à 10 mm au moins des vis de la façade, de la fenêtre de l'écran et du bas du panneau (10,2 mm mesurés) ;
- B1 sur l'axe de l'ouverture, dessus de son poussoir à 2,5 mm de la face avant, B2 à 12,33 mm, interrupteurs du STEP retirés de la carte ;
- bouton imprimé lu tel quel dans le STEP envoyé à JLC3DP, emboîté sur B1, sans toucher la façade (0,35 mm) ni B2 (3,1 mm) ;
- circuits JLCPCB superposés à la façade et au dos du modèle : même contour, mêmes découpes ;
- sur la face extérieure du dos, aucune tête de vis sous la collerette de l'évent, la bride C8, le capuchon du fusible ou l'antenne.

## Points à connaître avant de retenir la variante

- **Ordre de montage.** Le bornier 12 V de l'IRM-30 et le convertisseur sont sous l'ESP32 : il faut les câbler avant de poser la carte, et la déposer pour y revenir.
- **Échauffement.** L'alimentation chauffe sous la carte ESP32, avec 6,5 mm d'air entre les deux, dans un coffret fermé. Non calculé.
- **CEM.** L'alimentation à découpage est directement sous l'ESP32. L'antenne du module reste en haut, 18 mm au-dessus du bord de l'IRM-30. Non mesuré.
- **Bouton d'appui.** Sa tête de Ø10,8 a 0,35 mm de jeu radial dans l'ouverture : le centrage de B1 derrière la façade compte. B1 est placé d'après le relevé de l'utilisateur, pas d'après le STEP de la carte.
- **Vis de coin du haut dans les onglets** : voir « Mise à jour du 07/12/2026 ».
- **Jeux serrés.** Ampli à 1 mm de la planche du bas (10 mm dans la base), PCB DAB à 1 mm sous le dessus, entretoises de l'ESP32 et convertisseur à 2 mm de l'IRM-30, cadre du haut-parleur à 0,9 mm sous le dessus.
- **Jacks de l'ESP32.** Il y a maintenant 47 mm à droite des jacks, contre 7,5 mm dans la base : une fiche droite se branche.
- **Fiche HE10 de l'Audio Kit contre la vis du coin.** Dans le modèle, la fiche de 23 mm posée sur la barrette 2 × 7 touche la tête de la vis M3 du coin voisin (0,2 mm³ en commun). La barrette est relevée sur photo à 0,5 mm près : à essayer avant de serrer ; au besoin, une vis M2,5 (tête Ø4,5) dans ce coin.
- **Saignées.** Leur fond passe à 0,75 mm des pièces au plus près (1 mm sous le bord de la carte) : couper à 6 mm de profondeur, pas moins.
- **Câblage.** Le bornier 12 V de l'IRM-30 et les amorces du convertisseur sont sous l'ESP32 : souder et visser J1, J2 et J3 avant de poser la carte.

## Acoustique

Le coffret perd un quart de son volume. Modèle idéal de `tools/acoustics.py`, sans pertes, à confirmer par la mesure.

| | Base | Variante |
|---|---|---|
| Volume de charge net | 2,96 L | 2,09 L (câbles et bois plein de la planche du bas déduits) |
| Accord de l'évent (tube de 80 mm, Ø30 supposé) | 84 Hz | 99 Hz |
| Bosse de la réponse | +5,5 dB à 145 Hz | +7,2 dB à 151 Hz |
| Niveau à 80 Hz | +4,7 dB | +1,6 dB |
| Coupure basse à −3 dB | 64,2 Hz | 72,7 Hz |

Chaque centimètre de profondeur en plus rendrait 0,22 L.

Depuis la radio 0.6.0, l'égaliseur du poste corrige cette bosse et coupe sous l'accord, où la
membrane n'est plus tenue : [`docs/EGALISEUR.md`](../../docs/EGALISEUR.md). Son calcul
(`tools/egalisation.py`) reprend ce modèle avec les pertes du coffret et le moteur du haut-parleur.

## Pourquoi pas plus bas, ni plus étroit

**Hauteur : 129 mm est le minimum de la façade telle qu'elle est dessinée.** Le cadre du haut-parleur (78 mm), centré sur l'écran, arrive à 0,9 mm sous le bois du dessus. Le dos, lui, tiendrait dans moins.

Sans bouton de panneau, plus rien n'occupe la bande sous le haut-parleur. Descendre vers 124 mm demanderait de le baisser de 5 mm, il ne serait plus centré sur l'écran, et de recouper l'évent, dont le tube rencontrerait l'aimant. Non fait.

**Largeur : pas de gain.** En façade, le haut-parleur (cadre de 78 mm) et la carte (129,5 mm avec son connecteur) sont côte à côte ; au dos, toute la largeur est occupée. En rognant trois jeux on gagnerait 6 mm au plus, avec le cadre du haut-parleur à 1,5 mm du bois.

**Sans empilement**, la hauteur ne descendait qu'à 150 mm : l'ESP32 devait rester au-dessus de l'IRM-30 dans le même plan.

## Fichiers

| Fichier | Contenu |
|---|---|
| `compact.py` | script de la variante : valeurs modifiées, construction, contrôles, vues |
| `cablage.py` | saignées de la planche du bas, câble audio, nappe et fils, et leurs contrôles (14/12/2026) |
| `radio_reveil_compact.FCStd` | modèle FreeCAD, paramétrique comme la base, avec les circuits JLCPCB de la façade et du dos et le shield de la Discovery |
| `dibond_compact.dxf` | découpe et perçages des deux panneaux |
| `compact_face.png`, `compact_iso_face.png`, `compact_dos.png`, `compact_dos_interieur.png`, `compact_ecorche.png` | vues |
| `compact_cablage.png`, `compact_saignee.png`, `compact_planche_bas.png` | câblage vu de derrière (dos masqué) ; bas du boîtier vu de gauche (côté masqué) ; planche du bas seule et ses trois saignées |
| `validation.json` | contrôles, mesures, avertissements, règles remplacées |
| `controle_mecanique.json` | rapport de construction, cotes des perçages, valeurs de tous les paramètres |
| `etude_acoustique.json` | réponse calculée, base et variante |
| `doc_decoupe.py` → `decoupe_teck.pdf` | dossier de découpe du teck à imprimer, A4 paysage, 6 pages : débit et plan de débit, dessus, côtés, gabarit 1:1 et coupes de la planche du bas, montage. Les cotes sont lues dans le modèle et vérifiées sur les profils des planches ; `decoupe_teck_eclate.png` est sa vue éclatée |
| `export_rendu.py`, `rendu_interieur.py` → `compact_rendu_interieur.png` | vue réaliste du poste sur un plan de travail (Blender, Cycles, scène procédurale, capture du simulateur sur l'écran) |
| `rendu_cuisine.py` → `compact_rendu_cuisine.png` | vue réaliste du poste sur le plan de travail d'une cuisine, 2400 × 1500 ; reprend les mêmes maillages et les matériaux de `rendu_interieur.py` |

L'export STEP (environ 160 Mo) n'est pas produit par défaut ; l'option `--step` l'ajoute.

## Reconstruire

Depuis la racine du dépôt :

```sh
PY=/Applications/FreeCAD.app/Contents/Resources/bin/python
LANG=fr_FR.UTF-8 $PY mechanical/variante_compacte/compact.py build
LANG=fr_FR.UTF-8 $PY mechanical/variante_compacte/compact.py audit
LANG=fr_FR.UTF-8 $PY mechanical/variante_compacte/compact.py render
LANG=fr_FR.UTF-8 $PY mechanical/variante_compacte/doc_decoupe.py          # decoupe_teck.pdf
LANG=fr_FR.UTF-8 $PY mechanical/variante_compacte/export_rendu.py         # maillages dans le dossier temporaire
blender -b -P mechanical/variante_compacte/rendu_interieur.py              # compact_rendu_interieur.png
# Vue dans la cuisine : capture de l'interface en lecture, puis rendu (400 échantillons)
(cd sim && RADIO_SIM_DIR=$(mktemp -d) SIM_TAP=715,267 SIM_SHOTS=4000 ./build/radio_sim --screenshot radio /tmp/ui.png)
blender -b -P mechanical/variante_compacte/rendu_cuisine.py -- --ecran /tmp/ui_4000.png --samples 400   # compact_rendu_cuisine.png
```

Le PDF imprime un gabarit 1:1 (page 4) : l'imprimer à 100 %, sans « ajuster à la page », et contrôler le trait de 100 mm.

`build` demande `kicad-cli` (KiCad) pour poser les circuits JLCPCB ; sans lui, les panneaux simples restent affichés et le contrôle des circuits échoue. Le shield vient aussi de `kicad-cli` ; sans lui, ou sans `hardware/shield_discovery/`, il n'est pas inséré.

Le script importe la macro de base : une modification des pièces ou des composants dans `radio_reveil_tuner.py` se retrouve dans la variante à la reconstruction suivante. Les valeurs de `OVERRIDES`, le bouton d'appui, le convertisseur couché et les circuits JLCPCB restent ceux de la variante.
