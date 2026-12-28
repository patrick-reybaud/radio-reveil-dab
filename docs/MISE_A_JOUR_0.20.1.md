# Radio 0.20.1 : l'enceinte ne joue rien avant sa synchronisation

28 décembre 2026. La radio seule change ; le module reste en 0.19.0. Rien de ceci n'a encore tourné sur le
poste : voir « Ce qui est établi, ce qui ne l'est pas ».

## Le constat

À l'appairage de l'enceinte Bluetooth, un son très grave en sort. Et elle joue le programme avant que sa
synchronisation avec le poste soit faite.

## D'où venait le son grave

Il était voulu. Depuis la radio 0.18.2, pendant les silences d'une mesure, le poste envoie à l'enceinte un
son de 120 Hz très faible (−40 dB sous le plein niveau) : beaucoup d'enceintes coupent leur ampli dès
qu'elles ne reçoivent plus rien, et avalent alors le début du son suivant, ici un bip de 20 ms. C'était une
précaution : rien ne prouve que cette enceinte-ci en a besoin.

Deux choses l'ont rendu audible avec la 0.20.0 : le silence de la mesure est passé d'un tiers de seconde à
deux ou trois secondes, et le module règle l'enceinte à son propre volume maximal.

## Ce qui change

- **Le son qui tient l'enceinte éveillée ne s'entend plus.** C'est maintenant un 30 Hz au même niveau, qui
  monte et descend en fondu. Une petite enceinte ne rend pas cette fréquence, et l'oreille ne l'entend
  qu'au-dessus de 60 dB SPL, bien plus que ce qu'une enceinte en donne à ce niveau.
- **Le 120 Hz ne revient qu'en recours** : quand le bip de l'enceinte n'a pas été entendu à un essai, il la
  tient éveillée pour l'essai suivant, au cas où elle dormait malgré le 30 Hz. C'est le seul cas où un son
  grave s'entend encore.
- **L'enceinte ne reçoit rien d'autre que les bips tant que son retard n'est pas mesuré.** De sa connexion à
  la fin de sa première mesure : ni le programme, ni les signaux du poste. Le poste, lui, joue comme
  d'habitude pendant trois secondes, puis vient le silence de la mesure, le bip, et les deux reprennent
  ensemble, le retard déjà corrigé. Comptez cinq à six secondes entre la connexion et le son dans l'enceinte.
- **Elle joue quand même, avec le retard gardé**, quand la mesure ne peut pas se faire bientôt :
  - le poste se tait (réglage « le poste se tait », volume à zéro ou sous le seuil où son ampli est coupé) :
    elle joue seule, il n'y a rien à accorder ;
  - un réveil ou un minuteur sonne : il doit s'entendre partout ;
  - la station n'est pas à 48 kHz ;
  - la mesure a manqué, a été abandonnée à l'écran, ou le réglage « Refaire à chaque connexion » est éteint.
- **Garde-fou** : si le poste a joué 45 secondes sans elle depuis la connexion (en une fois, ou par morceaux
  entre des pauses), le son lui est rendu, et la mesure se fera sans la faire taire d'avance.
- Une mesure refaite plus tard (après une interruption du son, ou demandée à l'écran) ne la fait taire que
  le temps de son silence, comme avant.

Quand l'obstacle disparaît (on passe à une station à 48 kHz, on remonte le volume, le réveil est arrêté),
l'enceinte se tait jusqu'à sa mesure : c'est la règle, « rien avant la synchronisation », appliquée aussi là.

## Ce qui est établi, ce qui ne l'est pas

Établi, sur le Mac : la radio se construit sans avertissement ; les 26 bancs et les quatre essais du
simulateur passent ; chaque correction a été retirée exprès, et le banc l'a vu à chaque fois (20 retraits).

Pas établi :

- que cette enceinte a besoin d'être tenue éveillée, ni que le 30 Hz y suffit si c'est le cas. Le journal le
  dira : « essai 1 manqué, bip de l'enceinte pas entendu », suivi d'un second essai réussi avec « le son
  grave qui s'entend », voudrait dire qu'elle s'endort et que le 30 Hz ne la retient pas ;
- que le 30 Hz ne s'entend vraiment pas dans cette enceinte. S'il s'entend, dites-le : il peut être baissé.

## Relecture

Une relecture par une autre session, avant de poser cette version, a trouvé un défaut, corrigé : une
interruption du son signalée par le module pendant la première mesure, suivie d'une pause, renvoyait cette
mesure à deux minutes de là, et l'enceinte restait muette jusqu'au garde-fou. Elle a aussi rejoué 4000 suites
d'événements au hasard sans trouver d'enceinte restée muette pendant que le poste joue, et suggéré que le
garde-fou compte le temps cumulé : fait.

## Choix faits sans vous, à confirmer

- Le 120 Hz audible revient à l'essai qui suit un bip de l'enceinte pas entendu. Sans lui, une enceinte qui
  s'endort ne serait jamais mesurée ; si vous préférez qu'il ne revienne jamais, c'est une ligne à retirer.
- Un réveil ou un minuteur passe dans l'enceinte même si elle attend sa mesure.
- L'enceinte se tait quelques secondes quand une mesure devient possible après coup (voir plus haut).
- Le garde-fou à 45 secondes.

## Ce qu'il faut m'envoyer

Le journal après une connexion de l'enceinte, poste en train de jouer. Lignes utiles :

```
bt  enceinte : rien d'autre que les bips tant que son retard n'est pas mesuré
bt  synchro par les micros du module : essai 1, silence depuis … ms, bip de l'enceinte attendu de … à … ms
bt  poste et enceinte, synchronisés par les micros du module : poste retardé de … ms (… avant)
bt  enceinte : le son lui est rendu
```

Et, si quelque chose cloche :

```
bt  synchro par les micros du module : essai 1 manqué, bip de l'enceinte pas entendu ; … enceinte tenue éveillée par le son grave qui s'entend
bt  enceinte : le poste a joué 45 s sans elle et sa mesure n'est pas faite, le son lui est rendu
```

## Fichiers

| Quoi | Où |
|---|---|
| Son qui tient l'enceinte éveillée (30 Hz, recours à 120 Hz) | `firmware/App/audio/bips.c`, `bips.h` |
| Enceinte tenue muette, fondus du son de maintien | `firmware/App/audio/audio_out.c` (`audio_out_tap_hold`, `audio_out_hold_loud`) |
| Quand elle attend, quand elle joue quand même, garde-fou | `firmware/App/bt/duoctl.c` (`hold_update`) |
| Bancs | `tests/duo/test_duoctl.c`, `test_sortie.c`, `test_bips.c` |
