# Mise à jour : radio 0.10.0

24 décembre 2026. Le volume se règle à la molette, l'ampli se coupe à bas volume, le son des touches
suit le volume, et les sauts font 10 s en replay comme en direct. L'écran ne se redessine plus sans
raison. Le module ne change pas.

| Fichier | Carte | Version |
|---|---|---|
| `outputs/maj-0.10.0/radio_reveil.bin` | radio (STM32) | 0.10.0 |
| `outputs/maj-0.10.0/bt_modem.bin` | module (ESP32) | 0.8.0, le même fichier que dans `maj-0.9.0` |

Une fois publiée sur GitHub, la radio la trouve seule (Réglages → Infos → Mises à jour) : seul le
fichier de la radio est installé, le module a déjà le sien. Par la page web, envoyer seulement
`radio_reveil.bin`.

**Cela n'a pas tourné sur une carte.** Essayé sur Mac : la vraie interface dans le simulateur, sous
61 cas (`sim/tests/test_touch.py`, dont 18 pour la molette et le réglage du seuil, et 9 d'écran au
repos), la logique du volume et de l'ampli (`sim/build/test_app`), et la comparaison des textes
coupés (`sim/build/test_label`). Une relecture indépendante a suivi ; ses remarques sont corrigées,
sauf deux limites notées plus bas. Le niveau du son des touches et le comportement de l'ampli ne
s'entendent que sur le poste : voir « Vérifier ensuite ».

## Ce qui change

### Le volume : une molette

