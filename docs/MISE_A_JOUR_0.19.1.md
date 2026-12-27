# Radio 0.19.1, module 0.18.1 : la mesure par les micros ne hache plus le son

27 décembre 2026. Les deux vont ensemble : installez la radio et le module.

## Ce qui n'allait pas en 0.19.0

Essai sur le poste le 27/12 à 18:41 : le son de l'enceinte crépitait pendant la mesure, et le réglage guidé
n'a jamais abouti. Le journal montre pourquoi :

- les micros marchent : sur cette carte, c'est celui de l'entrée 2 qui entend, nettement (bips à −30 dB environ) ;
- mais le module mettait **environ deux secondes par micro** à analyser l'écoute, et en analysait deux à chaque
  fois. Ce calcul (de grandes transformées de Fourier) se faisait dans la mémoire externe, que le Bluetooth
  partage : pendant ce temps, l'enceinte recevait des trous et des sauts de son (« 17885 trames de silence,
  22190 sautées »). C'est le crépitement ;
- et ces trous déplaçaient le retard qu'on cherchait à mesurer : 809, 516, 805, 693, 710 ms d'une mesure à
  l'autre. Le réglage guidé, qui attend deux mesures d'accord, a fini par renoncer.

## Ce qui change

- **Analyse réécrite.** La bande des bips est ramenée autour de zéro et réduite à 4000 échantillons par
  seconde avant la recherche. Le calcul est environ cent fois plus court, et il lit le son dans l'ordre, ce
  que la mémoire externe sert sans gêner le Bluetooth. Même justesse sur le banc d'essai : retard retrouvé au
  dixième de milliseconde, aucun faux retard sur 300 écoutes sans enceinte.
- **Un seul micro analysé** dans le cas ordinaire : celui qui a entendu la fois précédente, l'autre seulement
  s'il n'entend rien.
- **Codec laissé 0,5 s à se poser** avant l'écoute, au lieu de 0,3 s : la toute première écoute n'entendait rien.
- **Réglage guidé** : deux mesures sont « d'accord » à 8 ms près (3 ms avant), bien en dessous de ce que l'oreille
  sépare.
- **Journal** : la ligne du module dit le temps de calcul, et combien de son l'enceinte a perdu pendant l'écoute
  et pendant le calcul, séparément. Si le crépitement revenait, on saurait laquelle des deux en est la cause.

## Ce qu'il faut m'envoyer

Le journal après une connexion de l'enceinte et un réglage guidé. Lignes utiles :

```
micro  écoute 1440 ms, analyse … ms, micro droit (entrée 2) : OK, retard …
micro    enceinte pendant l'écoute : … trames de silence, … sautées ; pendant l'analyse : …
```

Le temps d'analyse attendu est de l'ordre de 0,1 à 0,3 s ; les trames perdues, zéro.
