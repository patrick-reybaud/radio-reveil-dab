# Boîtier du radio-réveil : « Tuner 1975 »

Tube en bois massif assemblé d'onglet (Festool), façade, dos et aménagement intérieur en
Dibond 3 mm usiné à la CNC. Silhouette choisie parmi quatre maquettes : voir
[maquettes/maquette_A_tuner.png](maquettes/maquette_A_tuner.png).

| Fichier | Rôle |
|---|---|
| [radio_reveil_tuner.py](radio_reveil_tuner.py) | Macro FreeCAD qui construit tout le modèle (feuille `Params`, esquisses contraintes, PartDesign) et fait les exports. |
| [radio_lib.py](radio_lib.py) | Fonctions communes : esquisses liées à `Params`, PartDesign, composants (HP, IRM-30, convertisseur, ampli, ESP32), DXF. |
| `radio_reveil_tuner.FCStd` | Document FreeCAD généré (couleurs, carte réelle insérée). |
| `radio_reveil_tuner.step` | Export STEP de l'ensemble. |
| `dibond_tuner.dxf` | Contours et perçages des pièces Dibond pour la CNC (un calque par pièce). |
| `rallonge_bouton.stl` | Rallonge du bouton bleu, à imprimer en 3D. |
| `tuner_*.png` | Vues : face, iso, dos, écorché, aménagement sans le bois. |
| `STM32H747I-DISCO.step` | Modèle de la carte, inséré par la macro. |

Régénérer (depuis ce dossier) :

```sh
/Applications/FreeCAD.app/Contents/Resources/bin/freecadcmd -c "exec(open('radio_reveil_tuner.py').read())"
```

La macro affiche les dimensions, les marges critiques, la fiche de débit du bois et le contrôle de
collisions. Dans FreeCAD, une cote se change dans `Params` puis Ctrl+R.

## Construction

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

Fichier converti : [STM32H747I-DISCO.step](STM32H747I-DISCO.step), solides facettés (maillages des
pièces SolidWorks) sans historique paramétrique ; repère et dimensions conservés. La macro
l'insère dans le conteneur `Disco` sans recalage ; sans ce fichier, des volumes simplifiés le
remplacent.

Le bouton bleu est l'un des deux poussoirs 6 × 6 de la bande libre de la carte (centres à
X = 38,8 et 51,13 mm du centre du PCB, Z = 36 mm, capuchon à 10,06 mm).
