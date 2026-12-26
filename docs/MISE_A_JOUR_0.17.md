# Radio 0.17.0 et module 0.16.0 : enceinte Bluetooth sans coupures, poste et enceinte ensemble

26 décembre 2026. Trois choses, venues du premier essai d'une enceinte sur le poste (module 0.15.1) :

1. **le son coupait à intervalles réguliers** dès que l'enceinte jouait ;
2. **le haut-parleur du poste peut jouer avec l'enceinte**, au choix : il se tait (comme avant), il joue
   aussi, ou en stéréo, le poste d'un côté et l'enceinte de l'autre ;
3. **le retard du son vers l'enceinte ne tenait pas en place** : un défaut ancien, trouvé en relisant
   le point 2, qui l'aurait rendu inutilisable.

**Rien de ceci n'a tourné sur le poste.** Ce qui a été essayé est au § « Essais », ce qu'il reste à
constater au § « Vérifier ensuite ». Le point 1 est une correction probable, pas une certitude : sa
cause est établie par le journal du poste, mais l'effet de la correction ne se mesure que sur le poste.

## 1. Les coupures

### Ce que dit le journal du poste

Le journal du 26/12 écrit la qualité de la réception DAB+ (bloc 8B, Radio France). Les coupures ne
viennent pas du Bluetooth : c'est **la réception de la radio qui s'effondre** pendant que le son part
vers le module.

| Moment | Ce que fait la liaison radio–module | Trames DAB+ bonnes | fausses ou perdues |
|---|---|---|---|
| 17:27 → 18:07 | au repos : un échange toutes les 100 ms | 45 000 | 0 |
| 18:07 → 18:16, dont 70 s de téléchargement Wi-Fi | au repos | 12 942 | 0 |
| 18:16:35 → 18:16:57 | porte le fichier de la mise à jour de la radio | 365 | 336 |
| 18:20 → 18:25, Wi-Fi relié, quatre recherches Bluetooth | au repos | 6 576 | 0 |
| 18:25:05 → 18:25:24, enceinte reliée | porte le son, sans pause | 347 | 256 |
| 18:25:24 → 18:25:39 | porte le son, sans pause | 227 | 383 |

Vous l'avez vu vous-même le même soir : pendant un replay, le niveau de réception DAB+ chute un court
instant toutes les quatre secondes. C'est le replay qui arrive par paquets : à chaque arrivée la
liaison travaille sans pause.

Ni l'émission Bluetooth ni le Wi-Fi ne gênent la réception. Ce qui la brouille, c'est le bus qui relie
la radio au module (quatre fils, 3 MHz) quand il travaille sans arrêt : au repos il est occupé 3 % du
temps, avec une enceinte il l'était tout le temps. Ses fronts rayonnent jusque dans la bande du DAB+,
et l'antenne est à quelques centimètres. Même cause pour la mise à jour et pour le journal lu par la
page du poste : la radio hache pendant ces moments-là.

### Ce qui change

