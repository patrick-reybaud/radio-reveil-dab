# Boîtier du radio-réveil

Trois générations de boîtier cohabitent dans ce dossier :

- **Tuner 1975 (version courante, concept A des [maquettes](maquettes/))** : tube en bois massif
  assemblé d'onglet, façade, dos et tiroir intérieur en Dibond 3 mm usiné à la CNC. Macro
  [radio_reveil_tuner.py](radio_reveil_tuner.py), document `radio_reveil_tuner.FCStd`.
- Hybride FR4 + bois (format F1, coin à 55°) : quatre panneaux en circuit imprimé
  FR4 soudés en tube, deux joues en bois massif découpées en 2D. Macro
  [radio_reveil_hybride.py](radio_reveil_hybride.py), document `radio_reveil_hybride.FCStd`.
  Ses fonctions (esquisses, HP, modules) sont réutilisées par la macro Tuner : garder le fichier.
- Tranches de bambou (première version, conservée) : macro
  [radio_reveil_boitier.py](radio_reveil_boitier.py), document `radio_reveil.FCStd`, voir
  en fin de page.

La genèse des choix est dans [propositions_montage.md](propositions_montage.md) et
[maquettes/](maquettes/) (quatre silhouettes comparées, script `maquettes.py`).

## Tuner 1975 : bois d'onglet + Dibond

≈ 272,5 × 125 × 129 mm (4,4 L). Bois en U (dessus et côtés, 11 mm visibles, arêtes du dessus
arrondies r 8), façade noire verticale qui descend jusqu'en bas, en retrait de 4 mm, vissée par
l'avant avec quatre vis apparentes aux coins ; grille du HP à gauche, écran à droite, poussoir
sous l'écran, bandeau libre en bas pour l'échelle de la bande III ; antenne télescopique et
embase C8 au dos.

![face](tuner_iso_face.png)
![dos](tuner_dos.png)

**Bois (Festool)** :

- dessus : 1 × 272,5 mm (18 × 122), onglets à 45° aux deux bouts (longueur à la pointe) ;
- côtés : 2 × 129 mm (18 × 122), onglet en haut, coupe d'équerre en bas ;
- dessous, caché derrière la façade : 1 × 236,5 mm (12 × 115), entre les côtés, Domino ;
- feuillure avant 7 × 7 mm à l'intérieur des côtés et du dessus : la façade s'y pose et se visse
  dans les épaulements (4 vis à bois Ø 3 × 16 à tête bombée) ;
- arrondi r 8 sur les deux arêtes du dessus, à la défonceuse après collage.

**Dibond 3 mm (CNC)**, contours et perçages dans `dibond_tuner.dxf` (calques facade, dos, base,
cloison, etagere_gauche, etagere_droite) :

- **façade** : jusqu'en bas, fenêtre du verre + 0,3, 4 trous des vis d'écran, perçage Ø 71 de la
  grille emboutie, 4 vis M4 fraisées affleurantes du HP (Ø 4,3 + fraisage Ø 8,6, au bord de la collerette), perçage
  Ø 7,4 de la rallonge du bouton, 4 trous Ø 3,4 aux coins ;
- **dos** : vissé par 8 vis dans les chants du bois, découpe C8, traversée SMA Ø 6,5, ouïes ;
- **intérieur** : plaque de base vissée dans le dessous, cloison verticale (deux passe-fils),
  étagère gauche (dongle) et étagère droite (ESP32), montées par l'arrière ; la façade, avec la
  carte et le HP, se pose par l'avant.

**Visserie modélisée** (objets `Visserie` et `Visserie_facade`) : vis à tête bombée cruciforme
et vis fraisées, écrous hexagonaux — 4 vis de coin de façade, 4 vis d'écran M4 × 12, 4 vis M4 × 16
fraisées + écrous pour le HP, 8 vis du dos, 2 M3 + écrous pour la C8, 4 pour l'IRM-30, 4 pour la
base, 2 pour le convertisseur, 2 pour l'équerre du porte-fusible, 4 M3 + écrous pour l'ESP32.

**Bouton bleu** : capuchon bleu retiré ; une **rallonge imprimée en 3D** (`rallonge_bouton.stl`,
Ø 7, carré femelle 2,5 + 2 × 0,05 sur 3 mm) s'emboîte sur le carré de l'interrupteur, traverse la
façade et dépasse de 1,5 mm. Sa longueur dépend de `stem_h` (hauteur du carré au-dessus du PCB, à
mesurer) ; le jeu `sock_fit` s'ajuste à l'imprimante.

