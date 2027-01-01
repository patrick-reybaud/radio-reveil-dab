# Radio 0.20.3, module 0.19.1 : trous de la liaison Bluetooth, récepteur DAB+ après une mise à jour, épisodes du replay enchaînés

2 janvier 2027. La radio et le module changent tous les deux. Trois sujets, réunis en une seule version :

1. **Enceinte Bluetooth** : chaque trou de la liaison est vu, et le retard de l'enceinte mesuré de nouveau.
2. **Récepteur DAB+** : il revient après une mise à jour ou un redémarrage, sans débrancher le poste.
3. **Replay** : les épisodes d'une émission s'enchaînent, et la touche Replay n'attend plus le DAB+.

Rien de ceci n'a encore tourné sur le poste : voir « Ce qui est établi, ce qui ne l'est pas ».

**À l'installation.** Cette version s'installe elle-même par un redémarrage : la correction du récepteur
doit donc jouer dès ce premier démarrage. Si le DAB+ manque juste après, débranchez le poste quelques
secondes, une dernière fois, et envoyez le journal.

## 1. Enceinte Bluetooth : chaque trou de la liaison est vu

### La question

« Est-ce que le poste (le module BT) peut savoir s'il perd la connexion ? À chaque trou dans la
transmission je constate une désynchro. »

Oui, il peut le savoir, et jusqu'ici il ne le savait qu'en partie.

- **Liaison tombée pour de bon** : il le savait déjà. L'enceinte est rappelée, et son retard mesuré à
  chaque connexion.
- **Trou sans que la liaison tombe** : l'enceinte accuse réception de chaque paquet de son, et le contrôleur
  Bluetooth du module dit combien de paquets sont passés. Le module ne s'en servait pas.
- **Ce que l'enceinte fait après le trou** : le module ne peut pas le savoir. Elle vide son avance, la
  refait à sa façon, et son retard n'est plus celui qui a été mesuré. Seule une mesure le dit.

### Ce qui a été trouvé

Depuis la 0.20.0, le module signalait un trou quand un paquet avait attendu 150 ms son tour d'entrer dans
le contrôleur Bluetooth. Deux sortes de trous passaient sans être vues :

1. **Le trou que le contrôleur encaisse seul.** Quand plus rien ne passe vers l'enceinte, il accepte encore
   plusieurs paquets et les garde. Pendant ce temps aucun paquet n'attend son tour : pour le module, tout
   allait bien.
2. **Les attentes courtes qui s'ajoutent.** Si chaque paquet attend 100 ms, aucun n'atteint 150 ms, et le
   son prend pourtant une demi-seconde de retard en une seconde.

Sur le banc, le module 0.19.0 ne dit rien à la radio dans ces trois cas : plus rien ne passe pendant 200 ms
(huit paquets gardés par le contrôleur) ; six trous de 200 ms en quatre secondes ; chaque paquet retenu
100 ms pendant 400 ms. L'enceinte restait donc décalée, sans nouvelle mesure.

Trois autres défauts, du même ordre :

- quand l'enceinte met elle-même le flux en pause et que le poste le relance, rien n'était mesuré de
  nouveau ;
- côté radio, l'espacement entre deux mesures refaites doublait après chacune, qu'elle ait servi ou non :
  une minute, puis deux, quatre, huit. Une enceinte que chaque trou décale restait décalée tout ce temps ;
- une seule mesure d'office manquée (un bruit dans la pièce au moment du bip) arrêtait toutes les suivantes
  jusqu'à la prochaine connexion de l'enceinte.

### Ce qui change

**Module 0.19.1.**

- Toutes les 10 ms, il calcule le retard du son dû à l'enceinte : ce qui reste à encoder, le paquet qui
  attend son tour, et les paquets de son que le contrôleur garde. Il ne compte que les paquets de son, pas
  ceux de la signalisation qui passent par la même liaison.
- Ce retard se juge au-dessus de son niveau ordinaire : un contrôleur qui garde chaque paquet 80 ms parce
  que le Wi-Fi est allumé ne fait pas un trou. L'ordinaire est cherché pendant les cinq premières secondes ;
  ensuite il ne bouge qu'à la fin d'un retard.
- À 150 ms au-dessus de l'ordinaire, il prévient la radio une fois le retard fini (resté une seconde sous
  ce seuil), ou toutes les deux secondes tant qu'il dure.
- Un retard qui s'installe (le contrôleur se met à garder les paquets plus longtemps) est dit une fois, et
  sa retombée aussi.
- Une liaison agitée, qui ferait dire un retard toutes les quelques secondes, n'en dit que cinq en trente
  secondes : le seuil passe alors à ce que cette liaison fait d'ordinaire, jusqu'à ce qu'elle se calme.
