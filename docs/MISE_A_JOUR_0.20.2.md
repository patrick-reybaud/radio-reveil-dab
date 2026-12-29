# Radio 0.20.2 : l'enceinte reste synchronisée, le poste ne reste plus derrière le direct

29 décembre 2026. La radio seule change ; le module reste en 0.19.0. Rien de ceci n'a encore tourné sur le
poste : voir « Ce qui est établi, ce qui ne l'est pas ».

## Les constats, et ce que dit le journal du 29/12

Deux plaintes : l'enceinte Bluetooth (JBL Flip 3) n'était plus synchronisée après un passage par le menu
Wi-Fi, et l'écran principal passait sans cesse de « EN DIRECT » à « −00:01 » depuis la synchronisation.

Le journal montre quatre moments, dans l'ordre :

1. **11:00:38**, quatre secondes après la connexion : mesure d'office, 405 ms.
2. **11:00:41 à 11:00:43** : les réglages s'enregistrent (le nouveau retard de l'enceinte), et le secteur de
   mémoire où ils s'écrivent ne peut pas recevoir cette écriture. Le poste efface alors l'autre secteur, ce
   qui l'arrête par à-coups pendant une à deux secondes. Le module, privé de son, envoie 0,8 s de silence à
   l'enceinte.
3. **11:01:07** : mesure demandée à la main, 445 ms, deux fois de suite à 0,1 ms près. Soit 40 ms de plus
   qu'à la connexion.
4. **11:02:38** : le menu Wi-Fi allume le Wi-Fi du module. Pendant qu'il se relie, le module répond plus
   lentement à la radio : il manque de son et envoie 63 ms de silence à l'enceinte. Rien n'est mesuré
   ensuite.

## Ce qui a été trouvé

- **Le son en trop n'était pas sauté quand la liaison ralentit sans s'arrêter** (point 4). Ce que le module
  n'a pas pris pendant ce temps reste dans la radio ; à la reprise il refait son avance, pas plus, et le
  reste était joué en retard. La radio ne le résorbait qu'à 0,3 % par seconde : l'enceinte jouait après le
  poste pendant une demi-minute, de la durée du silence. Reproduit sur le banc avec la vraie liaison et la
  vraie conversion : après 120 à 1000 ms de liaison ralentie, le retard vers l'enceinte restait 70 à 260 ms
  trop long dix secondes plus tard.
- **Rien ne redemandait la mesure quand le module manque de son.** Le module ne le signale que lorsque sa
  liaison Bluetooth bloque, pas quand c'est le son de la radio qui n'arrive pas.
- **Le poste restait derrière le direct après un arrêt** (point 2). Les unités audio reçues pendant l'arrêt
  s'entassent ; le poste se retrouve 1,2 s derrière le direct, juste au seuil où il cesse de se rattraper et
  où l'écran affiche un retard. D'où le va-et-vient entre « EN DIRECT » et « −00:01 », sans fin.
- **405 ms puis 445 ms** (points 1 et 3) : la cause n'est pas établie. Sur le banc, le retard que la radio et
  le module mettent dans le son ne bouge pas de 3 ms entre 4 et 25 secondes après la connexion : le plus
  probable est que le retard propre de cette enceinte met quelques dizaines de secondes à se poser. La
  version le traite par un contrôle (plus bas), et écrit au journal de quoi trancher.

## Ce qui change

- **Le son en trop est sauté dès qu'il ne fond pas**, quand le module a vidé son avance : le retard vers
  l'enceinte revient à sa valeur en une seconde et demie (banc : 190 à 199 ms, pour 192 à 194 en régime
  établi).
- **La radio voit elle-même que le module a manqué de son** (son anneau presque vide dans un relevé de la
  liaison) et fait mesurer de nouveau le retard de l'enceinte, cinq secondes après le retour du son. Pas
  quand c'est la sortie audio du poste qui s'était arrêtée (changement vers une station à une autre fréquence
  d'échantillonnage) : le retard revient alors de lui-même.
- **Une mesure refaite n'attend plus deux minutes après la précédente, mais une.** L'espacement double
  toujours quand les interruptions se suivent (deux minutes, quatre… une demi-heure au plus) et repart du
  plus court après un long calme.
- **Contrôle.** Une mesure d'office qui change le retard de plus de 10 ms est refaite trente secondes plus
  tard, programme revenu. La série s'arrête dès qu'un contrôle confirme la mesure d'avant, ou retrouve le
  retard qui servait avant elle ; trois contrôles au plus. Le profil de l'enceinte ne garde que le retard
  d'une série finie. Un retard réglé à la main fait tomber le contrôle, en attente ou en cours.
- **Un retard sur le direct que personne n'a demandé ne s'affiche pas, et le poste revient au direct de
  lui-même au bout d'une seconde**, y compris avec le mode Ambient ou la fenêtre des effets ouverte. Un
  retard demandé (pause, −10 s, vitesse, envers, boucle, scratch) se garde et s'affiche comme avant.

## Ce que vous entendrez de différent

- À la connexion de cette enceinte, si sa mesure diffère de celle gardée : **un second silence de deux à
  trois secondes, avec son bip, trente secondes après le premier.** Avec le journal du 29/12, cela aurait
  donné 405 ms à la connexion, puis 445 ms au contrôle, sans y toucher.
- Après une interruption du son vers l'enceinte (le Wi-Fi qui s'allume, par exemple) : un silence et un bip
  cinq secondes plus tard, et un second trente secondes après si le retard a bougé.
