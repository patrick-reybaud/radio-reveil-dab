# Shield de la Discovery

Projet KiCad 10 de la carte enfichée sur les connecteurs Arduino de la STM32H747I-DISCO du
radio-réveil Tuner 1975. Elle distribue le 12 V et le 5 V, coupe le 12 V de l'ampli, alimente
l'ESP32-Audio-Kit en 3,3 V et porte la nappe de la liaison SPI.

L'étude, les valeurs et le câblage du poste sont dans
[docs/cablage_shield_alimentation.html](../../docs/cablage_shield_alimentation.html).

## Fichiers

| Fichier | Contenu |
|---|---|
| `shield_discovery.kicad_pro`, `.kicad_sch`, `.kicad_pcb` | Le projet : schéma et circuit imprimé routé |
| [doc/schema.pdf](doc/schema.pdf) | Schéma |
| [doc/shield_3d.png](doc/shield_3d.png), `shield_dessus.png`, `shield_dessous.png` | Rendus de la carte |
| [doc/nomenclature.csv](doc/nomenclature.csv) | Composants, avec les critères de choix |
| [doc/gabarit_echelle_1.pdf](doc/gabarit_echelle_1.pdf) | Gabarit à l'échelle 1 : shield, connecteurs, et repères de la Discovery en pointillés. À imprimer à 100 %, sans ajustement à la page ; la règle de 50 mm du bas sert à le contrôler |
| `fab/jlcpcb/` | Fichiers envoyés à JLCPCB : `shield_discovery_gerber.zip` (Gerber et perçages), `bom_jlcpcb.csv` (nomenclature d'assemblage), `cpl_jlcpcb.csv` (placement) |
| [doc/placement_jlcpcb.png](doc/placement_jlcpcb.png) | Aperçu de placement de JLCPCB, relevé le 8 décembre 2026 |
| `tools/` | Scripts qui produisent tout ce qui précède |

## État au 8 décembre 2026

- **Schéma** : 42 composants, 29 réseaux. Contrôle électrique de KiCad : aucune remarque. La
  liste de connexions extraite par KiCad est identique à la table écrite à la main dans
  `tools/gen_sch.py`.
- **Circuit** : 65,7 × 55,2 mm, deux couches. Contrôle des règles de KiCad : aucune violation,
  aucune liaison manquante, aucun écart avec le schéma. **Le routage a été repris à la main dans
  KiCad le 8 décembre 2026** : `shield_discovery.kicad_pcb` fait foi, les scripts ne le
  reproduisent plus (voir « Régénérer »).
- **Fabrication** : la carte est dans le panier de JLCPCB depuis le 8 décembre 2026, avec
  l'assemblage des composants montés en surface (voir « Fabrication chez JLCPCB »). **Rien n'est
  commandé** : les vérifications ci-dessous restent à faire avant de payer.

## À faire avant de commander

1. **Essayer l'Audio Kit alimenté par ses broches 3V3**, sans USB (procédure dans la page d'étude).
   Tout le bloc U1 en dépend.
2. **Présenter le gabarit papier sur la Discovery**, côté connecteurs Arduino, les cercles sur
   les broches. Les positions viennent du modèle 3D (`mechanical/STM32H747I-DISCO.step`) et de la
   figure 5 du manuel UM2411, pas d'une mesure sur la carte : ce sont les repères en pointillés
   qu'il faut comparer à la réalité. À regarder : la prise Ethernet à droite, la prise RCA
   au-dessus de CN6, les cavaliers JP2 et JP5 sous le coin bas gauche. Ces repères sont aussi
   dans la carte KiCad, sur la couche `Cmts.User`.