- Une pause demandée par l'enceinte, puis relancée, est signalée de la même façon.
- Il écrit au journal le retard atteint, sa durée, le niveau ordinaire et le nombre de paquets que le
  contrôleur a gardés ; et, une fois par connexion, ce qu'est l'ordinaire avec cette enceinte.

**Radio 0.20.3.**

- Une mesure refaite qui a servi (le retard avait changé de plus de 10 ms, et le contrôle fait trente
  secondes après l'a confirmé) remet l'espacement à une minute. Une mesure refaite pour rien le double comme
  avant. Une mesure réussie demandée à l'écran le remet aussi à une minute.
- Une mesure d'office manquée est refaite plus tard, tant que l'enceinte a déjà été entendue depuis sa
  connexion ; à la troisième manquée de suite, le poste n'insiste plus, comme avant. Un retard réglé à la
  main annule la mesure à refaire.

### Ce que vous entendrez de différent

Après chaque trou qui a mis le son 150 ms en retard : un silence et un bip cinq secondes après le retour du
son, et un second trente secondes plus tard si le retard a changé. Il y a toujours au moins une minute de
programme entre deux mesures.

Cela remet l'enceinte d'aplomb quand les trous sont espacés de deux minutes ou plus. S'ils sont plus
rapprochés, elle reste décalée une bonne partie du temps : la mesure n'a pas le temps de suivre.

Si l'enceinte est emportée dans une autre pièce pendant l'écoute : trois mesures manquées (trois silences et
six bips, en sept minutes) avant que le poste renonce, au lieu d'une.

### Ce qui n'est pas corrigé

- **Les trous eux-mêmes.** Cette version les voit, elle ne les empêche pas.
- **La resynchronisation passe encore par un silence et un bip.** Entre le trou et la mesure, l'enceinte
  reste décalée : cinq secondes au mieux, une minute et demie si une mesure vient d'être faite.
- **Le seuil de 150 ms est le même pour toutes les enceintes.** Une enceinte dont l'avance est plus courte
  se décale pour moins que cela, sans mesure. Une enceinte dont l'avance est plus longue fait mesurer pour
  rien ; l'espacement double alors.
- **Un trou dans les cinq secondes qui suivent la connexion** n'est pas signalé : la radio mesure alors
  d'elle-même, mais un trou tombé juste après son bip passe.
- **Sur une liaison agitée**, les trous de la taille de ses à-coups ne sont plus dits tant qu'elle l'est.
- **Un blocage de plus de dix secondes** est tenu pour fini au sixième message : la radio peut mesurer au
  milieu. Sa fin est dite, et la mesure est alors refaite.
- **Des mesures qui ne tombent pas d'accord à 10 ms près** (enceinte mal entendue) ne s'espacent plus aussi
  vite qu'avant : jusqu'à une mesure toutes les deux minutes pour des trous sans effet.

### La suite possible : remettre l'enceinte d'aplomb sans bip

Après un trou qui a vidé l'enceinte, le module lui envoie aujourd'hui d'un coup tout le son en retard. Ne
pas le rattraper et repartir comme à la connexion la ramènerait peut-être à son retard d'origine, sans
mesure, même quand les trous sont rapprochés. Cela dépend de la façon dont cette enceinte refait son
avance, que je ne connais pas. Le journal de cette version le dira : pour chaque trou, le retard que le son
a pris, puis le retard mesuré avant et après.

## 2. Récepteur DAB+ après une mise à jour

Poste du 1er janvier, après l'installation de la 0.20.2 : plus de DAB+, « récepteur absent » malgré trois
relances, jusqu'à ce que le poste soit débranché. Même chose le 26 décembre après les redémarrages d'un
changement de fréquence.

**La cause est sur la carte.** Le port USB du récepteur passe par un circuit USB3320. Sur le schéma de la
Discovery (MB1248, feuille 15), la broche de remise à zéro de ce circuit ne tient qu'à un tirage : le pont
SB30, qui la relierait au reset de la carte, est ouvert. Un redémarrage du processeur (mise à jour, chien de
garde, erreur) ne remet donc jamais ce circuit à zéro ; seule une coupure de courant le fait. Or c'est lui
qui allume le 5 V du récepteur. Le journal le montrait : 5 V demandé, absent sur le port. Les relances
coupaient le 5 V et remettaient le contrôleur USB à zéro, mais pas ce circuit.

**Ce qui change.** Le processeur ne peut pas toucher la broche, mais il peut écrire dans les registres du
circuit. Au premier allumage après un redémarrage qui n'est pas une mise sous tension, et à chaque relance,
la radio :

- remet le circuit dans son état de mise sous tension, par ses registres ;
- laisse le récepteur une seconde hors tension, puis repart de zéro côté USB ;
- vérifie que le 5 V arrive sur le port, et sinon le demande directement au circuit.

Après une vraie mise sous tension, rien ne change. Le journal écrit à chaque démarrage l'état du circuit
(« circuit USB3320 : … ») : celui d'une mise sous tension sert de référence.

**Limite.** Ces registres s'atteignent par un registre du contrôleur USB que ST ne documente pas. S'il ne
répond pas, le journal dit « registres illisibles » et le poste se comporte comme avant : le débrancher
quelques secondes remet le DAB+.

**Sur une carte encore ouverte**, fermer le pont SB30 au fer règle le défaut pour de bon.

## 3. Replay : épisodes enchaînés, accès sans DAB+

« Quand on écoute un replay dans les favoris, par exemple les p'tits bateaux, j'aimerais que les épisodes
s'enchaînent sans revenir au DAB. J'aimerais aussi avoir accès au replay même si le DAB ne capte pas ou que
le récepteur ne fonctionne pas. »

**Épisodes enchaînés.** Un épisode écouté depuis la liste des épisodes d'une émission (ouverte depuis les
favoris, une journée ou une recherche) ne rend plus la main au DAB+ à sa fin. La radio se tait un instant et
lance l'épisode du dessous, avec la notification « Épisode suivant ».

