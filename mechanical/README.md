# Radio-réveil « Tuner 1975 »

**État du 7 décembre 2026 : la version fabriquée est la version basse, dans
[variante_compacte/](variante_compacte/)** (260,5 × 122 × 129 mm, façade et dos en circuit imprimé
JLCPCB, que sa 3D montre tels quels). Les sorties de la version haute décrite plus bas (modèle
FreeCAD, STEP, DXF, vues, rapports de contrôle et étude acoustique) ont été supprimées ; elles
restent dans l'historique git (commit `2290423`). La macro [radio_reveil_tuner.py](radio_reveil_tuner.py)
reste, car la version basse la réutilise. Le même jour, **les onglets à 45° entre le dessus et les
côtés sont rétablis** à la demande de l'utilisateur. Les perçages des panneaux étant fabriqués, les
deux vis de coin du haut de chaque panneau tombent dans le plan de l'onglet : voir « Joints et vis
des panneaux ».

État du 13 novembre 2026 : feuillures moins profondes, visserie d’assemblage à tête bombée,
découpe d’écran arrondie, DAB nu et convertisseur 5 V au-dessus du 12 V.
Dos et façade montés de la même façon. **Depuis le 7 décembre 2026 ce sont deux circuits imprimés FR4 de 1,6 mm** (l’épaisseur courante de JLCPCB ; le 2,0 mm coûtait 33,60 $ de plus par panneau), à la place du Dibond de 3 mm : feuillures de 3,6 mm de profondeur, cales d’écran de 2,0 mm, vis M3 × 5 dans les entretoises du dos, entretoises de l’ampli de 8 mm, vis des panneaux en prise sur 10,4 mm. Les mentions du Dibond plus bas décrivent l’état antérieur ; les fichiers de fabrication sont dans [facades_pcb/](facades_pcb/).
**Les cotes non confirmées et la protection secteur empêchent encore de considérer les exports
comme un dossier prêt à fabriquer ou à mettre sous tension.**

Mise à jour du 6 décembre 2026 : carte ESP32-Audio-Kit redessinée d’après le relevé du projet
MAPA (contour et trous mesurés, connecteurs à leur place réelle) ; fixation du PCB DAB retirée
du modèle en attendant d’être redéfinie. Le même jour, les fixations de l’IRM-30, de l’ampli, de
l’embase C8, du convertisseur Bauer et du porte-fusible sont reprises d’après les cotes relevées
par l’utilisateur : voir « Fixations des modules ». Toujours le 6 décembre, un évent bass-reflex
du commerce est ajouté sur le dos et les ouïes de ventilation sont supprimées : voir « Évent
bass-reflex ». Enfin, à la demande de l’utilisateur, **il n’y a plus de plaque intermédiaire ni de
montage protégé côté alimentation** : la doublure isolante et les cales de l’IRM-30 sont
supprimées, tout est fixé directement sur le dos et aucun module n’en recouvre un autre.

Encore le 6 décembre, à la demande de l’utilisateur : **les onglets à 45° sont remplacés par des
coupes droites**, pour qu’aucune vis de panneau ne tombe dans un joint ; chaque panneau reçoit
**six vis** au lieu de quatre, et **quatre pieds en caoutchouc** sont vissés sous la planche du
bas : voir « Construction et montage des deux panneaux ». La rallonge imprimée du bouton bleu
est remplacée par **un bouton-poussoir de panneau Ø12** dans la façade, au-dessus de l’écran :
voir « Bouton marche/arrêt ». Toute la visserie d’assemblage devient **noire, à tête cylindrique
six pans creux, en M3**, y compris pour l’écran et le haut-parleur : voir « Visserie ».

## Fichiers

| Fichier | Usage |
|---|---|
| [variante_compacte/](variante_compacte/) | **Version fabriquée** : modèle FreeCAD avec les circuits JLCPCB, DXF, vues, contrôles et acoustique. |
| [facades_pcb/](facades_pcb/) | Façade et dos en circuit imprimé : cartes KiCad et Gerber envoyés à JLCPCB. |
| [bouton_poussoir/](bouton_poussoir/) | Bouton d’appui imprimé posé sur le bouton B1 de la carte. |
| [radio_reveil_tuner.py](radio_reveil_tuner.py), [radio_lib.py](radio_lib.py) | Construction du modèle, réutilisée par la version basse. |
| [STM32H747I-DISCO.step](STM32H747I-DISCO.step) | Source Discovery conservée, sans modification. |
| [bom_radio_reveil.json](bom_radio_reveil.json) | Nomenclature et les onze liens Amazon fournis, source structurée. |
| [BOM_radio_reveil.xlsx](../outputs/radio-reveil-20261112/BOM_radio_reveil.xlsx) | Nomenclature modifiable, coût des pièces utilisées et achat des lots complets. |

La BOM comporte 44 lignes : cartes et alimentation, audio/RF, câblage, bois et panneaux,
isolation, visserie, finition, usinage et port. Les lignes M18, l’adhésif du PCB DAB, et M06, la
doublure isolante, sont à quantité 0 depuis le 6 décembre dans le JSON ; le classeur du
12 novembre les contient encore. Les lignes M13 (IRM-30 sans cales, M3 × 8) et M15 (entretoises de
l’ESP32 ramenées à 20 mm) ne sont à jour que dans le JSON.
Les lignes M12 (vis de la C8, désormais M2,5 × 10) et M14 (rondelles ajoutées au convertisseur)
sont elles aussi à jour dans le JSON seulement, comme la ligne E15 ajoutée le 6 décembre pour
l’évent bass-reflex, absente du classeur. Il en va de même des lignes M01 et M02 (coupes droites,
côtés de 141 mm), M08 à M16 (visserie noire à tête cylindrique, écran et HP en M3) et M20
(pieds sourcing map), de la ligne E16
ajoutée pour le bouton de façade et de la ligne M07, la rallonge imprimée, passée à quantité 0. L’écran est inclus avec la Discovery. Les intitulés
et sept prix communiqués par l’utilisateur le 12 novembre sont consignés avec leur source.
Le rapprochement de l’embase C8 reste provisoire ; le titre de l’alimentation ne suffit pas à
confirmer la référence exacte IRM-30-12ST utilisée pour sa CAO.