3. **Acheter les composants traversants**, que JLCPCB ne pose pas ici. Panier RS France préparé
   le 9 décembre 2026 pour trois radios, non commandé. Prix HT relevés ce jour-là sur
   fr.rs-online.com :

   | Repère | Pièce | Code RS | Qté | Prix HT |
   |---|---|---|---|---|
   | J1 à J4 | Bornier Phoenix MKDS 1,5/2-5,08 (1715721), par 5 | 193-0564 | 15 (3 de rechange) | 17,49 € |
   | J5 | Embase HE10 2×7 droite, Würth 61201421621 (corps 8,9 × 25,4 mm, celui de l'empreinte) | 823-6443 | 3 | 3,90 € |
   | Nappe | Fiche HE10 femelle 14 points à sertir, RS PRO | 625-7454 | 7 (1 de rechange) | 17,78 € |
   | Nappe | Câble en nappe 14 conducteurs, pas 1,27 mm, gris, 1 m, Würth WR-CAB 63911415521CAB | 197-3379 | 1 | 3,63 € |
   | J6 | Barrette mâle 10 broches, Samtec TSW-110-07-G-S, par 5 | 180-2051 | 5 | 5,54 € |
   | J7, J8 | Barrette mâle 8 broches, Würth 61300811121, par 5 | 828-1604 | 10 | 4,14 € |
   | J9 | Barrette mâle 6 broches, Würth 61300611121, par 5 | 828-1591 | 5 | 1,81 € |
   | | **Total shield, trois radios** | | | **54,29 €** |

   JLCPCB n'assemble que deux cartes sur cinq (réglage du panier) : pour une troisième radio,
   passer l'assemblage à 3 cartes avant de payer, ou monter à la main les composants CMS d'une
   carte nue.

   RS ne vend pas de nappe HE10 toute faite : trois nappes de 20 cm, une par poste, à sertir soi-même (un
   étau suffit), fil 1 repéré au feutre s'il n'est pas marqué. La barrette Würth de 10 broches
   n'est plus vendue par RS : la Samtec TSW a les mêmes cotes à 0,2 mm près (broche de 5,84 mm
   côté Discovery, 2,54 mm côté soudure, 2,54 mm de plastique). Les barrettes ont donc la hauteur
   du modèle 3D qui a servi au contrôle d'encombrement du boîtier. TP1 à TP5 sont de simples
   pastilles : rien à acheter. Un premier panier DigiKey, du même jour, n'a pas été retenu.
4. **Valider le placement que JLCPCB enverra** après le paiement : la commande est réglée pour
   attendre cette validation. Regarder le sens de C1, C4, C7, des trois diodes, de la LED, de
   Q1, Q2 et U1.

## Choix de conception

**Repère.** Le circuit est vu du dessus, côté composants : c'est la face qui tourne le dos à la
Discovery, et la vue de la figure 5 du manuel UM2411. Rangée CN5/CN6 en haut, CN8/CN9 en bas,
D0 et A5 à droite. Les quatre barrettes mâles sont soudées **sous** la carte.

**Contour.** Gabarit des shields Arduino Uno, avec trois écarts :

- le bord droit s'arrête 1,9 mm après D0 et A5, et recule encore de 3 mm entre les deux rangées,
  à partir de 5,8 mm sous la rangée du haut : la prise Ethernet de la Discovery commence juste à
  droite de D0, 7 mm sous cette rangée, et rien ne dit qu'elle passe sous un shield ;
- le bord bas descend de 1,8 mm pour la sérigraphie des borniers ;
- le bord gauche est celui du gabarit Uno, à 0,3 mm près.

**Borniers.** Quatre borniers à vis identiques, au pas de 5,08 mm (type KF301 ou MKDS 1,5) :
ils prennent des fils jusqu'à 1,5 mm², donc de l'AWG 18. Entrée des fils vers le bas, au-dessus
de la rangée CN8/CN9 : les fils passent par-dessus les soudures des barrettes. Le « + » est
toujours à gauche. De gauche à droite :

| Bornier | Sérigraphie | Rôle |
|---|---|---|
| J3 | `5V IN` | arrivée du 5 V, sortie du convertisseur 12 V → 5 V. À l'écart des trois autres |
| J1 | `12V IN` | arrivée du 12 V de l'alimentation IRM-30 |
| J2 | `12V>5V` | départ du 12 V, non coupé, vers l'entrée du convertisseur 12 V → 5 V |
| J4 | `12V AMP` | 12 V de l'ampli, coupé par Q1 |

**Condensateurs.** Tous montés en surface : électrolytiques aluminium de 6,3 × 7,7 mm pour C1,
C4 et C7. Seuls les connecteurs et les points de test sont traversants.

**Résistances série.** Chacune est debout sous sa broche Arduino, à 0,5 mm d'elle.

