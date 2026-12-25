# Mise à jour : radio 0.13.0 et module 0.12.0

25 décembre 2026. Deux choses : les touches de présélection gardent aussi des radios en ligne, et
l'écran d'une radio en ligne devient celui du DAB+ ; la connexion à une enceinte Bluetooth pendant
qu'un téléphone est relié est corrigée et, si elle échoue encore, le poste dit pourquoi.

**Cela n'a pas tourné sur une carte.** Aucune carte n'était branchée : ce qui a été essayé, sur le
Mac, est au § « Essais ». Ce qu'il reste à constater sur le poste est au § « Vérifier ensuite ».

## Présélections : DAB+ ou en ligne

**Une touche garde une station, quelle qu'elle soit.** Pendant l'écoute d'une radio en ligne, un
appui long sur une touche 1 à 6 la mémorise, comme pour une station DAB+ ; un appui court la rejoue.
Une touche qui garde une radio en ligne porte un petit signe Wi-Fi à côté de son numéro : il lui
faut le réseau.

- Une station n'occupe qu'une touche : mémorisée ailleurs, elle quitte la première.
- Mémoriser une station DAB+ sur une touche qui gardait une radio en ligne la remplace, et
  l'inverse.
- Les touches ne dépendent pas des favorites : retirer une radio de ses favorites ne vide pas sa
  touche. Les réveils, eux, jouent toujours une favorite.
- Dans les listes des radios en ligne (favorites, recherche, populaires), un **appui long sur une
  ligne** ouvre le choix de la touche, comme dans la liste des stations DAB+. La ligne dit ensuite
  « touche 3 ».
- Réglages → Stations → « Effacer les présélections » efface les deux sortes.
- Le nom d'une radio en ligne peut être long : il est écrit plus petit, sur deux lignes, et coupé
  par « … » s'il le faut.

Les radios en ligne des touches sont gardées par la radio, dans un bloc à part (clé 6 de sa mémoire
permanente). Une version antérieure, remise par un retour en arrière, ne le lit pas : ces touches
lui paraissent libres, et le bloc reste pour le jour où la 0.13.0 revient.

## L'écran d'une radio en ligne est celui du DAB+

Mêmes lignes aux mêmes places :

| | DAB+ | En ligne |
|---|---|---|
| en grand | nom de la station | nom de la station |
| dessous, en petit | multiplex · canal · genre · format | Radio en ligne · pays · format · débit |
| puis | artiste et titre (DL Plus), ou le texte défilant | artiste et titre quand le flux donne « Artiste - Titre », sinon son texte |
| en attendant le son | « Accord… » | « Connexion… » |
| ligne du différé | « • EN DIRECT » ou le retard, −10 s, pause, +10 s | les mêmes, aux mêmes places |
| au bout de la ligne | « DIRECT » en retard ; sinon « Replay » si la station a un catalogue | « DIRECT » en retard ; sinon « Favori » |
| rangée du bas | présélections 1 à 6 | présélections 1 à 6 |
| image | diaporama de la station | signe Wi-Fi (un flux n'a pas d'image) |
| barres de réception | niveau du DAB+ | pleines quand le flux arrive, vides pendant la connexion |

Ce qui disparaît de l'écran d'une radio en ligne : la rangée « −10 s, pause, +10 s, Radios, Revenir
au DAB+ » qui prenait la place des présélections.

- **Revenir au DAB+** : en choisissant une station DAB+, par sa touche ou par la liste « Stations ».
  Si c'est la station restée accordée dessous, elle s'entend aussitôt, sans nouvel accord.
- **Changer de radio en ligne** : par sa touche, ou par Stations → « En ligne ».
- **Joystick** : gauche et droite passent d'une touche occupée à l'autre, DAB+ ou en ligne, comme
  en DAB+ (ils reculaient et avançaient de dix secondes) ; l'appui met en pause. Sans module, les
  touches en ligne sont sautées.
- **Effets** : la touche reste à sa place mais grisée. Les effets travaillent sur la bande du DAB+ ;
  ils ne portent pas sur une radio en ligne.

L'écoute d'une émission en replay et celle du téléphone gardent leurs écrans.

## Bluetooth : une enceinte pendant qu'un téléphone est relié

