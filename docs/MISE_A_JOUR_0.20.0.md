# Radio 0.20.0, module 0.19.0 : coupures du Bluetooth, synchronisation dans le silence

28 décembre 2026. Les deux vont ensemble : installez la radio et le module. Rien de ceci n'a encore tourné sur
le poste, et aucun journal n'accompagnait le constat : voir « Ce qui est établi, ce qui ne l'est pas ».

## Le constat

Téléphone relié au poste : d'énormes coupures de son. Bien pire quand le poste renvoie ce son à une enceinte
Bluetooth, pire quand on touche l'écran, pire quand le Wi-Fi est relié ; et chaque coupure déplace la
synchronisation du poste et de l'enceinte.

## Ce qui est établi, ce qui ne l'est pas

**Établi par le calcul, reproduit sur banc avec des coûts estimés : la liaison entre la radio et le module
n'avait plus de marge.** Le son du téléphone et celui de l'enceinte passent tous deux par cette liaison, 240
trames par échange, et chaque échange occupe le bus 2,6 ms. La tâche qui la mène convertissait le son de
l'enceinte avant l'échange et celui du téléphone après, puis attendait la fin de l'échange sans rien faire. Sa
table de conversion (65 Ko) était en mémoire externe, la même que celle où l'écran lit son image : chaque
trame y lisait seize lignes que le cache du processeur n'avait pas, et deux fois plus lentement pendant que
l'écran se redessine. Sur le banc `tests/btveille`, scénario 9 (enceinte et téléphone ensemble) :

| | échanges par seconde | son vers l'enceinte | son du téléphone |
|---|---|---|---|
| radio 0.19.2, écran au repos | 186 | tout juste : l'avance du module tombe à 27 ms | passe |
| radio 0.19.2, écran qui se redessine | 151 | 36 400 trames par seconde pour 44 100 : 3,5 s de silence en 20 s | 152 700 trames perdues en 20 s |
| radio 0.20.0, dans les deux cas | 333 | tout passe | tout passe |

Les coûts de conversion de ce tableau (3, 7 et 12 µs par trame) sont comptés sur le code compilé, pas mesurés
sur une carte : aucune n'était branchée. L'ordre de grandeur suffit à dire que l'ancienne liaison était à sa
limite ; il ne dit pas si c'était la seule cause.

**Établi sur banc : après un blocage de la liaison Bluetooth, le retard vers l'enceinte tombait, et mettait des
dizaines de secondes à revenir.** C'est ce qui « fait bouger la synchro ». Quand la liaison avec l'enceinte
bloque un instant (80 ms suffisent), le module lui doit ce temps-là et le lui envoie ensuite d'un trait. La
radio, elle, sautait le son resté chez elle pendant le blocage ; le module venait alors prendre son dû sur
l'avance de la radio, et le son partait vers l'enceinte 80 ms plus tôt qu'avant, pendant que la correction
d'horloge refaisait cette avance à 0,3 % par seconde. Sur le banc `tests/btveille` (`test_son`), enceinte et
téléphone ensemble, trente blocages de 80 ms : retard de 107 à 120 ms avec la radio 0.19.2, pour 190 réglés ;
de 183 à 193 ms avec la 0.20.0, et de même pour des blocages de 200 et 400 ms. Ce défaut date de la radio
0.17, il ne vient pas de cette version.

**Supposé : la radio du module.** Le module n'a qu'une antenne pour le téléphone, l'enceinte et le Wi-Fi. Que
les coupures empirent avec l'enceinte et avec le Wi-Fi s'explique aussi par le temps d'antenne qui manque ;
rien ne permet de le chiffrer sans le journal du poste.

**Trouvé en passant :** les coupures du son du téléphone n'étaient presque jamais écrites au journal. Seules
l'étaient celles où le tampon se vidait moins de 200 ms après le dernier son reçu ; un trou plus long que
l'avance, le cas ordinaire, passait pour une pause.

## Ce qui change

### Les coupures

- **La liaison calcule pendant les échanges** (`btlink.c`). Le son de l'enceinte du paquet suivant se prépare
  pendant que le paquet en cours passe sur le bus ; celui du téléphone se convertit pendant l'échange suivant.
  Un tour ne dure plus que le temps de l'échange : la liaison porte presque deux fois le son joué, écran actif
  ou non.
