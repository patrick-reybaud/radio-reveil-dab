# Façade et dos en circuit imprimé (JLCPCB)

Version basse du boîtier (129 mm) : deux panneaux de 237,5 × 117 mm en FR4 de 1,6 mm, vernis noir, sérigraphie blanche. Tous les textes des panneaux sont en anglais.

- **Façade** : dessin « sillons et cadran », finition ENIG. Les maquettes des autres propositions ont été supprimées le 15/12/2026 ; elles restent dans l'historique git (commit `2290423`, `mechanical/maquettes/`).
- **Dos** : sobre, sérigraphie seule, sans cuivre.

Tout est produit par `facades_pcb.py` à partir de la CAO (`../variante_compacte/controle_mecanique.json` et `validation.json`). Chaque perçage calculé par le script est recoupé avec celui de la CAO ; le script s'arrête au moindre écart.

## Fichiers

| Fichier | Contenu |
|---|---|
| `jlcpcb/tuner1975_front_panel.zip` | Gerber et perçages de la façade, à déposer tel quel chez JLCPCB |
| `jlcpcb/tuner1975_back_panel.zip` | Gerber et perçages du dos |
| `tuner1975_front_panel.kicad_pcb`, `tuner1975_back_panel.kicad_pcb` | cartes KiCad, pour vérifier ou retoucher |
| `apercu_*_top.png`, `apercu_*_bottom.png` | rendus KiCad des deux faces de chaque panneau |
| `facades_pcb.py` | générateur |
| `logo_electrocrea_polygones.json` | copie des polygones du logo, pour régénérer sans le projet Multiplex |

## Commande JLCPCB

| Réglage | Façade | Dos |
|---|---|---|
| Couches | 2 | 2 |
| Dimensions | 237,5 × 117 mm | 237,5 × 117 mm |
| Épaisseur | 1,6 mm | 1,6 mm |
| Couleur du vernis | noir | noir |
| Sérigraphie | blanche | blanche |
| Finition | ENIG | au choix (aucun cuivre apparent) |
| Cuivre | 1 oz | 1 oz |
| Marquage du numéro de commande | « Remove Mark » | « Remove Mark » |

Les panneaux ne portent plus de repère `JLCJLCJLCJLC` (retiré le 07/12/2026) : sans l'option « Remove Mark », JLCPCB imprimerait son numéro de commande à l'endroit de son choix.

Le dos n'a aucun cuivre : ses deux fichiers de cuivre sont vides, c'est voulu.

## Façade

| Teinte | Couche | Éléments |
|---|---|---|
| Noir uni | cuivre plein sous vernis | bandeau du bas, face intérieure |
| Noir en relief | cuivre gravé sous vernis | 238 arcs concentriques autour du haut-parleur, 0,8 mm de cuivre et 0,8 mm de vide |
| Or | vernis ouvert sur le cuivre, ENIG | couronne du haut-parleur, filet, graduations du cadran, pastille `DAB+` |
| Blanc | sérigraphie | chiffres `5` à `13`, `BAND III · 174 – 240 MHz`, `STANDBY`, `CLOCK RADIO` |

Le cuivre reste à 0,6 mm des bords et des découpes, et à 0,5 mm des perçages.

Le cadran est juste : chaque graduation est un canal DAB de la bande III, de 5A à 13F, à sa fréquence. Les grandes graduations sont les canaux A, sous les chiffres. C'est un décor, sans aiguille.

Découpes et perçages : fenêtre de l'écran 107,5 × 60,3 mm R5,3 ; haut-parleur Ø71 ; bouton Ø11,5 ; 14 perçages Ø3,4.

## Dos

Face extérieure : logo Electro Créa, `DAB+ CLOCK RADIO`, `MODEL TUNER 1975 · V1.0`, données électriques, et trois repères (`AC IN`, `FUSE`, `ANT`).

Face intérieure : contour et nom de chaque module pour le montage, et un cadre `MAINS` autour de la zone secteur.

Découpes et perçages : évent Ø35 ; SMA Ø6,5 ; embase C8 20 × 13,5 mm ; porte-fusible Ø12,9 à deux plats de 11,2 ; 20 perçages Ø3,4 ; 2 perçages Ø2,7.

## À confirmer avant de commander

- **Données électriques.** `100-240 V ~ 50/60 Hz · 35 W MAX` vient de l'alimentation IRM-30-12ST (30 W de sortie, rendement de 86 %). `FUSE T1A L 250 V · 5 x 20 mm` est la valeur retenue au début du projet ; la CAO note encore le calibre « à déterminer ».
- **Version.** `V1.0` et `TUNER 1975` sont des valeurs par défaut, en tête du script.
- **Aucun marquage réglementaire** (CE, double isolation) : rien n'est certifié.
- **Épaisseur.** 1,6 mm, choisie le 07/12/2026 pour le prix : en 2,0 mm, JLCPCB facturait 33,60 $ de plus par panneau (121,80 $ les deux lots de 5, contre 54,60 $). La CAO suit : feuillures de 3,6 mm de profondeur, cales d'écran de 2,0 mm, vis M3 × 5 dans les entretoises du dos. Un panneau de 1,6 mm est environ deux fois plus souple qu'un panneau de 2,0 mm ; la tenue de la façade sous le haut-parleur reste à juger sur pièce.
- **Embase C8 et porte-fusible.** Les coins intérieurs des découpes sortent au rayon de la fraise (0,5 mm dessiné pour la C8) ; les cotes de la C8 restent à mesurer dans la CAO.
- **Chants.** Le FR4 est jaune pâle : noircir les chants des découpes visibles.
- **Rendu des sillons.** Il dépend du vernis de JLCPCB. La maquette conseillait un essai de 100 × 100 mm avant la façade.

## Vérifications

- **Dans le générateur** (15 contrôles, le script s'arrête au premier manqué) : chaque perçage calculé existe dans la CAO ; l'or est partout sur du cuivre plein, à 0,2 mm au moins de son bord ; la sérigraphie est à l'écart de l'or, des découpes, des trous et des têtes de vis ; aucun trait de sérigraphie sous 0,15 mm ni d'or sous 0,25 mm ; cuivre à 0,6 mm des bords et 0,5 mm des trous.
- **Contrôle indépendant** (`verifier.py`) : il relit le contour et le fichier de perçage des archives et les compare aux solides des panneaux du modèle FreeCAD. Les 14 et 22 perçages et les 3 et 4 découpes y sont, à moins de 0,001 mm.
- **KiCad** : contrôle de règles sans violation sur les deux cartes.

```sh
/Applications/FreeCAD.app/Contents/Resources/bin/python mechanical/facades_pcb/verifier.py
```

## Régénérer

```sh
/Applications/FreeCAD.app/Contents/Resources/bin/python mechanical/facades_pcb/facades_pcb.py
```

Il faut `kicad-cli` dans le PATH. Le contrôle de règles de KiCad passe sans violation sur les deux cartes :

```sh
kicad-cli pcb drc --severity-error --severity-warning mechanical/facades_pcb/tuner1975_front_panel.kicad_pcb
```