**Nappe.** Embase HE10 2×7 droite (J5), près du bord gauche de la carte (son axe est à 8,3 mm du
bord), détrompeur vers l'intérieur. Son brochage est celui de la barrette de l'Audio Kit, relevé
sur la carte : vu de dessus, J5 se lit comme la barrette tournée d'un quart de tour. La broche 1
est le 3V3 du coin de l'Audio Kit, à côté de son trou de fixation ; les broches impaires sont sa
rangée du bord (3V3, 3V3, RX0, TX0, RST, IO0, GND), les paires sa rangée intérieure (GND, IO5,
IO18, IO23, IO19, IO22, IO21). Une première version avait les deux rangées échangées, image
miroir de la barrette qu'aucune nappe ne rattrape : corrigé le 8 décembre 2026 d'après une photo
de la barrette. Les contrôles de KiCad ne voient pas ce genre d'erreur. La sérigraphie donne le nom de chaque broche sur l'Audio Kit (GND, IO5, IO18… 3V3,
RX0, TX0…) sur les deux faces : de part et d'autre de l'embase sur le dessus, et sous le circuit.

**Régulateur U1.** Boîtier SOT-223 au brochage masse / sortie / entrée (LDL1117S33R,
AP2114H-3.3). L'AP7361C-33E, cité dans une première version de l'étude, a un autre brochage et
ne convient pas à cette empreinte.

**Sous la carte.** Aucune broche traversante au-dessus des cavaliers JP2 et JP5 de la Discovery
(zone u −15,5 à −9, v 37 à 46 dans le repère de `tools/gen_pcb.py`).

**Routage.**

- Puissance sur le dessus : 2 mm pour le 12 V, 1,5 mm pour le 5 V, 1 à 2 mm pour le 3,3 V. Le
  12 V de l'ampli garde 2 mm de Q1 à J4 ; la branche qui monte vers C3 et TP2, sans courant de
  charge, est en 1 mm.
- Signaux en 0,3 mm. Un premier tracé venait de `tools/route_pcb.py` (plus court chemin sur une
  grille de 0,2 mm) ; il a été repris à la main dans KiCad le 8 décembre 2026 : pistes
  regroupées en nappes, angles à 45°, MISO, MOSI et RST passés sous la carte.
- Il reste 4 vias sur les signaux (AMP_EN, MISO, MOSI, RST). Des croisements sont inévitables
  sur deux couches, parce que l'ordre des broches de la barrette de l'Audio Kit n'est pas celui
  des broches Arduino : SCK, par exemple, croise forcément MISO et MOSI. Les broches
  traversantes changent de couche sans via.
- Masse par deux plans, reliés par des traversées. Chaque pastille de masse montée en surface
  rejoint une traversée ou une pastille traversante voisine.
- Règles : isolement 0,25 mm (0,3 mm pour la puissance), vias de 0,8 mm percés à 0,4 mm, cuivre
  à 0,5 mm du bord.

L'autorouteur Freerouting n'a pas été utilisé : son téléchargement a été refusé par les règles
d'autorisation de la session qui a produit ce projet.

## Régénérer

**Depuis le 8 décembre 2026, ne plus lancer `build.sh`** : le routage a été repris à la main
dans KiCad et le script l'écraserait. Après une retouche du circuit, refaire seulement les
fichiers de fabrication, puis les renvoyer à JLCPCB :

```
python3 hardware/shield_discovery/tools/fab_jlcpcb.py hardware/shield_discovery
```

Les trois rendus de `doc/` se refont avec les commandes `kicad-cli pcb render` de la fin de
`build.sh`. Ce qui suit décrit la chaîne d'origine, qui repart des scripts :

```
hardware/shield_discovery/tools/build.sh
```

Il faut KiCad 10 dans `/Applications/KiCad` et `python3`. Le script refait le schéma, le
contrôle, le placement, le routage, la nomenclature et les documents, en une minute et demie.
Le tracé des pistes de signal peut changer d'une exécution à l'autre : après une régénération,
les fichiers de `fab/jlcpcb/` sont à renvoyer à JLCPCB.

**Il écrase les trois fichiers du projet** : une retouche faite dans KiCad est perdue. Une fois
le circuit repris à la main, ne plus lancer `build.sh` ; reporter plutôt la modification dans
`gen_sch.py` ou `gen_pcb.py`, ou abandonner les scripts.