- **Table de conversion de l'enceinte : 8 Ko en mémoire interne rapide** au lieu de 65 Ko en mémoire externe
  (64 phases au lieu de 512 ; le banc `tests/btspk` mesure la même pureté qu'avant, au dixième de décibel).
  Le calcul d'une trame ne dépend plus de ce que fait l'écran.
- **Après un blocage, la radio donne au module le son resté chez elle** (`btspk.c`), au lieu de le sauter : rien
  n'est perdu, et le retard vers l'enceinte reste celui qui a été mesuré. Elle ne repart « comme au départ »
  que si le module ne vient pas chercher ce son (il a laissé tomber ce temps-là), ce qu'elle voit en 200 ms.
- **L'avance du son du téléphone s'adapte** (`btaudio.c`). Un quart de seconde au départ, comme avant ; chaque
  coupure l'allonge de 100 ms, jusqu'à trois quarts de seconde ; cinq minutes sans coupure la raccourcissent de
  50 ms. Après une rafale (le téléphone envoie d'un coup ce qu'il a retenu), le retard en trop est sauté au lieu
  de rester. Chaque coupure est maintenant écrite au journal, avec sa durée.
- **Module : le Bluetooth d'abord quand un téléphone joue** (`net.c`). Le Wi-Fi ne sert alors qu'à la page ou à
  une recherche de mise à jour : c'est lui qui attend. Quand le son vient du Wi-Fi (replay, radio en ligne),
  rien ne change.
- **Module : débit du son de l'enceinte réduit quand sa radio est partagée** (`bt.c`). Seule avec l'enceinte,
  le module garde le débit le plus haut (328 kbit/s). Dès qu'un téléphone joue aussi, ou que le Wi-Fi est
  allumé, il passe à la « qualité moyenne » de la norme (229 kbit/s) : un tiers de temps d'antenne en moins.
  Le changement se fait d'un paquet à l'autre, sans coupure, et les paquets gardent la même cadence (autant de
  trames par paquet) : une enceinte qui règle son avance en nombre de paquets ne change pas de retard.
- **Module : tampon du son du téléphone doublé** (371 ms), pour les rafales.

### La synchronisation du poste et de l'enceinte

Vos trois demandes : plus de silence, l'enceinte à fond, des sons courts.

- **Le silence dure toute la mesure.** Le son se tait des deux côtés dès le début ; le bip ne part que lorsque
  l'enceinte a fini de jouer ce qui était parti vers elle, plus 150 ms de vrai silence ; le son ne revient
  qu'une fois le retard trouvé et appliqué. Les essais d'une même mesure (second essai, les deux mesures du
  réglage guidé) se suivent dans le même silence : le programme ne revient plus entre deux bips. Compter deux
  secondes pour une enceinte déjà mesurée, trois la première fois, cinq au moins pour le réglage guidé.
- **Le bip de l'enceinte part à son plein niveau**, où que soit le volume d'écoute (son volume propre est déjà
  mis au maximum par le module). Il n'est baissé, de 12 dB, que s'il sature les micros. Celui du poste reste
  bas : les micros sont dans la même caisse.
- **Le bip dure 20 ms** au lieu de 80. La précision est la même (elle tient à la bande du bip, pas à sa
  durée) : retard retrouvé au dixième de milliseconde sur le banc.
- **Mesure refaite après une interruption du son vers l'enceinte.** Quand la liaison Bluetooth retient un
  paquet plus de 150 ms, ou quand le son est suspendu le temps qu'un téléphone se relie, l'enceinte vide son
  avance puis la refait à sa façon : son retard n'est plus celui qui a été mesuré. Le module le signale, et la
  radio mesure de nouveau, cinq secondes après la dernière interruption et jamais moins de deux minutes après
  la mesure précédente. Une liaison qui coupe sans cesse ne fait pas taire le poste toutes les deux minutes :
  chaque mesure refaite double cet espacement (2, 4, 8 minutes, une demi-heure au plus), et une mesure
  d'office manquée (enceinte dans une autre pièce, jamais entendue) arrête les suivantes jusqu'à la
  prochaine connexion de l'enceinte ou un réglage réussi à l'écran. Sur une heure d'écoute avec une
  interruption toutes les 30 s : 5 silences, 14 s en tout, si l'enceinte est entendue ; un seul, de 5 s, si
  elle ne l'est pas. Une mesure d'office coupée par le poste lui-même (pause, sourdine, station qui change,
  réveil, veille) n'est pas comptée comme manquée : elle reprend trois secondes après que le poste le peut de
  nouveau, deux fois au plus. Réglage « Refaire à chaque connexion » éteint : rien de tout cela.

Un bip court ressemble plus facilement à du bruit : sur 300 écoutes sans enceinte, l'analyse du module en
prenait 128 pour un bip. Elle exige maintenant aussi que le bip sorte nettement du reste de l'écoute : plus
aucune fausse mesure sur ces 300, et l'enceinte se trouve encore quand son bip est 4 dB sous le bruit, ou
quand il arrive aux micros 30 dB plus fort que celui du poste.

## Relecture

Une relecture indépendante du code, avant de poser cette version, y a trouvé quatre défauts, tous corrigés :
du son de l'enceinte préparé d'avance puis jeté à chaque blocage, un retard faussé pendant une minute après
une suspension du son, une mesure demandée à l'écran retenue jusqu'à deux minutes derrière une mesure
d'office, et le bip du poste rejeté quand celui de l'enceinte est beaucoup plus fort. C'est en les reproduisant
qu'est apparu le défaut ancien du retard après un blocage. Le banc qui les montre joint le vrai `btlink.c` au
vrai `btspk.c` : aucun banc ne le faisait. Une seconde relecture, par la session qui avait écrit la mesure au
téléphone, a montré que la mesure refaite d'office se répétait sans fin quand l'enceinte n'est jamais
entendue : c'est ce qui a donné l'espacement doublé et l'arrêt après un échec.

## Choix faits sans vous, à confirmer

- Le débit réduit vers l'enceinte dès que le Wi-Fi est allumé, même si le son vient de la radio.
- La mesure refaite d'office après une interruption : deux à trois secondes de silence et un bip fort, deux
  minutes au plus tôt après la précédente, puis de plus en plus rarement.
- Le silence plus long à chaque connexion de l'enceinte (un tiers de seconde avant, pour une enceinte connue).
- Le bip de l'enceinte ne tient plus compte du « volume maximal » réglé.
- L'avance du son du téléphone peut monter à 750 ms : sur une vidéo, l'image précède alors le son d'autant.

## Ce qu'il faut m'envoyer

Le journal après dix minutes de téléphone → poste → enceinte, écran touché de temps en temps, Wi-Fi relié.
Lignes utiles :

```
btaudio  coupure de … ms au moins : le son du téléphone a manqué (…) ; avance portée à … ms
bt       enceinte : en 5 s, … trames de silence, … sautées ; liaison Bluetooth bloquée | son non reçu de la radio
bt       enceinte : son interrompu … ms, son retard est à mesurer de nouveau
bt       enceinte : débit du son réduit, la radio du module est partagée (bitpool 35)
wifi     radio du module : le Bluetooth d'abord (un téléphone joue)
bt       synchro par les micros du module : essai 1, silence depuis … ms, bip de l'enceinte attendu de … à … ms
micro    écoute … ms, bip de 20 ms, analyse … ms, micro … : OK, retard … ms
```

Ce qu'elles diront : « son non reçu de la radio » doit avoir disparu (c'était la liaison) ; s'il reste des
« liaison Bluetooth bloquée » et des « coupure de … ms », c'est la radio du module qui manque de temps
d'antenne, et la suite sera de ce côté-là. Et à l'oreille : après une coupure, le poste et l'enceinte
doivent rester ensemble, sans attendre la mesure suivante.

## Bancs

`make -C tests/btveille` (scénario 9, et `test_son` : la vraie liaison avec la vraie conversion ; `make avant` :
les mêmes avec la liaison de la radio 0.19.2), `tests/btaudio` (nouveau), `tests/btspk` (blocages rattrapés),
`tests/duo`, `tests/micro`, `tests/btduo` (deux scénarios de plus : débit, son interrompu).