**Écran affleurant** : 3 mm de Dibond + **4 cales de 0,6 mm** (Ø 9) sous les vis d'écran = 3,6 mm,
la hauteur du verre au-dessus du PCB écran.

**Zonage CEM** :

- à gauche de la cloison : HP, ampli au fond, étagère, dongle DAB au-dessus, près de la SMA de
  l'antenne (en haut à gauche du dos) ;
- à droite : C8 (dos) → porte-fusible précâblé sur son équerre → IRM-30 au fond contre le dos,
  convertisseur 12 → 5 V devant l'IRM-30, ESP32 sur l'étagère haute, l'antenne de son module à
  1,5 mm du côté droit en bois (le bois laisse passer le 2,4 GHz) ;
- masse : les peaux alu du Dibond (façade, dos, base, cloison, étagères) sont reliées par des vis à
  rondelles éventail qui mordent la peau intérieure, et ramenées en un seul point au moins de
  l'IRM-30 ; fils secteur courts et torsadés, à 6 mm au moins de la basse tension.

Paramètres à confirmer : collerette de la grille (`grille_od`, `grille_t`, `grille_dome` ; marge
actuelle 6,9 mm sous le bois du dessus), modules (`dcdc_*`, `fuse_*`, `esp_*`, `dongle_*`,
`amp_*`), découpe C8, vis d'écran.

## Hybride FR4 + bois, format F1 (version précédente)

≈ 263,5 × 104 × 108 mm, pente à 55°. Haut-parleur à gauche derrière une grille métal ronde,
écran à droite, carte retournée (boutons en bas), tout sur la façade inclinée. Antenne
télescopique sur la joue gauche, embase secteur dans la joue droite.

![vue de face](hybride_iso_face.png)
![écorché](hybride_ecorche_gui.png)

Principe :

- **Tube FR4** : fond, façade inclinée, dessus et dos en FR4 de 2,0 mm commandés chez JLC
  (masque noir, sérigraphie blanche), soudés entre eux par l'intérieur sur des bandes de
  cuivre nu. Toutes les coupes sont droites : le **dessus coiffe** la façade et le dos (lèvre
  de 1,4 mm au-dessus de la façade), le **fond passe sous** les deux ; la façade est posée sur
  le fond par son coin intérieur et touche le dessous du dessus par son coin extérieur. Le dos
  n'est que vissé et reste glissé entre fond et dessus : c'est la trappe.
- **Joues** : bouchons en bois de 15 mm au contour intérieur du tube, affleurants aux bouts
  des panneaux. Chaque panneau est vissé dans la tranche de sa joue (vis apparentes, Ø 3,2
  dans le FR4, inserts M3 ou vis à bois dans le bois). Usinage : contour 2D + perçage SMA et
  lamage (gauche), découpe C8 et deux trous (droite).
- **Discovery** : tenue par les quatre vis de son écran, à travers la façade et deux
  **barrettes FR4 de 1,6 mm** posées sur le PCB de l'écran ; 2,0 + 1,6 = 3,6 mm = hauteur du
  verre, qui affleure donc la façade. Fenêtre = contour du verre + 0,3 mm. Vis d'origine
  remplacées par des vis 4 mm plus longues (M4 probable, à vérifier).
- **Bouton bleu** : poussoir Ø 7 à travers la façade (perçage Ø 7,4), 1,1 mm entre la façade
  et le capuchon, collerette de 0,8 mm.
- **Audio** : un Visaton FRS 8 (8 Ω) derrière la façade, modélisé d'après le dessin Visaton
  (cadre tôle 78 à coins r 18, lumières 4,5 × 5,5 sur Ø 84, joint mousse, saladier ajouré,
  membrane, aimant Ø 60, profondeur 40). La façade n'a qu'une **ouverture ronde de 73 mm** ;
  par-dessus, une **grille 3"** (sourcing map B083DJYZRK : anneau ABS noir Ø 95 / Ø 71,5, toile
  acier), tenue avec le HP par les mêmes **quatre vis M3** apparentes (trous de la grille sur
  Ø 83, lumières du HP sur Ø 84). La hauteur du boîtier est calculée pour que la grille tienne
  sous le dessus (marge 2,2 mm). Ampli TPA3118 mono au sol à gauche de la baie carte, sous la carte.