| Script | Rôle |
|---|---|
| `gen_sch.py` | Dessine le schéma ; contient la table des connexions attendues |
| `verify_sch.py` | Compare la netlist de KiCad à cette table, lance le contrôle électrique |
| `gen_pcb.py` | Place les empreintes, trace le contour, les pistes de puissance, la sérigraphie |
| `route_pcb.py` | Route les signaux, pose les traversées et les plans de masse |
| `check_pcb.py` | Lance le contrôle des règles de KiCad, avec la parité schéma |
| `bom.py` | Écrit la nomenclature |
| `fab_jlcpcb.py` | Écrit les fichiers de `fab/jlcpcb/` ; contient les numéros de catalogue et les corrections de rotation |

## Fabrication chez JLCPCB

État du panier au 8 décembre 2026, sur `cart.jlcpcb.com` : article `shield_discovery_gerber_Y16`,
la carte au brochage de J5 corrigé et au routage repris à la main (fichiers de 17:22). Les deux
articles déposés plus tôt le même jour ont été supprimés : `_Y14`, au brochage en miroir, et
`_Y15`, d'avant la reprise du routage. Rien n'est payé.

| Réglage | Valeur |
|---|---|
| Circuit | 5 pièces, FR-4 deux couches, 1,6 mm, vert, sérigraphie blanche, étamage sans plomb (LeadFree HASL), vias recouverts, sans numéro de commande sur la carte (Remove Mark) |
| Assemblage | Economic, face du dessus, **2 cartes assemblées sur les 5** |
| Composants posés | Les 28 composants montés en surface, en 19 références, toutes en stock ce jour-là |
| Validation du placement | Demandée (Confirm Parts Placement), sans validation automatique : la production attend l'accord donné sur le site |
| Description douanière | Research\Education\DIY\Entertainment, Development Board |
| Prix | 4,78 € de circuits + 30,63 € d'assemblage = **35,41 €**, hors port et taxes |

Sur les 30,63 € d'assemblage, 17,03 € sont les frais des sept références hors du catalogue
courant de JLCPCB (« Extended ») : C1 et C7, C4, D1, D2, Q1, R5 et U1.

Les numéros de catalogue sont dans `tools/fab_jlcpcb.py` et dans `bom_jlcpcb.csv`. Écarts avec
le schéma, sans effet sur le montage : C2 est un 2,2 µF 50 V X5R (25 V X7R au schéma), C6 un
22 µF 25 V (10 V au schéma).

**Sens des composants.** Contrôlé dans l'aperçu de placement de JLCPCB
([doc/placement_jlcpcb.png](doc/placement_jlcpcb.png)) : diodes, LED, Q1, Q2, U1 et les trois
condensateurs électrolytiques tombent dans le sens de la sérigraphie. Un premier fichier de
placement donnait les électrolytiques à l'envers ; la correction est dans `fab_jlcpcb.py`.

**Pour refaire le panier** : sur `cart.jlcpcb.com/quote`, déposer `shield_discovery_gerber.zip`,
choisir LeadFree HASL, activer PCB Assembly (Economic, Top Side, quantité 2, Confirm Parts
Placement), puis déposer `bom_jlcpcb.csv` et `cpl_jlcpcb.csv`. Stock et classe des références
changent : relire la liste des composants trouvés.

## Montage

- Sur les deux cartes assemblées par JLCPCB, il reste à souder les composants traversants : les
  borniers et l'embase J5 sur le dessus, puis les quatre barrettes en dernier, **par-dessous**,
  la carte posée sur la Discovery hors tension pour les tenir droites. Les trois autres cartes
  sont nues.
- R16, R17 et R18 (liaison série de secours) peuvent rester vides.
- **Première mise sous tension sans la Discovery ni l'Audio Kit** : amener le 12 V sur J1,
  câbler le convertisseur sur J2 et J3, mesurer 5 V sur TP3 et 3,3 V sur TP4. Le 12 V ne doit
  apparaître sur TP2 que si D8 est portée à 3,3 V.
- Repérer la broche 1 de la nappe sur l'Audio Kit, le 3V3 du coin de la carte à côté du trou de
  fixation : sa barrette n'a pas de détrompeur. Vérifier à l'ohmmètre, nappe branchée et hors
  tension, que TP4 rejoint bien la broche 1 de l'Audio Kit (3V3 du coin). Le contact de TP5 avec
  une broche GND ne prouve rien : les deux masses s'échangent quand la fiche est retournée.
- **Plan de montage de la nappe** (sertissage, sens sur les deux cartes, contrôles) :
  [docs/montage_nappe.pdf](../../docs/montage_nappe.pdf), produit par `tools/plan_nappe.py`.