Le défaut signalé : téléphone relié au poste, la connexion à une enceinte n'aboutit pas.

**Ce cas n'avait jamais été essayé avec le module définitif** ([`BLUETOOTH_ESP32.md`](BLUETOOTH_ESP32.md),
§12 : « non vérifié à ce jour »). Sans carte sous la main, la panne n'a pas été reproduite sur le
poste. Elle a été cherchée sur un banc, `tests/btduo` : le vrai `bt.c` du module et les vraies
couches A2DP et AVDTP de BTstack, face à un téléphone et à des enceintes simulés. Le banc ne dit
rien de la radio elle-même (appel, portée, Wi-Fi allumé en même temps).

Le cas le plus simple passait déjà : téléphone en lecture, puis enceinte qui se laisse configurer
sans rien demander. Quatre défauts apparaissent dès que l'enceinte fait autre chose, et tous
laissent une connexion qui « n'aboutit pas » :

1. **La pile confondait les deux appareils.** Le poste a deux points de flux : un récepteur, que
   prend le téléphone, et une source, pour l'enceinte. Une enceinte qui interroge tous les points du
   poste en arrivant (la PatSound le fait, §12) pose une question sur le récepteur : BTstack
   envoyait la réponse au téléphone. L'enceinte attendait, puis raccrochait. Si elle essayait de
   configurer ce récepteur, le son du téléphone était coupé. Une garde, `esp32/main/avdtp_garde.c`,
   est posée devant ces deux fonctions de BTstack (détournées à l'édition de liens ; BTstack n'est
   pas modifiée) : la réponse part au demandeur, et ce qui vise le point d'un autre est refusé sans
   y toucher.
2. **Le module redémarrait** (assertion de BTstack, `a2dp.c` ligne 346) quand l'enceinte annonçait
   son récepteur déjà pris, ce que fait une enceinte à deux liaisons déjà reliée au téléphone. En
   cause, une découverte remise à plus tard à l'arrivée du téléphone et jamais effacée. Elle l'est
   maintenant, dès qu'un appareil est configuré.
3. **Une enceinte qui rappelle le poste d'elle-même** (gardée, puis rallumée) se disait reliée et ne
   recevait jamais de son, sans fin : le module la rappelait 50 ms plus tard, la pile refusait,
   ouvrait le flux de son côté, et son annonce était ignorée. Sa liaison est maintenant adoptée
   telle quelle. Ce défaut ne dépend pas du téléphone, mais c'est le seul chemin qui reste quand il
   joue : le module ne rappelle alors pas l'enceinte lui-même, pour ne pas hacher le son.
4. **Un refus de l'enceinte passait inaperçu** : 25 s d'attente par essai, et rien d'annoncé. Il
   est vu tout de suite, et dit.