- **Secteur** : embase C8 bipolaire dans la joue droite (axe à 42 mm du fond) → **porte-fusible
  précâblé** Gebildet 5 × 20 (T1A), debout sur une **équerre alu** vissée dans la joue droite,
  au-dessus de l'IRM-30, capuchon vers le haut (accessible en ouvrant la trappe) → **IRM-30-12ST**
  (12 V ; fiche Mean Well : 91 × 39,5 × 28,5 avec ses pattes) couché au sol contre le dos, à
  droite de la baie carte, vissé à travers le fond (4 × Ø 3,4). C'est le seul module secteur.
- **5 V** : convertisseur **Bauer 12 → 5 V 3 A** (bloc résine 53 × 27 × 14, sorties fils), collé
  sur l'IRM-30 ; ses fils 5 V vont souder sous la Discovery sur **CN14** (JP6 sur U5V) et sur
  l'ESP32. Ne jamais alimenter la carte en 12 V par VIN (régulateur linéaire U19).
- **Bluetooth / Wi-Fi** : carte **ESP32-Audio-Kit** (≈ 82 × 68, ESP32-A1S + codec ES8388) sur
  quatre entretoises au fond de la baie HP, sous l'aimant (3 mm de marge), l'antenne de son
  module contre la joue gauche : le bois laisse passer la radio, les panneaux FR4 cuivrés non.
- **Antenne DAB** : **traversée SMA femelle-femelle** dans la joue gauche (axe à 50 mm du fond,
  5 mm de bois au droit du lamage, la traversée accepte 6 mm), **antenne télescopique** Vecys
  SMA mâle à l'extérieur (15 cm repliée, 73 cm dépliée, à régler vers 37 cm), câble SMA mâle →
  SMB de 15 cm à l'intérieur vers le **dongle C100**, debout contre la joue gauche au-dessus de
  l'ESP32.

![baie du haut-parleur](hybride_baie_hp.png)
![alimentations](hybride_alim.png)

### Le document `radio_reveil_hybride.FCStd`

| Objet | Contenu |
|---|---|
| `Params` | Toutes les cotes ; les « Valeurs calculées » sont des formules (largeur, profondeur, hauteur, position de la carte, de la fenêtre, du HP, des modules…). |
| `Facade` | `Esq_Facade` → `Plaque_facade`, puis `Fenetre`, `Vis_ecran`, `HP_ouverture` (Ø 73), `HP_vis` (4 × Ø 3,4 sur Ø 83), `Poussoir`, `Vis_joues_facade`. Plan de référence `Plan_pente`. |
| `Fond`, `Dessus`, `Dos` | Un rectangle extrudé de `t_fr4` et les trous des vis vers les joues ; le fond porte en plus `Fix_IRM30` (4 × Ø 3,4) et `Fix_ESP32` (4 × Ø 3,2). |
| `Barrettes` | Les deux barrettes de 1,6 mm sous la façade, percées pour les vis d'écran. |
| `Joue_G`, `Joue_D` | Contour intérieur du tube extrudé de `joue` ; SMA + lamage à gauche, découpe C8 à droite. |
| `Composants` | Carte Disco (STEP), vis d'écran, `HP` (joint, cadre, saladier, plaque de champ, aimant, culasse, membrane, cache-noyau, suspension, bornes), `Grille_HP` et `Vis_HP`, poussoir, `IRM_30_12ST` (semelle, corps, borniers), `DCDC_12_5V`, `Porte_fusible` (corps, écrou, capuchon, fils, équerre), `Ampli_TPA3118`, `ESP32_Audio_Kit`, `Dongle_C100`, C8, `SMA_antenne` (traversée), `Cable_SMB`, `Antenne_telescopique` ; conteneurs placés par expressions. |