- La liste va du plus récent au plus ancien : après un épisode vient le précédent dans le temps.
- Au bout des épisodes chargés, les plus anciens sont demandés ; s'il n'y en a plus, la radio revient au
  direct et le dit.
- Si une autre liste du replay a été ouverte entre-temps, celle de l'émission est redemandée par son
  adresse, comme une favorite.
- Une pause à la fin d'un épisode fait attendre le suivant ; un retour en arrière fait réentendre la fin.
- Si le suivant n'est pas trouvé en 90 s, ou ne peut pas être lu, la radio revient au direct.
- Les émissions lancées depuis le programme d'une journée ne s'enchaînent pas : elles reviennent au direct,
  comme avant.

**Replay sans DAB+.** La touche « Replay » de l'écran radio apparaît dès qu'une station de Radio France est
choisie, même si elle ne s'entend pas : le récepteur cherche, ne capte rien, ou manque. Le replay passe par
le Wi-Fi. Elle apparaît aussi sur les autres stations dès qu'il y a des émissions favorites. Elle ouvre alors
le replay de la dernière station de Radio France ouverte, sinon de la première de la liste des stations ;
les favorites sont sous l'étoile.

## Ce qui est établi, ce qui ne l'est pas

Établi, sur le Mac, sur l'ensemble des trois sujets réunis : le module et la radio se construisent ; les
vingt-quatre bancs et les quatre essais du simulateur passent.

- Enceinte : les lignes de la correction ont été retirées une à une, et un banc a vu 55 retraits sur 56 ; le
  module 0.19.0 échoue sur les nouveaux scénarios.
- Récepteur (`tests/accord`) : 18 contrôles, dont un circuit figé par un redémarrage logiciel, débloqué dès
  le premier allumage.
- Replay (`tests/replay`) : la fin tenue, une seule fois annoncée, l'épisode suivant sans retour au direct,
  la pause, le recul, l'abandon au bout de 100 s. Au simulateur : l'enchaînement depuis les favoris, y
  compris après avoir ouvert une autre liste ; la touche Replay avec le récepteur absent
  (`SIM_NO_DAB=absent`) ; 75 cas tactiles.

Pas établi :

- que les trous que vous entendez sont de ceux que le module ne voyait pas. C'est ce qui colle le mieux à
  « à chaque trou », mais je n'ai pas le journal de ces moments, et la radio 0.20.2, qui remesure déjà dans
  d'autres cas, n'avait pas encore servi avec l'enceinte ;
- le nombre de paquets que le contrôleur de l'ESP32 garde, et le temps qu'il les garde en temps ordinaire ;
- que 150 ms est le bon seuil pour la JBL Flip 3 ;
- que l'accès aux registres du circuit USB marche sur cette carte : il ne s'essaie que sur le poste. Ce qui,
  dans l'état du circuit, retient le 5 V après un redémarrage n'est pas connu non plus ; la correction le
  remet dans son état de mise sous tension sans le savoir.

## Relecture

**Enceinte.** Une relecture indépendante, avec ses propres sondes, a été faite en trois passes. Chacune a
trouvé des défauts dans ce qui venait d'être écrit ; ils sont corrigés, et ses essais rejoués.