Le curseur en haut à droite est remplacé par une molette. On pose le doigt **n'importe où dans la
zone** (du haut-parleur dessiné jusqu'au bord droit, sur toute la hauteur du bandeau) et on glisse :
vers la droite le son monte, vers la gauche il baisse. Le volume part toujours de là où il était ;
rien ne saute plus à l'endroit touché. Le doigt peut sortir de la zone en glissant, la molette le
suit. Un toucher sans glisser ne change rien, même si le doigt tremble un peu (moins de 0,6 mm) :
il montre seulement le niveau.

Trois dixièmes de millimètre de course font un pas : toute la plage tient dans un geste de 3 cm.

### Ce que l'écran montre

Le doigt cache la molette. Pendant qu'on la tourne, et une seconde et demie après, **le niveau
s'affiche en grand à la place de l'heure**, du côté que la main ne couvre pas : le chiffre, une barre,
et deux butées.

- **En haut de la plage** : la barre est pleine, la butée de droite s'allume, « Maximum ».
- **En bas** : « Ampli coupé », en rouge, haut-parleur barré (« Silence » si la coupure de l'ampli est
  désactivée).
- **Quand on pousse contre une butée**, la molette ne tourne plus sous le doigt : elle cède de
  quelques points et revient, et la butée passe au rouge tant qu'on insiste, sur la barre comme au
  bord de la molette. Le geste inverse répond aussitôt.
- Un repère sur la barre marque le seuil où l'ampli se coupe, s'il est réglé plus haut que 1. Au
  dernier volume audible, l'écran prévient : « Plus bas, l'ampli se coupe ».

Au repos, la zone de la molette garde le haut-parleur (barré et rouge quand l'ampli est coupé) et un
filet de niveau sous la molette. Le joystick (haut, bas) affiche le même niveau. Une notification
présente à ce moment-là laisse la place au niveau, puis revient.

### L'ampli se coupe à bas volume

Réglages → Son → **« Ampli coupé sous le volume »**, avec − et + : `jamais`, puis de 1 à 30.

En dessous du seuil, il n'y a plus de volume : on est soit au seuil, soit à zéro, **ampli éteint**
(son 12 V est coupé, donc plus de souffle). C'est le potentiomètre à interrupteur des anciens postes :

- passer du dernier volume audible à « ampli coupé », et en revenir, demande **plus de course** que
  les autres pas (1,5 mm au lieu de 0,3) : on ne coupe pas par mégarde, et on sent le cran ;
- le son se tait tout de suite ; le 12 V est coupé trois secondes après, pour qu'un aller-retour
  autour du seuil ne fasse pas claquer l'ampli ; il revient en trois dixièmes de seconde ;
- au joystick, qui avance par pas de cinq, on s'arrête aussi au seuil : c'est le pas suivant qui coupe.

Dans les réglages, monter le seuil au-dessus du volume en cours coupe le son ; le redescendre le rend
tel qu'il était. Le seuil ne dépasse jamais le « volume maximal ».

D'origine, le seuil est à **1 : l'ampli n'est coupé qu'au volume zéro**. Un poste mis à jour se
trouve donc ainsi, alors qu'avant l'ampli restait alimenté à zéro. `jamais` rend l'ancien
comportement.

L'ampli se rallume tout seul, quel que soit le volume d'écoute, pour **un réveil, le minuteur qui
sonne et l'essai d'une sonnerie** : ils ont leur propre volume. Et le volume d'un réveil qui sonne
ne suit plus celui de l'écoute : un doigt resté sur le réglage du volume au moment où il se
déclenche ne peut plus le faire taire (ce cas, rare, existait avec l'ancien curseur).

### Le son des touches suit le volume

Le « tic » avait un niveau fixe : fort à bas volume, couvert par la radio quand elle jouait fort. Il
suit maintenant le volume d'écoute, avec la même courbe, et garde donc la même place par rapport à la
radio. Vers le volume 60, il est comme avant ; à 30, il est 15 dB plus doux ; à 90, 15 dB plus fort.
Au volume zéro, les touches sont muettes.

### Dix secondes partout

En replay, les touches reculaient et avançaient de 30 s, contre 10 s en direct. Elles font maintenant
**10 s** dans les deux cas, avec le même dessin, et le joystick aussi. Pour aller loin dans une
émission, le curseur de position.

### La liste des épisodes dit ce qui manque

Sous les épisodes d'une émission, une ligne donne le compte : « Radio France ne propose à la
réécoute que 1 des 20 diffusions parcourues ». La touche « Épisodes plus anciens » reste dessous.

### L'écran ne se redessine plus sans raison

Trouvé par la relecture, et plus ancien que cette version : l'écran principal et l'horloge de veille
étaient redessinés en entier **vingt fois par seconde**, même quand rien n'y changeait. Sur la carte,
chaque redessin envoie une image complète à la dalle. Deux causes :

- un texte trop long pour sa place, que l'écran coupe par « … » (un titre de chanson, le plus
  souvent), était récrit à chaque tour, parce que la comparaison se faisait avec le texte déjà coupé ;
- des couleurs et des éléments cachés ou montrés étaient reposés à chaque tour : barres de
  réception, présélections, icône Bluetooth dès qu'un appareil était relié, point ambre d'une
  nouvelle version, minuteur en marche.

Mesuré dans le simulateur sur trois secondes : **57 redessins avant, 0 ou 1 maintenant** sur l'écran
principal, en direct, avec une enceinte Bluetooth ou une version annoncée ; 56 avant et 0 maintenant
sur l'horloge de veille ; un par seconde quand le minuteur tourne ou qu'on écoute un replay. Les
onglets Bluetooth et Wi-Fi des réglages sont corrigés de même ; l'onglet Infos se redessine encore,
ses compteurs changent sans cesse.

C'est à rapprocher du constat du 19 décembre sur le bruit de fond (« chaque tac est un redessin ») :
radio allumée, l'écran ne devrait plus en produire que lorsque quelque chose change.

## Pourquoi un seul épisode d'*Affaires sensibles*

Ce n'est pas une panne. Le poste demande les diffusions à l'Open API de Radio France, vingt à la
fois, et ne peut lire que celles pour lesquelles l'API donne un fichier MP3. Mesuré le 24 décembre :
sur les 100 dernières diffusions d'*Affaires sensibles* (deux mois), **2** ont un MP3, dont une seule
dans les vingt premières. Les autres existent, mais Radio France ne les publie qu'en **M4A** (son
AAC), dans son application, son site et ses podcasts ; le lecteur du poste ne lit que le MP3.
*Le Masque et la Plume*, *La Terre au carré* et *Grand bien vous fasse* sont dans le même cas.

Les lire demande trois choses, qui ne sont pas dans cette version :

1. le module va chercher l'adresse du fichier dans la page web de l'épisode (l'API en donne l'adresse) ;
2. il lit la table des trames du M4A et envoie le son trame par trame ;
3. la radio le décode avec le décodeur AAC qu'elle a déjà pour le DAB+.

Cela touche les deux cartes, et sort de l'API officielle pour lire les pages du site. Détail des
mesures : [`REPLAY_WIFI.md`](REPLAY_WIFI.md), §2.

## Mes choix, à confirmer

- **Sens de la molette** : droite = plus fort, comme l'ancien curseur.
- **Seuil d'origine à 1** (ampli coupé à zéro seulement), plutôt que `jamais` : à zéro il n'y a rien à
  entendre, et le souffle disparaît. Un seuil plus haut couperait un poste réglé très bas la nuit ;
  c'est à choisir sur le poste.
- **Pas de volumes entre zéro et le seuil**, plutôt qu'une zone muette : un cran net.
- **La molette ne fait pas de son de touche**, comme le disque des effets.
- **10 s** plutôt que 30 s pour le pas commun : c'est celui demandé pour le direct.
- **Niveau du son des touches** : crête à −10 dB de la pleine échelle au volume 100. Si c'est trop
  ou trop peu, une seule constante (`CLICK_AMPL`, `firmware/App/audio/audio_out.c`).
- **Monter le seuil au-dessus du volume en cours coupe le son**, plutôt que de monter le volume.

## Deux limites connues

- **Enceinte Bluetooth** : le seuil s'applique aussi quand le son part vers l'enceinte, alors que
  l'ampli du poste est de toute façon éteint. Avec un seuil à 20, le plus petit volume vers
  l'enceinte est donc 20, et l'écran dit « Ampli coupé » à zéro. Sans effet au seuil d'origine.
- **Son des touches en veille** : il suit le volume d'écoute tel qu'il a été laissé. Poste éteint
  avec un volume fort, les touches sont plus fortes qu'avant (14 dB de plus à 90).

## Vérifier ensuite

- [ ] Réglages → Infos : « Logiciel 0.10.0 ».
- [ ] Molette : glisser à droite puis à gauche en partant de plusieurs endroits de la zone ; le
      volume ne saute jamais. Le niveau remplace l'heure, puis l'heure revient.
- [ ] Butées : pousser à fond à droite (« Maximum », rouge), à fond à gauche (« Ampli coupé »).
- [ ] Ampli : descendre à zéro, attendre quatre secondes, coller l'oreille au haut-parleur : plus de
      souffle. Remonter : le son revient sans claquement.
- [ ] Volume à zéro, lancer le minuteur sur une minute : il sonne.
- [ ] Bruit de fond radio allumée, sans toucher à l'écran : est-il plus faible qu'avant, maintenant
      que l'écran ne se redessine plus ?
- [ ] Volume à zéro, puis veille : le réveil du lendemain sonne à son volume.
- [ ] Son des touches à bas volume (15) et à fort volume (80) : audible dans les deux cas, sans
      surprendre.
- [ ] Replay : « 10 s » recule et avance de dix secondes.
- [ ] Si la course de la molette paraît trop longue ou trop courte : `PX_PER_STEP` et `DETENT_PX`,
      `firmware/App/ui/ui_volume.c`.