| Élément | Prix du lot communiqué | Coût affecté à un réveil |
|---|---:|---:|
| Pigtail RG316 SMA–SMB 10 cm | 9,31 € | 9,31 € |
| ESP32-A1S | 31,39 € | 31,39 € |
| Amplificateur TPA3118 | 7,99 € | 7,99 € |
| Alimentation Mean Well 30 W | 24,01 € | 24,01 € |
| Visaton FRS-8 | 20,89 € | 20,89 € |
| Deux antennes Vecys, une utilisée | 10,88 €* | 5,44 €* |
| Récepteur MISONDA DAB+ | 25,51 € | 25,51 € |
| **Sous-total connu** | **129,98 €*** | **124,54 €*** |

\* Le texte « €10.8801 » est interprété comme **10,88 € le lot de deux antennes**, à confirmer.
Les montants sont lus après l’intitulé de chaque article dans le message utilisateur ; ce ne
sont pas des prix courants vérifiés sur Amazon. Les 35 autres lignes restent à chiffrer,
notamment Discovery, convertisseur Bauer, grilles, câble USB, embase C8 et fabrication.
**Un prix inconnu n’est jamais compté comme zéro ; le coût complet reste « À compléter ».**
Les cellules jaunes du classeur permettent de saisir les quantités et prix de lots en EUR.
Le calcul distingue la part utilisée et l’achat des lots complets : deux pièces pour les
antennes et les grilles, six pour les embases C8. Main-d’œuvre personnelle, outillage et énergie
ne sont pas valorisés.

## Construction et montage des deux panneaux

Enveloppe du bois **260,5 × 122 × 159 mm**, hors antenne et accessoires saillants.
Par rapport à 272,5 × 122 × 151 mm : **12 mm de moins en largeur, 8 mm de plus en hauteur**.
Le volume extérieur change de moins de 1 %. La hauteur supplémentaire dégage les entretoises
basses de l’ESP32 de l’IRM ; ce chevauchement a été détecté et corrigé lors du contrôle 3D.

- Dessus : 260,5 × 122 × 18 mm à la pointe, **onglets à 45° aux deux bouts** (rétablis le
  7 décembre 2026).
- Côtés : 2 × 159 × 122 × 18 mm à la pointe (129 mm dans la version basse), onglet à 45° en
  haut, coupe d’équerre en bas.
- Dessous : 224,5 × 112 × 12 mm, caché entre les côtés et les deux panneaux.
- Feuillures **avant et arrière de 7 mm de large × 5 mm de profondeur** (au lieu de 7 mm de profondeur) ; bois apparent de 11 mm sur les côtés et en haut.
- Arrondi R8 des deux arêtes supérieures, après collage, à cheval sur l’onglet.
- Façade et dos : **237,5 × 147 × 3 mm**, retrait identique de **2 mm**, jeu périphérique de
  0,5 mm, six trous Ø3,4 aux mêmes coordonnées X/Z. Six vis à bois Ø3 × 12 par panneau.
- Quatre pieds en caoutchouc Ø15 × 8 mm sous la planche du bas : hauteur hors tout 167 mm.

### Joints et vis des panneaux

Depuis le 7 décembre 2026, le dessus et les côtés sont de nouveau **assemblés d’onglet à 45°**,
à la demande de l’utilisateur ; ils avaient été remplacés le 6 décembre par des coupes droites.
Chaque onglet va du coin extérieur au coin intérieur du U. Les côtés et la planche du bas se
rejoignent toujours en X 18 et X 242,5.

**Les deux vis de coin du haut de chaque panneau tombent dans l’onglet.** Elles sont à 3,5 mm
du bois intérieur dans les deux directions, donc exactement sur la diagonale à 45° : leur axe est
dans le plan du joint collé, moitié dans le dessus, moitié dans le côté. Les panneaux en circuit
imprimé sont fabriqués, leurs perçages ne peuvent plus bouger. Coller l’onglet et laisser sécher
avant de percer les avant-trous, puis serrer modérément : une vis forcée peut ouvrir le joint.

Cotes de la version basse (Z 144,5 dans la version haute) :

| Vis de chaque panneau | X | Z | Planche |
|---|---:|---:|---|
| Coins du haut | 14,5 et 246 | 114,5 | Dessus et côté, dans le plan de l’onglet |
| Milieu du haut | 130,25 | 114,5 | Dessus |
| Coins du bas | 14,5 et 246 | 4 | Côtés |
| Milieu du bas | 130,25 | 4 | Chant de la planche du bas |

Les huit autres vis sont chacune dans une seule planche. Elles restent proches des joints et des
faces : l’épaulement de feuillure ne fait que 7 mm de large, donc l’axe d’une vis est à 3,5 mm du
joint ou de la face la plus proche, soit 2 mm de bois autour du fût.

Le bois est du **teck de 18 mm** depuis le 14 décembre 2026 (planche approvisionnée par
l’utilisateur ; du chêne auparavant). Toutes les pièces sont en 18 mm, planche du bas comprise :
dans la version fabriquée (`variante_compacte/`), elle monte de 6 mm, son dessous reste à fleur
des panneaux et trois saignées débouchantes la ramènent à 12 mm sous les pièces ; le boîtier
garde 129 mm de haut. Les vis des panneaux font Ø3 × 12 : 9 mm de prise dans le bois, soit
trois diamètres, suffisent dans un bois dur. **Percer des avant-trous Ø2,5, profonds de 11 mm**,
diamètre à valider sur une chute avec les vis reçues, et cirer les vis. Même précaution pour les
vis inox des pieds. Le teck est gras : dégraisser à l’acétone les faces à coller (onglets, planche
du bas) juste avant l’encollage, sinon la colle tient mal.
Pour ajouter des vis sur les grands côtés, compléter `LONG_X` dans le script.

