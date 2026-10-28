# Montage hybride FR4 + bois : propositions

Document de réflexion avant la modélisation. Il remplace l'idée du boîtier en tranches de
bambou (`radio_reveil_boitier.py`, conservé) par un caisson dont les quatre faces sont des
circuits imprimés commandés chez JLCPCB et dont les deux flancs sont en bois massif.

![Schéma des propositions](propositions_montage.png)

## Ce que l'on cherche

- Quatre faces (fond, façade inclinée, dessus, dos) en FR4, soudées entre elles par
  l'intérieur, qui portent aussi le décor (masque, sérigraphie, cuivre apparent).
- Deux flancs en bois dont l'usinage reste 2D (contour) ou 2,5D (contour + poches et
  perçages à la CN). Tout le reste vient de la commande JLC.
- Vis apparentes assumées, esthétique synthé analogique (Moog) : panneau noir mat,
  lettrage blanc, flancs bois, écran tactile à fleur.
- La Discovery tenue par les vis de son écran, façade FR4 à fleur du verre.
- Alimentation USB-C à droite, antenne SMA à gauche (dans les flancs).
- Format moins allongé que les 364 mm actuels.

## Principe de montage : trois variantes

### A. Les joues sont des bouchons dans le tube FR4 — recommandé

Les quatre panneaux forment un tube de section trapézoïdale. Chaque joue est une
planche de 15 à 18 mm découpée au contour **intérieur** du tube ; elle se glisse dans
le tube comme un bouchon, affleurante aux bords. Chaque panneau est vissé dans la
tranche de la joue (2 ou 3 vis par côté, apparentes) puis les trois panneaux fixes
sont soudés entre eux par l'intérieur. Le dos n'est que vissé : c'est la trappe.

- Usinage des joues : contour 2D seulement, plus les perçages des embases (USB-C à
  droite, SMA à gauche) et leur lamage intérieur, en 2,5D.
- Les joues servent de gabarit de soudure : on visse les quatre panneaux sur les deux
  joues, l'équerrage est garanti, puis on soude.
- Les vis entrent dans la tranche de la joue avec 15 mm de bois autour : inserts laiton
  M3 (trou Ø 4) et vis M3 noires ou laiton, ou vis à bois 3 × 16.
- Vu de côté : un trapèze de bois cerné d'un filet de 2 mm de FR4. Vu de face : la
  façade court sur toute la largeur, les joues passent dessous.
- Variante A' « oreilles » : la joue déborde du tube vers le bas et l'arrière pour
  former un pied, toujours en 2D.

### B. Joues extérieures avec feuillure

Les joues débordent du tube ; une poche de 2 mm sur leur face intérieure reçoit les
bouts des panneaux. Rendu « cadre bois » plus classique, mais les vis apparentes
disparaissent (fixation par équerres FR4 soudées à l'intérieur, vissées dans la face
interne des joues) et la poche impose une passe de surfaçage précise au contour.

### C. Joues extérieures et tirants

Deux tiges filetées traversent le boîtier d'une joue à l'autre, écrous décoratifs
extérieurs. Les tiges passent dans le volume libre derrière la carte ; avec les
haut-parleurs et l'ampli, le passage devient contraint. Gardée comme idée de secours.

## Fixation de la Discovery

Mesuré sur le modèle 3D : le verre dépasse de 3,6 mm du PCB de l'écran MB1166 ; les
quatre vis de l'écran sont aux entraxes 116,84 × 37,70 mm, de part et d'autre du
verre (106,7 × 59,7 mm) ; têtes Ø 8 et entretoises hexagonales de 8 mm, ce qui
désigne du M4 (à vérifier au pied à coulisse).

- Façade FR4 de 2,0 mm + cadre FR4 de 1,6 mm (même commande, découpé autour de la
  fenêtre) = 3,6 mm : **la façade affleure le verre**. Le cadre sert de rondelle et
  répartit l'appui sur le PCB de l'écran.
- Fenêtre = contour du verre + 0,3 mm. Le masque noir prolonge la bordure noire du
  verre : l'écran paraît plus grand qu'il n'est.
- Vis d'origine remplacées par des vis 4 mm plus longues, têtes apparentes sur la
  façade, deux de chaque côté du verre.