Paramètres à confirmer à réception des pièces : `screw_hole` (vis d'écran), `c8_cut_w` /
`c8_cut_h` / `c8_pitch`, `dongle_*`, `amp_*`, `grille_t` et le cercle de 83 mm de la grille,
`dcdc_*`, `fuse_*` (porte-fusible), `esp_*` (carte et trous de l'ESP32-Audio-Kit),
`sma_barrel`. `disco_rot` vaut 180 (écran en haut de la carte) ; `btn_bx` 38,8 (l'autre
bouton est à 51,13). Les cotes du FRS 8 et de l'IRM-30 viennent des fiches constructeur
(dessin Visaton FRS 8 du 06.12.2012 ; Mean Well IRM-30-SPEC).

Exports de la macro en ligne de commande (`freecadcmd -c "exec(open('radio_reveil_hybride.py').read())"`) :

- `radio_reveil_hybride.step` ;
- `gabarits_joues.dxf` : joue gauche (profil, SMA, lamage), joue droite (profil, C8), vues de
  l'extérieur ;
- `panneaux_fr4.dxf` : contour de chaque panneau avec tous ses perçages, dans le repère de sa
  face extérieure (façade, fond, dessus, dos, barrettes) — à importer dans KiCad en Edge.Cuts ;
- `hybride_coupes.png` (coupes HP, écran, poussoir), `hybride_vue_face.png`, `hybride_ecorche.png`.

Vues GUI (`hybride_iso_face/gauche.png`, `hybride_dos.png`, `hybride_ecorche_gui.png`,
`hybride_baie_hp.png`, `hybride_alim.png`) : FreeCAD ouvert sur le document, panneaux et
joues masqués selon la vue.

### Reste à faire

- Mesurer à réception : grille (épaisseur, cercle des trous), Bauer, porte-fusible, ESP32-Audio-Kit
  (trous de fixation, hauteur des prises jack), dongle C100, découpe de la C8, vis d'écran, ampli.
- Équerre du porte-fusible : alu 1,5 mm pliée (plaque 16 de large, trou Ø 12,5, aile de 14 mm
  vissée dans la joue droite).
- Fixation de l'ampli (double face ou 4 trous à relever sur le module).
- Sérigraphie et cuivre apparent des panneaux (projet KiCad à partir de `panneaux_fr4.dxf`) ;
  pas de cuivre devant l'antenne de l'ESP32.
- Firmware : mute de l'ampli par GPIO, mixage mono, liaison UART avec l'ESP32.

## Carte STM32H747I-DISCO

Les cotes viennent du modèle SolidWorks téléchargé (`~/Downloads/STM32H747I-DISCO`, assemblage
« Cutter HMI Board »), lues dans le .SLDASM et les données Parasolid des .SLDPRT :

| Élément | Cote |
|---|---|
| PCB principal MB1248 | 127 × 88 × 1,575 mm, avec un connecteur qui dépasse de 2,5 mm sur un bord |
| Carte écran MB1166 | 127 × 59,74 mm, alignée sur un bord du PCB principal, à 8 mm au-dessus (entretoises de 8 mm) |
| Verre LCD | 106,7 × 59,7 mm, 3,6 mm au-dessus du PCB écran ; zone active 87,16 × 52,72 mm |
| Vis de l'écran | 4, entraxes 116,84 × 37,70 mm, têtes Ø 8 (M4 probable) |
| Épaisseur totale | 23,75 mm, de la face du verre aux composants du dos |

Fichiers convertis : [STM32H747I-DISCO.FCStd](STM32H747I-DISCO.FCStd) et
[STM32H747I-DISCO.step](STM32H747I-DISCO.step). Ce sont des solides facettés (maillages des
pièces SolidWorks), sans historique paramétrique ; repère et dimensions conservés. Les macros
insèrent le STEP dans le conteneur `Disco` sans recalage ; sans ce fichier, des volumes
simplifiés le remplacent.

Le bouton bleu est l'un des deux poussoirs 6 × 6 de la bande libre de la carte (centres à
X = 38,8 et 51,13 mm du centre du PCB, Z = 36 mm, capuchon à 10,06 mm).

## Première version : tranches de bambou

Prisme en tranches de bambou collées, 364 × 112 × 123 mm (14 tranches de 26 mm), USB-C dans
la joue droite, SMA à gauche, poussoir en bois. Document `radio_reveil.FCStd` (corps `Coque`
et `Panneau_arriere`, feuille `Params`), exports `gabarits_tranches.dxf`,
`panneau_arriere.dxf`, `coupes.png`, vues `vue_iso_face.png`, `vue_iso_gauche.png`,
`vue_dos.png`. Abandonnée pour la version hybride (trop longue, flancs trop épais).