La première a trouvé trois défauts dans la première écriture du module : un message redit sans fin quand le
contrôleur garde chaque paquet 80 ms, ce qui empêchait la radio de mesurer ; les paquets gardés par le
contrôleur non comptés quand l'appareil était déjà relié au moment d'être choisi pour enceinte ; six
réponses de signalisation prises pour 120 ms de son en retard. Côté radio, elle a montré qu'une mesure
utile devait remettre l'espacement à une minute, et qu'avec davantage de mesures la règle « une mesure
manquée arrête tout » tombait en moins de deux heures.

La deuxième a montré que la correction du premier défaut en créait deux : sur une liaison aux à-coups de 80
à 100 ms le message était de nouveau redit sans fin, et un niveau ordinaire qui suivait le retard avalait
les retards lents (trois marches de 100 ms, 330 ms en tout, sans un message). La règle a été reprise : fin
d'un retard après une seconde sous le seuil, ordinaire qui ne bouge qu'à la fin d'un retard, liaison
agitée.

La troisième a confirmé ces corrections (un trou de 300 ms est dit une fois, dans tous ses régimes
réguliers ou irréguliers) et trouvé deux cas étroits où la version aurait fait pire que celle qui est
publiée : une mesure demandée à l'écran restait « en cours » sans fin si un retard était réglé à la main
juste après, alors qu'une mesure manquée attendait d'être refaite ; et un contrôleur qui garde les paquets
250 ms pendant quatre secondes puis 20 ms pendant quatre faisait dire deux messages par tour, sans fin.
Corrigés tous les deux ; rejoués avec ses essais, le premier donne dix mesures au lieu d'aucune, le second
six messages au lieu de quarante-quatre. Ses autres séries, rejouées ensuite, n'ont pas régressé. Il n'y a
pas eu de quatrième passe sur ces deux dernières corrections.

**Récepteur et replay.** Deux relectures indépendantes ; leurs remarques sont corrigées.

## À lire dans le prochain journal

Enceinte :

- `enceinte : en temps ordinaire, son en retard de … à … ms, … paquets au plus au contrôleur (… trames par
  paquet)` : une fois, trente secondes après chaque connexion de l'enceinte ;
- `enceinte : son en retard de … ms au plus en … ms (ordinaire … ms, contrôleur … paquets) ; retard à
  mesurer de nouveau (… fois)` : un trou vu par le module ;
- `enceinte : son revenu d'un retard de … ms` ; `enceinte : son suspendu … ms (un téléphone se relie)` ou
  `(pause de l'enceinte)` ;
- `enceinte : liaison radio agitée, seuls les retards de plus de … ms seront dits`, puis `liaison radio
  calmée` ;
- `le son vers l'enceinte a été interrompu … ms (liaison Bluetooth) : son retard sera mesuré de nouveau` ;
- `poste retardé de … ms (… avant)`, avec `à contrôler dans 30 s`, `contrôle fait : gardé` ou `retard
  d'avant retrouvé : gardé` : ce que le trou a fait au retard de l'enceinte.

Récepteur, au premier démarrage après l'installation :

- `circuit USB3320 : …` : l'état du circuit, ou `registres illisibles` ;
- `circuit USB3320 remis à zéro par ses registres (fait)` ou `(réponse incomplète)` ;
- `5 V présent sur le port après … ms`, ou `5 V absent du port 0,5 s après la demande du cœur … : demandé au
  circuit, il est là` ou `toujours absent`.

Replay :

- `émission terminée, l'épisode suivant est attendu` ; `pas d'épisode suivant lancé : retour au direct`.

## Choix faits sans vous, à confirmer

Enceinte :

- Le seuil de 150 ms de retard du son au-dessus de l'ordinaire.
- Une série de mesures par minute et demie au plus tant que chaque trou décale vraiment l'enceinte, au lieu
  de mesures de plus en plus espacées. La mesure d'office se coupe dans la fenêtre « Réglage automatique »
  si cela gêne.
- Une mesure d'office manquée est refaite (deux minutes après, puis quatre) au lieu de tout arrêter.

Replay :

- L'ordre de l'enchaînement, vers les épisodes plus anciens.
- L'enchaînement depuis toute liste d'épisodes d'une émission, pas seulement depuis les favoris, et jamais
  depuis le programme d'une journée.
- La touche Replay sur les stations qui ne sont pas de Radio France, dès qu'il y a des favorites.
- Un épisode illisible arrête l'enchaînement et rend la main au direct, au lieu de sauter au suivant.
- Les délais : 90 s pour trouver l'épisode suivant, 100 s de fin tenue par le lecteur.