- **Des fronts plus doux** : les sorties de la radio passent au réglage le plus lent de la puce
  (environ trois fois plus lent d'après sa fiche technique), et celle du module à deux fois moins de
  courant. À 3 MHz ils suffisent largement, et ce sont les fronts raides qui rayonnent à 200 MHz.
  J'en attends une dizaine de décibels de moins : c'est une estimation, pas une mesure. Cela vaut
  aussi pour les mises à jour et la lecture du journal.
- **Le bus ne travaille plus que pour porter du son.** Avec une enceinte, la radio enchaînait les
  échanges sans pause, près de la moitié à vide. Elle n'en fait plus un que lorsqu'un paquet plein est
  dû : 183 par seconde au lieu de 333. Le bus est occupé la moitié du temps au lieu de tout le temps.
- **Le journal dit quand le son manque à l'enceinte** : une ligne du module, `enceinte : en 5 s, N
  trames de silence (son non reçu de la radio), N sautées (enceinte en retard)`. Elle sépare ce qui
  vient de la radio de ce qui vient de l'enceinte. Cinq lignes au plus, puis une par minute.

Ce qui n'est pas fait, et pourquoi : le son part vers le module sans compression (1,4 Mbit/s sur un
bus qui en passe 3) ; l'encoder dans la radio diviserait le travail du bus par six. C'est la suite
si ces deux mesures ne suffisent pas ; elle demande plus de code des deux côtés.

## 2. Poste et enceinte ensemble

Réglages → Bluetooth → **Haut-parleur du poste** (sous la touche de l'enceinte). La touche dit le
choix en cours et ouvre la fenêtre « Poste et enceinte » :

| Choix | Le poste | L'enceinte |
|---|---|---|
| Le poste se tait (d'origine) | rien, sauf les réveils | tout, en stéréo |
| Le poste joue aussi | tout (il est mono) | tout, en stéréo |
| Stéréo : poste à gauche | la voie gauche | la voie droite |
| Stéréo : poste à droite | la voie droite | la voie gauche |

### Le retard

Une enceinte Bluetooth joue toujours en retard : le temps de convertir le son, de le garder un
instant d'avance, de l'envoyer, et son propre délai, qui dépend du modèle. Sans rien faire on
entendrait un écho. Le poste **retarde donc son propre haut-parleur** pour tomber avec l'enceinte.

- « Retard du poste » : de 0 à 1 000 ms, 350 ms au départ.
- Pour le régler : enceinte en marche, écoutez une voix (France Culture, France Inter), et déplacez
  le curseur jusqu'à ne plus entendre d'écho. Les touches − et + finissent le réglage, 5 ms à la fois.
  Chaque geste s'entend aussitôt, sans claquement.
- Le réglage est gardé. Il vaut pour une enceinte : une autre aura un autre retard.
- Le son des touches n'est pas retardé. Les réveils sonnent toujours dans le poste, quel que soit le
  choix ; quand l'enceinte joue, ils sont retardés comme le reste.

À savoir : en « stéréo », un petit écart de retard déplace seulement l'image sonore ; en « le poste
joue aussi », il s'entend davantage, les deux jouant la même chose. Le retard tient à quelques
millisecondes près d'une écoute à l'autre (§ 3).

## 3. Le retard vers l'enceinte ne tenait pas

La radio convertit son son pour l'enceinte et ajuste finement la vitesse de cette conversion pour
suivre l'horloge du module. Ce réglage était instable. Au départ le module prend d'un coup 93 ms de
son d'avance ; c'était pris sur l'avance de la radio, et la correction, bridée à une pente très
faible, oscillait ensuite sans fin entre ses deux butées. Vu en simulation avec le vrai code : le
retard du son vers l'enceinte allait et venait **de 5 à 390 ms en quelques minutes**, et l'enceinte se
trouvait par moments sans son. Le banc d'essai d'origine ne le voyait pas : son faux module n'avait
pas d'avance à prendre.

Ce qui change : ce que le module prend au départ est mis de côté avant de commencer ; la correction
n'a plus cette bride et ne s'emballe plus en butée ; elle est gardée d'une écoute à l'autre, l'écart
d'horloge étant toujours le même. En simulation le retard reste **entre 188 et 197 ms** (ce sont les
blocs de 10 ms de la sortie audio) quel que soit l'écart d'horloge, y compris après une pause du flux
ou une enceinte perdue puis revenue.

En cours d'écoute aussi le retard est rattrapé tout de suite au lieu de l'être en une demi-minute :
quand l'enceinte met le flux en pause puis le reprend, quand la liaison Bluetooth s'encombre un
instant, quand la liaison avec le module est prise par autre chose. Dans ce dernier cas l'enceinte
recevait d'abord un dixième de seconde de son vieux de plusieurs secondes : plus maintenant.

Sans cette correction, le retard réglé à l'oreille au point 2 aurait dérivé en permanence. Il est
possible aussi qu'elle supprime des coupures brèves et espacées, indépendantes de la réception.

### Un défaut qui attendait 25 jours

Trouvé par la même relecture, dans du code ancien : après 25 jours de marche cumulée sans qu'un
téléphone ait joué, une échéance jamais remise à jour redevenait « à venir », et la liaison se
mettait à travailler sans pause, au repos comme avec une enceinte, jusqu'au redémarrage suivant.
C'est exactement ce qui brouille le DAB+. Je ne sais pas si le poste l'a déjà atteint : le temps de
veille écran éteint ne compte pas, et une coupure du courant remet le compteur à zéro. Corrigé, et
le banc de la liaison repasse désormais avec ce compteur au-delà de sa moitié et à son tour complet.

## Compatibilité

Radio 0.17.0 et module 0.16.0 s'installent ensemble, mais chacun marche avec l'ancien de l'autre : rien
ne change dans ce qu'ils se disent. Les fronts adoucis sont dans chacun pour son côté. Les réglages
gardés ne changent pas de taille : un retour à la version précédente les relit.

## Aussi dans cette version

- Radio (travail de l'autre session, numéroté 0.16.4 et jamais publié à part) : la fréquence des bus
  (Recherche des stations → essai de réception) change maintenant sans redémarrer le poste : le
  redémarrage faisait parfois disparaître le récepteur DAB jusqu'à une coupure du courant. La relance
  automatique d'un récepteur absent va jusqu'au bout, et le journal décrit alors le port USB. Jamais
  essayé sur une carte ; débrancher le poste ramène 200 MHz. Détails :
  [`MISE_A_JOUR_0.16_RECEPTION.md`](MISE_A_JOUR_0.16_RECEPTION.md), section « Radio 0.16.4 ».
- Module : après un redémarrage voulu (mise à jour), ses dernières lignes arrivaient en caractères
  illisibles dans le journal ; corrigé comme l'avait été l'arrêt sur erreur en 0.15.1.

## Essais

- `make -C tests/duo` : le vrai code du retard et du partage des voies. 135 053 contrôles, 0 échec. Ce
  qui sort du poste est ce qui est entré, retardé du nombre de trames demandé, à l'échantillon près,
  pour chaque retard de 0 à 1 s ; en stéréo chacun reçoit sa voie ; un changement de réglage est un
  fondu, sans dépassement ; un réglage abîmé ne fait rien déborder ; le compteur de trames fait le
  tour sans à-coup.
- `make -C tests/btduo` : ce que la radio commande selon le choix (12 contrôles nouveaux : enceinte
  absente, reliée, perdue, revenue, réveil, chaque mode), et les 21 scénarios du module face à des
  enceintes simulées.
- `make -C tests/btspk` : le vrai régulateur face à un module qui garde son avance, pour huit écarts
  d'horloge de −1 500 à +2 500 ppm, puis avec une pause du flux et une perte de l'enceinte. Retard de
  188 à 197 ms partout, correction à l'écart d'horloge près, jamais de silence. Puis quinze
  événements en cours d'écoute (flux mis en pause de 30 ms à une minute, Bluetooth encombré, sortie
  audio de la radio arrêtée, liaison prise 20 s, enceinte perdue) : le retard est revenu deux
  secondes après, et le son converti n'a jamais plus de 0,2 s. Un seul cas est plus lent : la sortie
  audio de la radio arrêtée moins d'un dixième de seconde, rattrapée en une minute par la correction.
  180 contrôles, 0 échec. L'ancien code échouait dès le premier. L'essai d'origine (pureté du son
  converti) passe toujours.
- `make -C tests/btveille` : la vraie liaison de la radio face à un module simulé qui joue le son à
  44,1 kHz, à trois positions du compteur de temps (départ, au-delà de sa moitié, à son tour complet).
  Avec la radio en avance : 183 échanges par seconde, l'avance du module reste entre 3 680 et 3 963
  trames. Un téléphone qui joue en même temps garde ses échanges enchaînés. Avec la radio sans avance (le cas des premières secondes) : 216 par seconde, avance
  entre 3 100 et 3 630. Jamais de silence, jamais de trop-plein, 44 100 trames par seconde livrées ;
  une commande part dans les 3 ms. Ma première règle d'espacement affamait l'enceinte dans le second
  cas : c'est cet essai qui l'a montré, elle a été refaite.
- Les deux micrologiciels compilent sans avertissement dans mes fichiers ; le module occupe 74 % de
  sa zone.
- `tests/pageqemu/lancer.sh` (ESP32 émulé) : 107 contrôles, 0 échec.
- Simulateur : ses quatre essais passent ; la fenêtre et l'onglet Bluetooth relus sur captures (`duo`,
  `settings_bt` avec `SIM_BT=speaker` et `SIM_BT=echec`).
- `tests/majqemu` (ESP32 émulé, mise à jour depuis GitHub et redémarrage voulu) : 9 contrôles, 0 échec.
- Tous les autres bancs Mac repassent.
- Deux relectures indépendantes du code, la seconde sur les corrections de la première. C'est elle
  qui a trouvé le défaut du § 3, que j'ai ensuite reproduit de mon côté, puis celui des 25 jours et
  les reprises lentes après une pause. Elle a aussi fait corriger : l'heure du relevé que la radio fait de l'avance
  du module, la ligne de journal qui se serait écrite à chaque connexion, le son gardé pour le retard
  qui se serait rejoué à la mauvaise hauteur après un changement de fréquence d'échantillonnage, et
  un contrôle du banc qui ne pouvait pas échouer.

**Non essayé** : tout ce qui demande le poste. L'effet des fronts adoucis sur la réception ; la liaison
elle-même avec ces fronts (la marge est large à 3 MHz, mais elle n'est pas mesurée) ; le son des deux
haut-parleurs ensemble, et la valeur du retard ; la tenue de ce retard sur un vrai module, dont
l'horloge n'est connue que par un relevé ancien (−900 à −980 ppm).

**Connu, non traité** : une station DAB+ émise à 32 kHz (rare) part vers l'enceinte à la mauvaise
hauteur, la conversion supposant 48 kHz ; c'était déjà le cas. Le replay et les radios en ligne
arrivent toujours par paquets serrés sur la liaison : seuls les fronts adoucis y changent quelque
chose (la réception DAB+ ne sert pas pendant ces écoutes, mais son niveau affiché chute à chaque
paquet). Quand la page du poste lit le journal pendant que l'enceinte joue, la hauteur du son bouge
d'un demi-pour-mille quelques secondes.

## Vérifier ensuite

1. Réglages → Infos : radio 0.17.0, module 0.16.0.
2. Relier l'enceinte et écouter cinq minutes une station du bloc 8B. Les coupures ont-elles disparu,
   diminué, ou rien changé ? Autre repère, sans enceinte : pendant un replay, les chutes du niveau
   de réception toutes les quatre secondes sont-elles moins fortes ?
3. Télécharger le journal (page du poste, section Journal) et me l'envoyer : les lignes `réception …
   trames bonnes / fausses` disent la réponse en chiffres, et la ligne `enceinte : en 5 s …` s'il y
   en a une.
4. S'il reste des coupures : Réglages → Stations → Recherche des stations → « Fréquence des bus
   (essai de réception) », passer à 170 MHz enceinte en marche, écouter deux minutes, puis revenir
   à 200. À 170 MHz l'horloge de la liaison change (2,66 MHz au
   lieu de 3,125) : si les coupures cessent, c'est un harmonique de cette horloge qui tombe dans le
   bloc 8B (le 63e, à 196,875 MHz, est à 5 kHz de son bord), et la suite sera de déplacer cette
   horloge plutôt que d'encoder le son.
5. Réglages → Bluetooth → Haut-parleur du poste → « Le poste joue aussi », régler le retard à
   l'oreille, et me dire la valeur trouvée : elle servira de valeur de départ.
6. Essayer « Stéréo », l'enceinte placée du côté indiqué.