- Derrière la façade il reste 1,1 mm avant le capuchon du bouton bleu : poussoir court
  (Ø 7, longueur 4,5 mm, laiton ou bois) dans un perçage de la façade, guidé en plus
  par le cadre évidé à Ø 8 autour du capuchon. Les autres composants de la face avant
  de la carte s'arrêtent à 5,4 mm du PCB, soit 5,7 mm derrière la façade.
- La carte ne touche plus rien d'autre : une seule cale arrière (tasseau ou entretoise
  vissée dans une joue) suffit contre les vibrations.

## Panneaux FR4 (commande JLC)

- Épaisseur 2,0 mm pour les quatre faces, 1,6 mm pour le cadre et les petites pièces.
- Masque noir mat, sérigraphie blanche, finition ENIG si l'on veut des motifs dorés
  apparents (lettrage ou filets en cuivre nu).
- Face intérieure : bande de cuivre nu de 8 à 10 mm le long des arêtes à souder, et
  plages carrées autour des trous de vis. Soudure au gros fer, cordon continu ou
  points tous les 20 mm.
- Grilles de haut-parleurs : couronnes de trous Ø 3 au pas de 6,5 percées par JLC ;
  le haut-parleur se visse derrière la façade sur ses quatre trous (entraxe 41 mm),
  têtes apparentes.
- Fond : quatre patins vissés ; dos : vis seulement, pas de soudure.
- Les embases restent dans les joues (demande initiale). Les mettre sur le dos FR4
  serait encore plus simple (découpes au contour) ; à trancher.

## Joues bois

- Essence serrée pour la tranche : hêtre, noyer, chêne ou bambou massif ; 15 mm
  suffisent avec des inserts, 18 mm si vis à bois.
- Programme CN : contour (2D), perçage USB-C (oblong 9 × 3,5 + lamage Ø 22 intérieur,
  5 mm de paroi), perçage SMA (Ø 6,5 + lamage), trous d'inserts dans la tranche
  (faisables au perçage manuel avec un gabarit, ou à la CN en 2,5D en posant la joue
  sur chant).

## Formats

| | Haut-parleurs | L × P × H (mm) | Remarques |
|---|---|---|---|
| F1 « radio » | de part et d'autre de l'écran, sur la pente | ≈ 275 × 92 × 100 | 25 % plus court et 20 % plus bas que l'actuel ; joues 15 mm au lieu de 26 ; proportion de pupitre Moog |
| F2 « pupitre » | sous l'écran, sur la pente | ≈ 165 × 124 × 145 | compact en largeur, haut ; l'écran reste à 90 mm de la table |
| F3 « cube » | sur le dessus, tirant vers le haut | ≈ 165 × 130 × 100 | le plus compact ; grille percée dans le dessus, qui devient la face décorée ; poussière et verre d'eau sur la grille |

Toutes partent de la même coupe : pente à 55°, fond et dessus plats, dos vertical,
hauteur réglée par la carte (22 mm de dégagement sous la carte, 8 mm au-dessus).

Recommandation : **F1**, parce que tout (écran, poussoir, grilles, décor) se lit sur
un seul panneau incliné, comme un panneau de synthé, et que le son reste de face.
Si 275 mm reste trop long, F3.

## Décor

- Masque noir mat + lettrage blanc en capitales fines, filets de graduation autour de
  l'écran et des grilles, « RADIO-RÉVEIL DAB+ » en haut de façade.
- Cuivre ENIG apparent : cadre doré autour de la fenêtre, cercle autour du poussoir,
  logo sur le dessus.
- Éventuellement un panneau de dessus plus décoré (motif géométrique percé ou en
  cuivre) puisqu'il est presque vide en F1.
- Vis noires à tête cylindrique six pans creux ou laiton fendu, au choix.

## À trancher avant de modéliser

1. Format : F1, F2 ou F3.
2. Embases dans les joues (comme demandé) ou sur le dos FR4.
3. Diamètre des vis de l'écran (M4 probable) : mesurer une vis.
4. Essence et épaisseur du bois, couleur du masque, finition ENIG ou HASL.
5. Toujours en attente : lequel des deux boutons est le bleu (38,8 ou 51,13 mm du
   centre de la carte) et orientation de la carte (écran en bas ou en haut).

## Étape suivante

Nouvelle macro FreeCAD `radio_reveil_hybride.py` : tube FR4 paramétrique (quatre
panneaux + cadre), joues 2D, Discovery au STEP, haut-parleurs et embases, contrôle de
collisions, et exports : DXF des joues, DXF des contours de panneaux (pour les dessiner
dans KiCad), aperçus.

