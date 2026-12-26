# Radio 0.17.1 : la station s'accroche au premier essai

26 décembre 2026. Radio seule ; le module reste en 0.16.0.

**Rien de ceci n'a tourné sur le poste.** La cause est lue dans son journal ; la correction a été essayée
sur ordinateur, face à un récepteur simulé qui se comporte comme dans ce journal.

## Le défaut

Journal du 26/12, radio 0.17.0, entre 22:42 et 22:49 :

| Moment | Ce que fait la radio | Résultat |
|---|---|---|
| 22:42:43 | mise en marche, France Inter (8B) : 21 ordres d'accord | « non verrouillé » à chaque fois |
| 22:43:10 | écoute lancée sans ordre | du son en 1,9 s |
| 22:43:19 | France Culture, même multiplex : 21 ordres d'accord | « non verrouillé » à chaque fois, 32 s de silence |
| 22:43:50 | écoute lancée sans ordre | du son en 1,9 s, puis 8 136 trames sans une fausse |

Le signal était là : pendant ces essais manqués, le tuner lisait le plus souvent de 60 à 100 (0 = parfait,
8000 = rien). **La réponse du récepteur à l'ordre d'accord n'est pas fiable** : il répond « non » alors qu'il
est calé. Et il ne livre rien tant qu'on ne lui a pas demandé d'écoute. La radio croyait la réponse, attendait
des données que personne n'avait demandées, puis redonnait dix ordres. L'écoute directe, ajoutée dans la
0.16.3 pour voir, n'arrivait qu'au quatrième essai.

L'antenne et la fréquence des bus n'y sont pour rien dans ces deux cas.

## Ce qui change

- **Chaque essai finit par une écoute**, quoi qu'ait répondu l'ordre. Ce sont les données reçues qui disent si
  le récepteur est calé.
- **Autre station du même multiplex : plus d'ordre d'accord.** Le récepteur est déjà sur la bonne fréquence,
  la radio change seulement de sous-canal.
- **Une commande est prise entre deux ordres.** Choisir une autre station pendant l'accord pouvait attendre
  jusqu'à dix secondes.
- **Recherche des stations et remise à l'heure de nuit** : même méthode. Un canal où le tuner voit un signal
  n'est plus écarté sur la seule réponse à l'ordre. Cela peut faire réapparaître des multiplex manquants ;
  rien ne le garantit : sur un canal inconnu, on ne sait pas si l'écoute suffit au récepteur.
- **Récepteur perdu pendant l'écoute** : après sa relance, un ordre manqué laissait la radio muette sans autre
  essai. Elle reprend maintenant l'accord depuis le début.

## Essais

`make -C tests/accord` : 424 contrôles, plus 9 pour la relance et 4 pour la remise à l'heure. Délai avant le son :

| Récepteur simulé | 0.17.0 | 0.17.1 |
|---|---|---|
| Calé, mais répond « non » (le cas du journal) | 30,7 s (30,6 s sur le poste) | 3,0 s |
| Puis autre station du même multiplex | — (32,6 s sur le poste) | 2,0 s |
| Répond « oui » du premier coup | 1,1 s | 1,1 s |
| Supposé : l'écoute ne cale jamais, un ordre sur cinq réussit | 5,4 s | 17,4 s |

La dernière ligne est le prix de la méthode si le récepteur se comportait autrement que dans le journal.
Rien ne l'a montré jusqu'ici. Aussi : `tests/veille` (2475 contrôles), simulateur (4 sur 4).

## À regarder sur le poste

1. Passer de France Inter à France Culture, puis à FIP : le son devrait venir en deux secondes environ.
2. Éteindre, rallumer : trois à quatre secondes après que le récepteur est prêt.
3. Dans le journal, la ligne « réception … : verrouillé au 1er essai (façon, durée) … N FIB lus ». **N ne doit
   pas être nul** : le FIC porte l'heure et la liste des stations, et l'on ne sait pas encore s'il arrive
   quand l'ordre a répondu « non ».
4. Lancer une recherche des stations : les lignes « scan : 8C : signal vu, calé / non calé » disent ce qu'il
   en est des multiplex manquants.
