# Boîtier du radio-réveil

Deux générations de boîtier cohabitent dans ce dossier :

- **Hybride FR4 + bois (version courante, format F1)** : quatre panneaux en circuit imprimé
  FR4 soudés en tube, deux joues en bois massif découpées en 2D. Macro
  [radio_reveil_hybride.py](radio_reveil_hybride.py), document `radio_reveil_hybride.FCStd`.
- Tranches de bambou (première version, conservée) : macro
  [radio_reveil_boitier.py](radio_reveil_boitier.py), document `radio_reveil.FCStd`, voir
  en fin de page.

La genèse des choix est dans [propositions_montage.md](propositions_montage.md).

## Hybride FR4 + bois, format F1

≈ 263,5 × 107 × 105 mm, pente à 55°. Haut-parleur à gauche, écran à droite, carte retournée
(boutons en bas), tout sur la façade inclinée.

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
  membrane, aimant Ø 60, profondeur 40). Grille de trous Ø 3 percée par JLC dans un cercle de
  73 mm, quatre vis M4 apparentes. Ampli TPA3118 mono au sol à gauche de la baie carte, sous
  la carte.
- **Secteur** : embase C8 bipolaire dans la joue droite (axe à 42 mm du fond). **IRM-30-12ST**
  (12 V, ampli ; fiche Mean Well : 91 × 39,5 × 28,5 avec ses pattes) couché au sol contre le
  dos, à droite de la baie carte, vissé à travers le fond (4 × Ø 3,4). **Carte d'alim** (FR4
  1,6 mm, 82 × 34 sur quatre entretoises de 4 mm, vissée à travers le fond) au sol derrière
  l'aimant du HP : bornier 230 V d'entrée, bornier 230 V vers l'IRM-30, **IRM-20-5** à picots
  (52,4 × 27,2 × 24), bornier 5 V vers CN14 (JP6 sur U5V). Le **fusible** (T1A, 5 × 20) est
  volant, dans un porte-fusible en ligne sur le câble entre la C8 et la carte d'alim ; il n'est
  pas modélisé. Ne jamais alimenter la carte en 12 V par VIN (régulateur linéaire U19).
- **Antenne** : SMA dans la joue gauche (axe à 50 mm du fond, au-dessus de la carte d'alim),
  dongle C100 au sol sous le HP.

![haut-parleur](hybride_hp.png)
![alimentations](hybride_alim.png)

### Le document `radio_reveil_hybride.FCStd`

| Objet | Contenu |
|---|---|
| `Params` | Toutes les cotes ; les « Valeurs calculées » sont des formules (largeur, profondeur, hauteur, position de la carte, de la fenêtre, du HP, des modules…). |
| `Facade` | `Esq_Facade` → `Plaque_facade`, puis `Fenetre`, `Vis_ecran`, grille (`HP_trous*` + `HP_couronne*`), `HP_vis`, `Poussoir`, `Vis_joues_facade`. Plan de référence `Plan_pente`. |
| `Fond`, `Dessus`, `Dos` | Un rectangle extrudé de `t_fr4` et les trous des vis vers les joues ; le fond porte en plus `Fix_IRM30` (4 × Ø 3,4) et `Fix_carte_alim` (4 × Ø 3,2). |
| `Barrettes` | Les deux barrettes de 1,6 mm sous la façade, percées pour les vis d'écran. |
| `Joue_G`, `Joue_D` | Contour intérieur du tube extrudé de `joue` ; SMA + lamage à gauche, découpe C8 à droite. |
| `Composants` | Carte Disco (STEP), vis d'écran, `HP` (joint, cadre, saladier, plaque de champ, aimant, culasse, membrane, cache-noyau, suspension, bornes), poussoir, `IRM_30_12ST` (semelle, corps, borniers), `Carte_alim` (entretoises, PCB, borniers, IRM-20 et ses picots), `Ampli_TPA3118`, dongle, C8, SMA ; conteneurs placés par expressions. |

Paramètres à confirmer à réception des pièces : `screw_hole` (vis d'écran), `c8_cut_w` /
`c8_cut_h` / `c8_pitch`, `dongle_*`, `amp_*`. `disco_rot` vaut 180 (écran en haut de la carte) ;
`btn_bx` 38,8 (l'autre bouton est à 51,13). Les cotes du FRS 8 et des deux Mean Well viennent
des fiches constructeur (dessin Visaton FRS 8 du 06.12.2012 ; Mean Well IRM-30-SPEC et
IRM-20-SPEC).

Exports de la macro en ligne de commande (`freecadcmd -c "exec(open('radio_reveil_hybride.py').read())"`) :

- `radio_reveil_hybride.step` ;
- `gabarits_joues.dxf` : joue gauche (profil, SMA, lamage), joue droite (profil, C8), vues de
  l'extérieur ;
- `panneaux_fr4.dxf` : contour de chaque panneau avec tous ses perçages, dans le repère de sa
  face extérieure (façade, fond, dessus, dos, barrettes) — à importer dans KiCad en Edge.Cuts ;
- `hybride_coupes.png` (coupes HP, écran, poussoir), `hybride_vue_face.png`, `hybride_ecorche.png`.

Vues GUI (`hybride_iso_face/gauche.png`, `hybride_dos.png`, `hybride_ecorche_gui.png`,
`hybride_hp.png`, `hybride_alim.png`) : FreeCAD ouvert sur le document, façade / dessus / dos /
joue droite masqués pour l'écorché.

### Reste à faire

- Dessiner la carte d'alim dans KiCad (82 × 34, trous aux coins à 4 mm ; empreintes IRM-20,
  borniers pas 3,5).
- Fixation de l'ampli (double face ou 4 trous à relever sur le module).
- Sérigraphie et cuivre apparent des panneaux (projet KiCad à partir de `panneaux_fr4.dxf`).
- Mesurer le dongle C100, la découpe de la C8, le diamètre des vis d'écran, le module ampli.
- Mute de l'ampli par GPIO et mixage mono dans le firmware.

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