**Ce que montre le poste en panne** (réponse de l'utilisateur, 25 décembre) : « Connexion à X… »
qui dure, sans « injoignable » ni « occupée ». Sur le banc, le module 0.11.0 donne cet écran dans
deux cas : le défaut 1 (l'enceinte se relie, raccroche trois secondes plus tard faute de réponse,
est rappelée, et ainsi de suite : « Connexion à X… » revient sans cesse) et le défaut 4 (elle
refuse la configuration : 87 secondes de « Connexion à X… » avant « injoignable »). Une enceinte
simplement occupée ou éteinte aurait donné « occupée » ou « injoignable » en moins de trente
secondes, et un redémarrage du module aurait fait perdre le téléphone.

Deux mesures en plus, sans preuve qu'elles soient en cause :

- **Rôles.** Avec deux liaisons audio, le poste gagne à être le maître des deux. S'il est resté
  l'esclave du téléphone, il lui redemande ce rôle une fois, attend une seconde, puis appelle
  l'enceinte sans lui laisser le prendre. Sans téléphone, rien ne change. Jamais essayé sur le
  poste ; tout tient dans un bloc de `spk_connect()`, à retirer si cela gêne.
- **« Réessayer ».** Réglages → Bluetooth : une enceinte gardée mais absente a maintenant deux
  touches, « Réessayer » et « Déconnecter ». Téléphone en lecture, le module ne la rappelait jamais
  de lui-même : il fallait l'oublier puis l'appairer de nouveau.

**Le poste dit pourquoi.** Si la connexion échoue encore, la notification le dit (« ne répond
pas », « est occupée par un autre appareil », « refuse l'appairage »…), et l'onglet Bluetooth garde
la phrase, un conseil et le numéro de la cause :

| Cause | Ce qui s'est passé |
|---|---|
| `04` | pas de réponse à l'appel : éteinte, hors de portée, ou tenue par un autre appareil |
| `67`, `39` | elle sert déjà un autre appareil (souvent le téléphone) |
| `05`, `06`, `18`, `63`, `66` | appairage refusé |
| `A3` | reliée, mais elle refuse la configuration du poste (`A0` + numéro de la demande refusée) |
| `F1` | reliée, mais le flux ne s'est pas ouvert en 25 s |
| `82` | pas de service audio chez elle |

Ce numéro est ce qu'il faut rapporter si la panne persiste. Côté protocole : `SPK FAIL <cause en
hexadécimal>` (« SPK FAIL BUSY » inchangé) ; une radio plus ancienne lit toujours « injoignable »,
et la radio 0.13.0 face à un module plus ancien aussi. `STAT` gagne `g=`, le nombre de demandes
qu'un appareil a adressées au point de flux de l'autre.

**Ce qui n'est pas tranché.** L'enceinte reliée au téléphone en même temps qu'au poste : la plupart
refusent alors le poste (causes `67`, `39` ou `04`), et il faut la déconnecter du téléphone. La
cohabitation avec le Wi-Fi, quand une radio en ligne reste ouverte sous le son du téléphone : rien
trouvé à corriger, rien de modifié.

## Essais

Tout sur le Mac ; aucune carte n'était branchée.

- `make -C tests/btduo` : 21 scénarios, 0 échec, et 12 contrôles côté radio. Le même banc sur le
  module 0.11.0 (`make -C tests/btduo avant`) : 15 scénarios en échec, dont le redémarrage du module
  (« prise »), la réponse égarée (« curieuse »), le son du téléphone coupé (« jumelle-directe ») et
  l'enceinte revenue d'elle-même qui reste muette (« revient »).
- `test_app` du simulateur : les présélections des deux sortes (mémoriser, remplacer, une station
  par touche, jouer, joystick, module absent, touche restée avec les deux après une coupure de
  courant), et le retour au DAB+ sans nouvel accord. Les quatre suites du simulateur passent, dont
  les touchers (`ctest`).
- `make -C tests/replay` : tout passe (lecteur, annuaire, favorites).
- `tests/modem`, `tests/btspk`, `tests/btveille`, `tests/btmaj`, `tests/veille`, `tests/majauto` :
  tout passe.
- Les deux micrologiciels compilent.
- Les écrans, dans le simulateur : `SIM_REPLAY=web SIM_WEB_PRESETS=1` (radio en ligne et touches),
  `SIM_BT=echec SIM_BT_CAUSE=04` (onglet Bluetooth après un échec).

## Vérifier ensuite, sur le poste

- [ ] Réglages → Infos : radio 0.13.0, module 0.12.0 ;
- [ ] radio en ligne en écoute : appui long sur une touche, puis une station DAB+, puis retour par
      la touche ; éteindre et rallumer : la touche est toujours là ;
- [ ] −10 s, pause, +10 s et DIRECT sur une radio en ligne, aux mêmes places qu'en DAB+ ;
- [ ] joystick gauche et droite entre touches DAB+ et en ligne ;
- [ ] téléphone relié et en lecture, puis Réglages → Bluetooth → « Rechercher une enceinte » :
      l'enceinte se relie-t-elle, le son du téléphone y part-il, le téléphone reste-t-il relié ;
- [ ] si elle ne se relie pas : la phrase et la « cause XX » de l'onglet Bluetooth ;
- [ ] enceinte gardée, éteinte puis rallumée pendant que le téléphone joue : « Réessayer » ;
- [ ] enceinte seule, sans téléphone : toujours comme avant ;
- [ ] le son du téléphone pendant l'appel de l'enceinte (hachures ?), et après, avec les deux reliés.

Console : `bt send STAT` (le `g=` dit si l'enceinte a interrogé le récepteur du téléphone).