Un onglet colle deux bois de bout coupés à 45° : la colle seule tient mal. Prévoir des Domino
ou des lamelles dans les onglets, et des tourillons ou des Domino pour la planche du bas, en les
tenant à plus de 20 mm des chants avant et arrière pour ne pas croiser les vis.
Ces renforts ne sont pas modélisés.

### Pieds

[sourcing map 15 × 12 × 8 mm](https://www.amazon.fr/dp/B09NKV9DC9), lot de 36 avec vis et
rondelles inox, choisis par l’utilisateur. Quatre pieds sous la planche du bas, axes à 15 mm de
ses bords : X 33 et 227,5, Y 20 et 102. Les cotes Ø15, Ø12, hauteur 8 et vis 3 × 10 viennent de
l’annonce, dont la page n’a pas pu être ouverte ; le logement de la tête de vis est estimé. Avec
3,5 mm de matière sous la tête, la vis entre de 6,5 mm dans le bois de 12 mm : **mesurer ce qui
dépasse du pied avant de visser**, la vis ne doit pas traverser la planche.

### Bouton marche/arrêt

[Gebildet 12 mm inox momentané](https://www.amazon.fr/dp/B0811QKG1R), lot de 10, variante
**tête plate**, choisi par l’utilisateur. Il remplace la rallonge imprimée sur le bouton bleu B1 :
le fichier `rallonge_bouton.stl` n’est plus produit et la façade n’est plus percée devant B1.

- Perçage **Ø12,2** de la façade en **X 177,6 / Z 124,65** : centré au-dessus de l’écran, à
  mi-hauteur entre le verre et le bois du dessus. La tête Ø14 est à 16,4 mm de l’un et de l’autre.
- Le bouton ne pouvait pas rester sous l’écran : la Discovery y occupe tout l’espace, à 10 mm au
  plus derrière la façade. Au-dessus de l’écran, il reste 70 mm libres derrière les broches.
- Câblage : deux fils soudés **en parallèle des deux bornes du bouton bleu B1**. Le firmware ne
  change pas. Le bouton doit être momentané, pas à verrouillage.
- **Retirer le capuchon bleu de B1.** Son enveloppe arrive à 0,11 mm du dos de la façade : un
  écart de calage pourrait le maintenir appuyé.

Le Ø12 vient de l’annonce et la tête Ø14 de celle de la version noire du même bouton ; les pages
n’ont pas pu être ouvertes. La saillie de la tête (2 mm), la longueur du corps (15 mm), l’écrou
(14 mm sur plats) et les broches (5 mm) sont estimés : à mesurer avant d’usiner la façade.

### Visserie

À la demande de l’utilisateur (6 décembre 2026), toute la visserie d’assemblage du modèle est
**noire, à tête cylindrique six pans creux** (tête Ø5,5 × 3 mm, clé de 2,5), écrous et rondelles
noirs compris, et **d’un seul diamètre, M3 ou Ø3** :

| Emplacement | Vis | Perçage du Dibond |
|---|---|---|
| Façade et dos sur le bois | 12 vis autotaraudeuses pour bois Ø3 × 12 | Ø3,4 |
| Haut-parleur | 4 × M3 × 16, rondelle Ø7 et écrou derrière le cadre | Ø3,4 (au lieu de Ø4,3) |
| Écran de la Discovery | 4 × M3 × 12 | Ø3,4 (au lieu de Ø4,5) |
| IRM-30, convertisseur | M3 × 8 et écrous | Ø3,4 |
| ESP32, ampli | M3 × 6 côté dos ; côté PCB, M3 × 5 pour l’ESP32 et M3 × 4 pour l’ampli | Ø3,4 |
| Embase C8 | 2 × M2,5 × 10 et écrous | Ø2,7 |

Seule exception : les deux vis de la C8 restent en M2,5, car les trous de sa bride mesurent
2,5 mm. Les vis inox livrées avec les pieds sont conservées ; elles ne se voient pas.

- **Écran.** Les perçages et les vis passent en M3 parce que l’utilisateur modifie le montage de
  la Discovery. Ce montage reste à redéfinir : le modèle garde les quatre positions et les cales.
- **Haut-parleur.** Les lumières du cadre sont dessinées à 4,5 mm de large, pour du M4 : une
  rondelle Ø7 porte sur chaque lumière, sous l’écrou M3. Largeur réelle à mesurer.
- **Ampli.** Ses entretoises ne font que 6 mm : côté PCB, une M3 × 4 remplace la M3 × 5, qui
  rencontrait la vis du dos à l’intérieur de l’entretoise.
- **Têtes.** Elles dépassent de 3 mm du Dibond, soit 1 mm devant le chant du bois, les panneaux
  étant en retrait de 2 mm.
- **Approvisionnement.** Des vis pour bois à tête cylindrique six pans creux noires existent sur
  Amazon, vendues comme « vis autotaraudeuses à six pans creux », en M3 × 12. Les fiches sont
  souvent imprécises : vérifier sur les photos que la tête est cylindrique et non bombée.

Les perçages ne sont pas fraisés. La visserie intégrée au STEP fabricant de la Discovery et les
vis de bornier restent des détails du matériel acheté.

Les deux panneaux restent les seules pièces Dibond usinées. Le grand capot secteur, ses
perçages, la doublure isolante de 0,5 mm et les cales de l’IRM-30 sont supprimés : chaque module
est fixé directement sur le dos (demande de l’utilisateur du 6 décembre 2026).
Tous les modules arrière se démontent avec le dos ; prévoir les connexions débrochables côté
basse tension et la retenue du faisceau secteur pour ne pas tirer sur les bornes.

La largeur est surtout imposée par le cadre HP de 78 mm et la Discovery de 127 mm avec son
connecteur débordant. La baie HP passe de 100 à 88 mm : il reste nominalement 5 mm entre le
cadre du HP et la paroi gauche. Une baie de 82 mm donnerait 254,5 mm hors tout, mais seulement
2 mm à cet endroit, avant tolérances, grille réelle et montage. Cette limite géométrique ne
justifie pas une réduction supplémentaire tant que les composants ne sont pas relevés.

Vues de la version basse, avec les panneaux JLCPCB :

![Vue avant](variante_compacte/compact_iso_face.png)
![Vue arrière](variante_compacte/compact_dos.png)
![Intérieur du dos](variante_compacte/compact_dos_interieur.png)

## Discovery : diagnostic de la régression apparente

Le document précédent importait bien les deux cartes du STEP, et non le modèle de secours.
L’import est inchangé dans le dernier commit ; la limitation est surtout dans la source
SolidWorks « Cutter HMI Board », convertie depuis les fichiers de `~/Downloads/STM32H747I-DISCO`.
Le STEP contient deux solides de cartes très simplifiés (323 et 136 faces) et une visserie très
finement facettée. Les nombreuses faces du fichier ne signifient donc pas que l’implantation
électronique est détaillée. Il ne contient pas les couleurs d’origine.

La génération cherche désormais ce STEP **à côté du script**, indépendamment de `RADIO_OUT`.
Son absence ou un import sans les deux cartes provoque une erreur explicite. Le modèle
simplifié n’est plus substitué silencieusement. L’empreinte SHA-256 de la source est enregistrée
dans le document et dans le rapport. La coloration distingue les enveloppes de composants,
les PCB et le verre, sans ajouter de faux composants.

| Interface | Donnée du STEP existant |
|---|---|
| PCB principal MB1248 | 127 × 88 × 1,5748 mm ; dépassement de connecteur de 2,5 mm |
| Carte écran MB1166 | 127 × 59,74 mm ; entretoises de 8 mm |
| Verre | 106,9 × 59,7 mm, relevé utilisateur du 06/12/2026 (106,66 × 59,73 dans le modèle SolidWorks) ; fenêtre de la façade 107,5 × 60,3 mm, soit 0,3 mm de jeu par côté ; dépassement de 3,6 mm du PCB écran |
| Coins du verre / découpe | Rayon de 5 mm, relevé par l’utilisateur le 07/12/2026 sur une feuille de calibres R4 à R8 (4,25 mm dans le modèle SolidWorks ; les 7,79 mm déduits d’une diagonale relevée de 117 mm étaient trop grands) ; découpe circulaire R5,3 pour conserver 0,3 mm de jeu ; dans la CAO, les coins du verre importé sont recoupés à ce rayon |
| Fixations d’écran | Entraxes 116,5 × 37,5 mm, vis du bas à 5 mm au-dessus du bas de l’écran : relevé utilisateur du 06/12/2026 (116,84 × 37,70 et 5,22 dans le modèle SolidWorks) ; écran centré sur les perçages, relevé aussi (dans le modèle le motif est centré sur le PCB, à 0,6 mm de l’axe du verre) ; diamètre/filetage à confirmer sur la carte |
| Bouton B1 | Axe à 21 mm à droite et 26,5 mm sous le perçage bas gauche de l’écran, vu de face : relevé utilisateur du 06/12/2026 (18,85 et 25,27 dans le modèle SolidWorks) |
| Empilement total | 23,7496 mm, du verre à l’arrière des composants modélisés |

Le verre affleure la façade grâce aux cales de 2,0 mm derrière le panneau de 1,6 mm. Le STEP ne
prouve pas que la révision du matériel reçu correspond à cet assemblage. Le dossier CAO
[officiel ST](https://www.st.com/en/evaluation-tools/stm32h747i-disco.html) et la pièce jointe
publiée par le support ST ont été recherchés ; l’archive récupérée contient les cartes Allegro
D02/D03 et des schémas Altium, pas de STEP détaillé directement exploitable. Il reste à relever
la révision MB1248/MB1166 et à obtenir ou reconstruire l’implantation mécanique correspondante.

**Limites restantes :** le modèle du bouton bleu B1 comprend encore l’enveloppe de son capuchon,
alors que le montage prévoit son retrait derrière la façade pleine. Les câbles branchés et leurs rayons de courbure, les accès USB et les dégagements
de maintenance ne sont pas entièrement modélisés. Le PCB DAB a ses dimensions relevées mais
pas encore ses composants ni sa connectique ; les autres modules restent en partie des
enveloppes et la grille n’a pas ses perforations réelles.

Les références communiquées précisent désormais les points suivants :

- Grille sourcing map **B083DJYZRK : seule la partie métallique est montée**. L’anneau plastique
  de l’ensemble annoncé à 95 mm est exclu. **Ouverture de façade Ø71 mm confirmée par l’utilisateur**,
  montage par l’arrière, rebord pris entre le panneau et le joint du HP. La grille et le HP
  sont reculés de l’épaisseur du rebord ; les quatre têtes de vis du HP restent visibles.
  Rebord Ø78, épaisseur 0,8 mm et bombé 2,5 mm sont des **hypothèses à mesurer**, pas des données
  produit. La trame de perforations est illustrative. Vérifier le maintien et le dégagement
  de la suspension à pleine excursion. Le Ø73 du plan Visaton désigne le passage du châssis
  dans un autre montage ; ici le châssis reste entièrement derrière le panneau.
- Pigtail **B0H3TSZ2GF : RG316 de 10 cm**, SMA femelle de cloison vers SMB femelle coudée.
  Les raccords réels et le cheminement doivent encore être relevés.
- Antenne **B0FLPX9166 : SMA mâle, huit sections, 730,3 mm déployée**, lot de deux.
  Le modèle reste une enveloppe repliée supposée de 153 mm ; articulation et diamètre ne sont
  pas confirmés. L’intitulé AM/FM ne démontre pas son adaptation à la réception DAB.
- DAB **B0DMF49Q5D : PCB extrait du boîtier plastique**, **50,5 × 17 mm hors connectique**,
  avec quatre encoches aux entraxes **45,2 × 16 mm**, d’après les mesures utilisateur.
  Elles sont représentées ouvertes vers les grands côtés, avec une largeur **2 mm** confirmée.
  **Sa fixation est retirée du modèle depuis le 6 décembre 2026**, à la demande de l’utilisateur,
  en attendant d’être redéfinie : plus d’adhésif, aucun perçage ni visserie sur le dos. Le PCB nu
  reste dessiné à son emplacement réservé, 1 mm devant le dos, sans support. L’épaisseur PCB
  **1,6 mm** est provisoire. Le boîtier et les anciens perçages pour colliers sont supprimés.
  La hauteur et la position des composants/connecteurs restent à relever : la plaque nue ne
  constitue pas une enveloppe de dégagement complète.

## Implantation et compatibilité électromagnétique

Repère : X = largeur depuis le côté gauche, Y = profondeur depuis le chant avant, Z = hauteur.
La vue intérieure du dos garde le même axe X que la façade.

| Élément | Position nominale X / Z, mm | Raison |
|---|---|---|
| DAB nu | 25–75,5 / 105–122 | Récepteur sensible en haut à gauche, SMA proche ; emplacement réservé, fixation à définir |
| Ampli classe D | 25–60 / 22–67 | En bas près du HP ; 38 mm sous le DAB |
| DC/DC 5 V | 112–139 / pattes 69,75–132,75, corps 78,75–123,75, fils jusqu’à Z63,75 et Z138,75 | Debout à gauche de l’ESP32, au-dessus du bornier 12 V de l’IRM ; 12 V en bas, 5 V en haut |
| IRM-30 | 112–203 / 22–61,5 | Grand axe horizontal en bas, 12 V à gauche et AC à droite |
| C8 / fusible | centres 222 / 34 et 222 / 54 | Arrivée et court trajet secteur à droite, dans la zone basse |
| ESP32 | PCB 150,5–232,5 / 65–133, antenne jusqu’à Z139 | Antenne vers le bois du dessus ; entretoises de 20 mm ; micro-USB à gauche, jacks à droite |
| Évent bass-reflex | perçage Ø35 centré en 88 / 31, tube 71,5–104,5 / 14,5–47,5 | En bas entre l’ampli et l’alimentation, côté basse tension ; seul endroit où le tube entier passe à côté de l’aimant du HP |

Depuis le 6 décembre 2026, à la demande de l’utilisateur, **chaque module est fixé directement
sur le dos et aucun n’en recouvre un autre**. Le contrôle le vérifie sur les emprises projetées
sur le panneau ; les plus proches sont le convertisseur et l’IRM (2,25 mm, au bout des fils 12 V),
puis l’ESP32 et l’IRM (3,5 mm).

- **IRM-30** : semelle contre le Dibond, sans cales ni doublure.
- **Convertisseur 5 V** : debout, 11,5 mm à gauche de l’ESP32, corps 17,25 mm au-dessus de l’IRM.
  Son corps est à 43,7 mm de l’antenne Wi-Fi en 3D.
- **ESP32** : entretoises ramenées de 50 à **20 mm**, plus rien ne passant dessous. Cette hauteur
  est gardée pour brancher une fiche micro-USB au-dessus du convertisseur : les prises sont 8 mm
  plus hautes que son corps de 14 mm, cote à mesurer. La carte n’est plus séparée de l’IRM en
  profondeur : elle est à côté, 3,5 mm au-dessus, ce qui reste à valider en CEM.

Le pigtail de 10 cm et les câbles USB doivent être essayés branchés.

### Fixations des modules : relevés du 6 décembre 2026

Cotes mesurées par l’utilisateur sur les pièces reçues, et ce que le modèle en fait. Les perçages
du dos sont cotés par des expressions de `Params` ; X et Z sont ceux du repère ci-dessus.

| Module | Relevé | Modèle avant le relevé | Dos, mm | Visserie |
|---|---|---|---|---|
| IRM-30 | 4 trous Ø3,5, entraxes 80 × 23 | Mêmes entraxes, trous Ø3,4 | 4 × Ø3,4 en X 117,5 / 197,5 et Z 30,25 / 53,25 | M3 × 8 et écrous, semelle contre le dos |
| Ampli TPA3118 | 4 trous Ø3,1, entraxes 40 × 29 | 39 × 29, trous Ø3,4 | 4 × Ø3,4 en X 28 / 57 et Z 24,5 / 64,5 | M3 dans des entretoises de 6 mm |
| Embase C8 | 2 trous Ø2,5, entraxe 28 | Même entraxe, vis M3, perçages Ø3 | 2 × Ø2,7 en X 208 / 236, Z 34 | M2,5 × 10 et écrous |
| Convertisseur Bauer | 2 encoches de 4 mm, entraxe utilisable de 52,5 à 59 | 2 trous à 48,6 d’entraxe | 2 × Ø3,4 en X 125,5, Z 73,375 / 129,125 (entraxe 55,75) | M3 × 8, rondelles Ø7, écrous |
| Porte-fusible | Canon Ø12,7 à deux plats distants de 11 | Trou rond Ø12,5 | Découpe Ø12,9 à deux plats distants de 11,2, centre X 222 / Z 54 | Écrou du porte-fusible |

- **Ampli** : l’entraxe de 40 mm est porté par la longueur du PCB, verticale ici, et celui de 29 mm
  par sa largeur. Le motif est centré sur le contour 35 × 45 mm, qui n’est pas mesuré : il n’y
  laisse que 0,95 mm de PCB entre un trou et le bord, signe que la carte est sans doute un peu
  plus longue. Une M3 passe sans jeu dans Ø3,1 : ce sont les perçages du dos qui placent les entretoises.
- **Embase C8** : une M3 ne passe pas dans Ø2,5. Une M2,5 y passe juste, à essayer sur la pièce ;
  à défaut, M2. Le contour de la bride et la découpe 20 × 13,5 mm restent à mesurer.
- **Convertisseur** : la plage 52,5–59 mm est comprise comme celle des axes de vis possibles dans
  deux encoches ouvertes au bout des pattes. Les perçages sont au milieu de la plage, ce qui laisse
  ±3,25 mm de rattrapage. La longueur hors tout de 63 mm (59 + 4) est une hypothèse ; le corps
  45 × 27 × 14 mm et l’épaisseur des pattes restent à mesurer. La visserie reste en M3 avec une
  rondelle, car l’encoche fait 4 mm ; passer en M4 demanderait des perçages de 4,3 mm.
- **Porte-fusible** : plats horizontaux, jeu de 0,2 mm sur le diamètre et entre les plats.
  L’écrou (15 mm sur plats), le capuchon Ø15 et la longueur du corps ne sont pas mesurés.
- Dans le DXF, cercles et arcs sont des polylignes inscrites à 0,01 mm de flèche au plus.

### ESP32-Audio-Kit : cotes du relevé MAPA

La carte est une Ai-Thinker ESP32-Audio-Kit V2.2. Ses cotes viennent du projet MAPA,
`MAPA_mechanicals/board/generate.py` : **PCB 82 × 68 × 1,6 mm** et **quatre trous Ø3,2 à 3,5 mm des
bords, entraxes 75 × 61 mm**, mesurés sur une carte le 26 novembre 2026. Les connecteurs sont relevés
sur photo ou sur un boîtier imprimé, à 0,5 mm près ; les micro-USB varient d’environ 1,6 mm selon
le lot et plusieurs hauteurs sont estimées. Le rayon des coins, 1 mm, est estimé.

| Perçage du dos, Ø3,4 | X, mm | Z, mm |
|---|---:|---:|
| Haut gauche | 154,0 | 129,5 |
| Haut droit | 229,0 | 129,5 |
| Bas gauche | 154,0 | 68,5 |
| Bas droit | 229,0 | 68,5 |

Ces positions sont celles du modèle précédent, qui supposait déjà des trous à 3,5 mm des bords :
la mesure les confirme et le calque `dos` du DXF ne change pas. Dans `Params`, les quatre perçages
sont cotés depuis les bords de la carte (`esp_x`, `esp_z`, `esp_d`, `esp_w`, `esp_hole_in`).
Les entretoises Ø5 tiennent dans les pastilles d’appui Ø6 ; les têtes de vis M3 passent à 1,45 mm
du bouton le plus proche.

Vue de l’intérieur, antenne en haut et composants vers la façade : microSD, micro-USB console,
micro-USB alimentation et embase batterie sur le **bord gauche** ; jacks casque et ligne, embases
haut-parleurs sur le **bord droit** ; rangée de boutons en bas.

**Point à résoudre : les jacks sont tournés vers la joue droite et leur bout est à 7,5 mm du bois.**
Une fiche 3,5 mm coudée demande environ 12 mm et une fiche droite avec son départ de câble
environ 35 mm ; ce sont des ordres de grandeur, à mesurer sur les câbles. En l’état, les câbles
audio ne se branchent pas. Le contrôle le signale en avertissement, sans échec. Décaler la carte
vers la gauche par `esp_x` la rapproche du récepteur DAB : le choix reste à faire.

Ces distances sont des **choix d’implantation**, pas des seuils garantissant la CEM. L’ampli classe D,
les deux convertisseurs et les processeurs sont des sources de perturbations. Le DAB et les
entrées audio faible niveau sont sensibles ; l’ESP32 réunit radio, numérique et audio sur une
même carte et n’est donc pas une zone entièrement « propre ».

Acheminer les deux fils HP ensemble, torsadés, directement vers le haut-parleur. Faire passer
l’audio blindé au-dessus de la rangée de puissance, sans suivre le faisceau secteur ni les fils
HP. Le 12 V sort à gauche de l’IRM vers DC/DC et ampli ; distribuer le 5 V en branches séparées.
Garder le pigtail RF dans la zone haute gauche. Éviter les grandes boucles de courant ; les
retours accompagnent leurs alimentations. Ces principes sont notamment décrits par
[Analog Devices pour la réduction des émissions des amplificateurs classe D](https://www.analog.com/en/resources/analog-dialogue/articles/class-d-audio-amplifiers.html).
Les routages complets ne sont pas encore modélisés et doivent être validés en réception DAB,
Wi-Fi actif, écran actif et ampli chargé. Les ouïes du dos sont supprimées depuis le 6 décembre
2026 : la seule ouverture voulue est l’évent, en bas dans la zone basse tension.

La façade et le dos ne sont pas supposés constituer un plan de masse fiable par simple contact
avec des modules : peinture, âme plastique et faibles peaux métalliques rendent cette hypothèse
incorrecte. Une éventuelle liaison CEM au 0 V secondaire est à définir et tester ; elle ne
constitue **jamais une terre de protection**.

## Fusible et arrivée 230 V

**Un deuxième fusible n’est pas automatiquement obligatoire du seul fait d’utiliser l’IRM-30.**
Mean Well documente un fusible interne sur AC/L, de type T2A/L300V pour l’IRM-30, et décrit le
fusible externe comme une protection supplémentaire pouvant être adaptée à l’application :
[FAQ fusibles internes](https://meanwellpowersupplies.com/resources/faq-tag/irm-fuse/) et
[FAQ fusible externe](https://meanwellpowersupplies.com/technical-articles/faq/what-is-mean-wells-suggestion-for-using-an-external-input-fuse/).

Le fusible interne ne protège pas un court-circuit situé **avant** son entrée, entre l’embase et
le module. Le besoin d’une protection supplémentaire se décide donc pour l’appareil complet,
en tenant compte du câblage, des défauts possibles, de la protection amont et des exigences
applicables. Le porte-fusible est conservé dans cette variante, capuchon extérieur, pour garder
cette possibilité. Le calibre externe n’est pas fixé : le [fabricant](https://www.meanwell.com/Upload/PDF/IRM-30/IRM-30-SPEC.PDF)
annonce notamment 0,5 A typique en entrée à 230 V et 45 A typique d’appel ; le courant nominal
seul ne suffit pas à choisir la cartouche, sa courbe ni son pouvoir de coupure.

L’embase C8 ne fournit pas de terre et n’impose pas une polarité phase/neutre déterminée.
Un fusible unipolaire n’est pas un dispositif de sectionnement sûr : débrancher le cordon avant
intervention ou remplacement. Avec les peaux métalliques accessibles du Dibond, il faut une
construction à isolation double/renforcée adaptée, ou revoir l’entrée et les liaisons de terre
pour une construction de classe I. L’isolant du Dibond ou une simple impression PLA ne valide
pas la classe II. La **gaine thermorétractable sur les terminaisons ne remplace pas** l’isolation
par rapport au Dibond, la retenue des fils ni la protection en cas de fil desserré.

**Depuis le 6 décembre 2026, à la demande de l’utilisateur, le modèle ne comporte plus ni capot,
ni doublure, ni cales** : l’IRM-30, le convertisseur, l’embase C8 et le porte-fusible sont fixés
directement sur le Dibond. L’isolation entre les parties secteur et les peaux métalliques du
panneau ne repose donc plus que sur le boîtier des modules, l’isolant des fils et leurs
terminaisons ; les vis traversantes relient la peau intérieure à la peau extérieure, accessible.
La notice générale Mean Well incluant la famille IRM demande un dégagement sous le module et un
film isolant : cette réserve n’est plus dans la CAO, et son applicabilité à la version ST, à
semelle de fixation, doit être confirmée avec le fabricant.
[Notice d’installation](https://www.meanwell.com/Upload/PDF/IRM-01/PCB.pdf).
Les raccords gainés, les bornes AC et les ancrages ne sont pas encore détaillés ; cette variante
ne démontre pas la sécurité de l’appareil. Une vérification par une personne compétente en sécurité électrique
est nécessaire avant câblage définitif et mise sous tension.

La semelle du module reste verticale contre le dos, même si son grand axe est désormais
horizontal. L’orientation et l’échauffement doivent être validés à charge maximale ; tourner le
module dans le plan du panneau ne reproduit pas la pose horizontale de la courbe thermique fabricant.

## Évent bass-reflex

Depuis le 6 décembre 2026, **le coffret entier sert de charge bass-reflex** : les vingt ouïes du
dos sont supprimées et un évent du commerce est monté sur le dos. La chambre séparée d’environ
0,8 L envisagée en novembre est abandonnée : elle demandait des cloisons, contraires au montage
sur la façade et le dos seulement, et un volume aussi petit accorde mal le FRS 8.

### Pièce retenue

Xuniu « 3-5 pouces », 35 × 80 mm, plastique noir, lot de 2 dont un seul est utilisé
([Amazon B07NY1P2GY](https://www.amazon.fr/dp/B07NY1P2GY), ligne E15 de la BOM).

| Cote | Dans `Params` | Origine |
|---|---:|---|
| Perçage du panneau | `port_hole` = 35 mm | Annonce |
| Longueur | `port_len` = 80 mm | Annonce ; supposée hors tout, collerette comprise |
| Collerette, Ø extérieur | `port_flange_d` = 44 mm | Annonce |
| Queue, Ø extérieur | `port_tail_d` = 33 mm | Annonce |
| Épaisseur de la collerette | `port_flange_t` = 2,5 mm | Estimée |
| Ø intérieur | `port_bore` = 30 mm | Estimé : queue moins 1,5 mm de paroi |

L’annonce admet jusqu’à 1 cm d’erreur de mesure et ne donne pas le diamètre intérieur. **Ces
cotes sont à mesurer sur la pièce avant d’usiner le dos.** Le tube est dessiné droit, au diamètre
de la queue ; l’arrondi de l’embouchure est illustratif.

### Implantation

Le tube se monte par l’extérieur : collerette contre la face extérieure du dos, tube à travers
un perçage Ø35 centré en **X 88 / Z 31**, en bas entre l’ampli et l’alimentation, du côté basse
tension. Il entre de 74,5 mm dans le coffret et s’arrête à 37,5 mm de la façade. `port_x` est
coté depuis l’IRM-30 et `port_z` depuis la planche du bas. C’est le seul
endroit du dos où le tube entier passe à côté de l’aimant du haut-parleur sans déplacer un module.

| Voisin | Jeu nominal | Remarque |
|---|---:|---|
| Aimant du HP | 1,3 mm | Sur les 3,3 derniers mm du tube ; le recouper de 5 mm supprime ce recouvrement |
| Planche du bas | 2,5 mm | Bord du perçage à 1,5 mm du bois |
| IRM-30, côté bornier 12 V | 7,5 mm | Fils 12 V à couder dès la sortie du bornier : à essayer |
| Ampli | 11,5 mm | |
| Façade, devant le bout du tube | 37,5 mm | Plus d’un diamètre ; le saladier du HP occupe 2 % de ce volume |

La collerette dépasse de 0,5 mm du chant arrière du bois, le dos étant en retrait de 2 mm.
Garder au moins un diamètre d’évent, environ 3 cm, libre derrière l’appareil.

### Accord attendu

Le contrôle déduit le volume de charge du modèle : 3,244 L bruts, moins les solides présents et
l’air du tube, soit **2,91 L nets**. C’est une estimation : les cartes sont des enveloppes et le
câblage n’est pas modélisé. Calcul de Helmholtz : `Fb = c / 2π × √(S / (Vb × L_eff))`, avec
`L_eff = L + 0,73 D` et `c = 343 m/s`. La correction d’extrémité dépend du voisinage ; voir
[l’explication de l’UNSW](https://phys.unsw.edu.au/jw/Helmholtz.html) et
[la dérivation d’Euphonics](https://euphonics.org/4-2-1-the-helmholtz-resonator/).

| Ø intérieur réel | 27 mm | 28 mm | 29 mm | 30 mm | 31 mm |
|---|---:|---:|---:|---:|---:|
| Accord, tube de 80 mm | 77 Hz | 79 Hz | 82 Hz | **84 Hz** | 87 Hz |

La cible est de 80 à 90 Hz : le tube convient sans recoupe si son diamètre intérieur mesure 28 mm
ou plus. À Ø30, un tube recoupé à 75 mm donne 86 Hz et à 70 mm 89 Hz ; à Ø27, il faut le recouper
à 70 mm pour atteindre 81 Hz.

Réponse du [FRS 8 de 8 Ω](https://www.visaton.de/en/products/drivers/fullrange-systems/frs-8-8-ohm)
(Fs 120 Hz, Qts 1,04, Vas 0,9 L) dans 2,91 L, modèle petit signal idéal, niveaux relatifs au médium :

| Charge | Niveau à 80 Hz | Niveau à 100 Hz | Bosse |
|---|---:|---:|---|
| Clos | −7,7 dB | −3,3 dB | +2,4 dB vers 171 Hz |
| Bass-reflex accordé à 84 Hz | +4,7 dB | +3,6 dB | +5,6 dB vers 145 Hz |

Ce modèle ignore les pertes du tube, les fuites, la pièce et la diffraction : l’écart réel sera
plus faible. Il ne prédit ni le souffle de l’évent ni l’excursion du cône.

### Conditions pour que l’évent fonctionne

- **Étanchéité.** L’air ne doit passer que par le tube. Restent à traiter, hors CAO : la façade et
  le dos dans leurs feuillures, le jeu de 0,3 mm autour du verre, le bouton de façade (joint à vérifier sur la pièce), l’embase
  C8, le porte-fusible et la traversée SMA. Un joint mousse dans les feuillures décale les panneaux
  de son épaisseur comprimée : à décider avant d’usiner le bois.
- **Fixation.** Le Dibond de 3 mm ne serre pas la queue : coller et étancher le tube dans son perçage.
- **Correction dans le firmware.** La bosse vers 145 Hz est à atténuer par égalisation. Sous
  l’accord, le cône n’est plus retenu : prévoir un passe-haut vers 70 Hz sur toutes les sources,
  Bluetooth compris. Réglages à faire sur mesure.
- **Échauffement.** Sans ouïes, l’air ne se renouvelle que par l’évent. La validation thermique à
  charge maximale, déjà demandée pour l’IRM-30, devient indispensable.
- **Sécurité.** Le tube ouvre un passage de 30 mm vers l’intérieur d’un appareil alimenté en 230 V.
  Il débouche du côté basse tension, à plus de 80 mm des bornes secteur modélisées, mais
  l’accessibilité des parties sous tension reste à vérifier avec la protection secteur.

Les calculs reproductibles sont dans [tools/acoustics.py](tools/acoustics.py), qui lit le volume
net dans `validation.json`. Les résultats de la version haute (`event_modelise` et les
comparaisons de novembre pour 0,8 / 1 / 2,5 L) étaient dans son `etude_acoustique.json`, supprimé
le 7 décembre 2026 avec ses autres sorties ; ceux de la version basse sont dans
[variante_compacte/etude_acoustique.json](variante_compacte/etude_acoustique.json).

## Régénération et contrôles

**Ces commandes construisent la version haute**, dont les sorties ont été supprimées. Pour la
version fabriquée, utiliser `variante_compacte/compact.py build | audit | render` (voir
[variante_compacte/README.md](variante_compacte/README.md)).

Depuis la racine du dépôt, sur ce Mac :

```sh
/Applications/FreeCAD.app/Contents/Resources/bin/python mechanical/tools/cad.py build
/Applications/FreeCAD.app/Contents/Resources/bin/python mechanical/tools/cad.py audit
/Applications/FreeCAD.app/Contents/Resources/bin/python mechanical/tools/cad.py render
python3 mechanical/tools/acoustics.py
```

`--out /chemin/de/sortie` conserve la source Discovery dans `mechanical/` et écrit tous les
résultats dans le dossier choisi. FreeCAD/Qt peut nécessiter l’autorisation d’exécution hors du
bac à sable. Le script de rendu ouvre une instance GUI pour sauvegarder les vues et les couleurs.

Les cotes liées aux esquisses se recalculent dans `Params`. **Pour une modification complète de
l’implantation, modifier les paramètres dans le script et régénérer** : les solides importés,
certains perçages et certains détails générés ne se mettent pas tous à jour par un simple Ctrl+R.

Le contrôle porte sur la validité des six corps, l’intégrité de la source Discovery, l’affleurement
du verre, les contours et fixations symétriques des panneaux, les onglets du bois, la
planche qui reçoit chaque vis de panneau, les quatre pieds et leurs vis, le
perçage du bouton de façade, son appui sur le Dibond et l’espace libre derrière lui, la
visserie noire à tête cylindrique et son diamètre unique, des marges
explicites, ainsi que les coins de la découpe, les encoches du PCB DAB, l’absence de fixation et
de perçage pour lui, le contour de l’ESP32 et l’alignement de ses perçages, entretoises et trous.
Il porte aussi sur les fixations relevées : entraxes et diamètres de l’IRM, de l’ampli et de la C8,
perçages du convertisseur dans la plage de ses encoches, découpe à deux plats du porte-fusible,
et passage des vis à travers le dos et chaque module.
Pour l’évent, il vérifie les cotes de l’annonce, le perçage du dos, l’absence d’ouïes, les jeux
avec l’aimant, la planche du bas, l’ampli et l’alimentation, le dégagement des deux embouchures,
puis calcule le volume net et l’accord. `acoustics.py` se lance après `audit`, dont il lit le résultat.
Pour le montage direct, il vérifie l’absence de capot, de doublure et de cales, l’appui de
l’alimentation sur le dos et le non-recouvrement des emprises des modules.
L’état du 6 décembre passe **136 contrôles**, sans collision détectée dans ce périmètre, avec
cinq avertissements : le capuchon du bouton bleu B1 à 0,11 mm du dos de la façade, le dégagement des jacks de l’ESP32, la marge des trous de l’ampli dans son
contour provisoire, le tube de l’évent à 1,3 mm de l’aimant du HP et son diamètre intérieur estimé. Les collisions sont recherchées entre composants de groupes distincts et avec
le boîtier. Les contacts internes d’un même groupe, les vis et certaines traversées sont exclus
ou filtrés ; le seuil de signalement est de 0,5 mm³. Un rapport sans collision ne garantit donc
ni la fabrication, ni l’isolation électrique, ni la CEM. Les connexions et détails absents
restent à compléter avant gel du dossier.