- Après un arrêt du poste : une demi-seconde de silence et une seconde de programme sautée, une fois, au lieu
  d'un retard qui reste.

## Ce qui n'est pas corrigé

- **L'arrêt du poste quand le secteur des réglages doit être changé** (point 2) reste : une à deux secondes
  de son haché, dans le poste et dans l'enceinte. Ses suites sont traitées (retour au direct, nouvelle
  mesure), pas sa cause. Je ne sais pas pourquoi il a fallu en changer ce matin-là : il avait 96 Ko libres la
  veille à 20 h 38. La ligne « compactage » du journal le dit maintenant (la raison, et le nombre d'écritures
  et d'octets depuis le démarrage).
- Le ralentissement du module quand son Wi-Fi démarre : le module n'est pas modifié.
- Un rattrapage très lent du module après un blocage de sa liaison Bluetooth de plus de 60 ms (paquets de
  quatre trames) ferait sauter du son à tort. Ce défaut existait déjà ; je ne sais pas si cette enceinte est
  dans ce cas.

## Ce qui est établi, ce qui ne l'est pas

Établi, sur le Mac : la radio se construit sans avertissement ; les bancs et les quatre essais du simulateur
passent ; chaque correction a été retirée exprès, et un banc l'a vu.

Pas établi :

- que le décalage entendu après le menu Wi-Fi venait bien du son en trop resté dans la radio. C'est ce que
  les bancs reproduisent avec les chiffres du journal ; le poste le confirmera ou non ;
- pourquoi 405 ms sont devenus 445 ms ;
- que trente secondes suffisent à cette enceinte pour se poser. Si le contrôle redonne la valeur de la
  première mesure et que le décalage revient ensuite, c'est qu'il est fait trop tôt ;
- que le second silence, trente secondes après la connexion, vous convient.

## Relecture

Une relecture indépendante, avec ses propres sondes, a trouvé trois défauts dans la première écriture de
cette version, tous corrigés et rejoués avec ses sondes :

- les lignes ajoutées au journal à la fin d'une mesure retenaient la liaison 50 ms, assez pour que la radio
  croie le module à court de son et rejoue 7 ms de son ; la ligne des avances donnait alors 148 ms au lieu
  de 104. Elle est maintenant relevée avant et écrite une demi-seconde après ;
- avec le mode Ambient en service, le retard subi s'affichait encore, et l'écran changeait 157 fois en
  48 secondes ;
- un changement de station vers une autre fréquence d'échantillonnage faisait mesurer de nouveau l'enceinte
  six secondes après, pour rien.

Et deux fragilités, corrigées aussi : la nouvelle règle pouvait sauter 39 ms de son à tort après un blocage
Bluetooth court rattrapé lentement, et geler la correction d'horloge quand la liaison est retenue 40 ms
plusieurs fois par seconde. Elle ne joue plus que si le module a vraiment vidé son avance.

Elle a aussi rejoué 12 000 suites d'événements au hasard contre la mesure (connexions, pauses, veille,
réveils, réglages à la main, interruptions) sans trouver d'enceinte restée muette, de mesure répétée sans
fin ni de retard passager gardé dans le profil.

## À lire dans le prochain journal

- `poste retardé de … ms (… avant), à contrôler dans 30 s`, puis `contrôle fait : gardé` ou `retard d'avant
  retrouvé : gardé` ;
- `avance du son vers l'enceinte à la mesure : radio … ms (… ppm), module … ms`, une demi-seconde après
  chaque mesure : si ces chiffres sont les mêmes d'une mesure à l'autre alors que le retard mesuré change,
  c'est l'enceinte qui bouge ;
- `le son vers l'enceinte a été interrompu … ms (le module a manqué de son) : son retard sera mesuré de
  nouveau` ;
- `btspk: le son vers l'enceinte repart (…) : … ms sautés` ;
- `radio: retard de … ms pris sans qu'on l'ait demandé : retour au direct` ;
- `store: compactage ok (…)`.

## Choix faits sans vous, à confirmer

- Le contrôle trente secondes après une mesure qui change le retard : un silence de plus. Sans lui, une
  enceinte dont le retard bouge après sa connexion reste décalée.
- Une minute entre deux mesures refaites, au lieu de deux.
- Le retour au direct d'office après une seconde de retard subi : une seconde de programme est sautée.