---

# Version 2 — composants retenus (28 octobre 2026)

Décisions prises après discussion audio et alimentation :

- **Mono**, un seul haut-parleur large bande **Visaton FRS 8 (8 Ω)** : cadre carré 78 mm,
  découpe Ø 73, profondeur 40 mm, aimant Ø 60. Mixage (L+R)/2 dans le firmware.
- **Ampli TPA3118 PBTL mono** (module 45 × 35 mm) sous 12 V : ≈ 8 W propres dans 8 Ω.
  Broche SD/mute pilotée par une GPIO (veille, pas de « ploc »).
- **Secteur 230 V dans la boîte**, deux modules Mean Well isolés : **IRM-30-12ST**
  (12 V / 2,5 A, 87 × 52 × 29,5 mm, bornier) pour l'ampli, **IRM-20-5** (5 V / 4 A,
  52 × 27 × 24 mm, picots) pour la Discovery, injecté sur CN14 (JP6 sur U5V). Pas de
  buck. Ne jamais entrer en 12 V sur VIN : le régulateur linéaire U19 ne tient que
  6–9 V à faible courant (UM2411).
- **Embase C8 bipolaire simple** (type poste de radio) dans la joue droite, **fusible
  5 × 20 T1A interne** dans un porte-fusible à côté. Pas d'interrupteur.
- SMA antenne dans la joue gauche, dongle au sol sous la carte.

![Implantation v2](propositions_montage_v2.png)

## Implantation F1 (recommandée) : ≈ 250 × 100 × 100 mm

Deux baies entre les joues de 15 mm :

| Baie | Largeur | Contenu |
|---|---|---|
| carte (gauche) | 131,5 | Discovery sur la pente ; au sol sous la pente : dongle C100 ; contre le dos, debout : IRM-30-12ST (87 de large) puis IRM-20-5 (24 de large) |
| HP (droite) | 89 | FRS 8 centré à 63 mm du nez le long de la pente ; au sol derrière l'aimant : TPA3118 ; près de la joue droite : C8 et porte-fusible |

Contraintes qui ont fixé ces cotes :

- l'aimant Ø 60 à 40 mm derrière la façade inclinée impose le HP à **s ≥ 63 mm** du
  nez (point bas de l'aimant à 4 mm du fond) et une **profondeur de 100** (dos de
  l'aimant à 12 mm du panneau arrière) ;
- le module IRM-30 ne passe pas derrière l'aimant : il va derrière la carte, **debout**
  contre le dos (29,5 de profondeur, 52 de haut), où la pente de la carte laisse 31 mm ;
- largeur de la baie HP = max(78 + 2 × 5, encombrement C8 + fusible) = 89.

Câblage : secteur confiné à l'arrière droit (C8 → fusible → les deux IRM le long du
dos), 12 V vers l'ampli dans la baie HP, 5 V vers CN14, audio du jack vers l'ampli,
coax SMA → dongle à gauche. Côté gauche RF/numérique, côté droit secteur/audio.

Volume clos restant ≈ 1,1 L : convenable pour le FRS 8 ; un évent sur le dos FR4 reste
possible.

## Formats avec ces composants

| | L × P × H (mm) | Volume | Remarque |
|---|---|---|---|
| F1 « radio » | 250 × 100 × 100 | 2,5 L | écran à gauche, HP à droite ; tout sur la façade |
| F2 « tour » | 165 × 140 × 169 | 3,9 L | HP sous l'écran ; haut |
| F3 « cube » | 165 × 158 × 100 | 2,6 L | HP sur le dessus ; profond, grille exposée |

F2 et F3 ont grandi par rapport à la v1 : le cadre de 78 mm et l'aimant de 60 mm
doivent tenir derrière la pente ou sous le dessus.

## Joues (2D / 2,5D)

- Gauche : contour + perçage SMA Ø 6,5 + lamage intérieur.
- Droite : contour + découpe C8 (≈ 20 × 13 mm + 2 vis), perçage du porte-fusible
  **supprimé** (fusible interne), + trous d'inserts dans la tranche.

## Étape suivante

Macro FreeCAD `radio_reveil_hybride.py` sur le F1 : tube FR4 (4 panneaux 2,0 mm +
cadre 1,6 mm), joues 2D, Discovery STEP, FRS 8, modules IRM, ampli, dongle, C8, SMA,
contrôle de collisions, DXF des joues et des panneaux.
