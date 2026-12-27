# Radio 0.19.2 : l'écran change de vue dans le noir, l'heure paraît et s'éteint en fondu

27 décembre 2026. La radio seule change ; le module reste en 0.18.1. Tout ce qu'apportaient les 0.19.0 et
0.19.1 est compris.

## Ce qui change

### À l'extinction, plus de bascule sur l'heure

Jusqu'ici, éteindre le poste affichait l'heure tout de suite, pendant que l'éclairage descendait. Maintenant :

1. l'éclairage descend jusqu'au noir sur la vue de la radio, telle qu'elle était ;
2. la vue change dans le noir ;
3. si l'heure doit rester affichée (réglage « l'heure reste affichée »), elle monte en fondu. Avec le réglage
   « l'écran s'éteint », l'écran reste noir : l'heure ne se montre pas.

Un peu plus d'une demi-seconde pour descendre, un court instant de noir, puis la montée. Le son, lui, descend
en même temps, comme depuis la 0.18.3.

### À l'allumage, de même

L'heure descend au noir, puis la vue de la radio monte. Depuis l'écran éteint, la vue de la radio monte
directement. C'est vrai aussi quand le poste s'allume parce qu'on choisit une station, en veille, dans la liste
ou depuis la page du poste ; le son y monte alors en douceur, comme au bouton.

### Après un réveil

Le réveil arrêté ou remis à plus tard, son écran descend au noir, puis l'heure monte. Le son, lui, s'arrête
tout de suite. Pendant cette demi-seconde l'écran du réveil est encore visible, mais ses boutons ne font plus
rien : un appui sur « Arrêter » juste après « Rappel » n'annule pas le rappel, le réveil sonnera de nouveau.

### L'heure montrée un instant s'allume et s'éteint en fondu

Avec le réglage « l'écran s'éteint » et « le toucher montre l'heure » : l'heure monte par paliers au toucher
(elle sautait à son niveau), reste six secondes, puis descend par paliers avant que l'écran s'endorme (il se
coupait d'un coup). De même quand l'écran s'endort après être resté allumé pour une autre raison.

### Ce qui ne change pas

- Un réveil qui sonne affiche son écran tout de suite, sans passer par le noir, même s'il tombe pendant une
  extinction.
- Éteindre puis rallumer aussitôt (ou l'inverse) : on revient à la vue qui était restée à l'écran, sans passer
  par l'autre. Un menu resté ouvert se referme quand même.
- Le réglage de l'éclairage répond toujours tout de suite sous le doigt.
- En veille à l'heure affichée, une fois le poste en basse consommation, les changements d'éclairage (passage
  au niveau de nuit) se font d'un coup, comme avant.

## Comment c'est fait

| Partie | Fichier |
|---|---|
| La vue affichée, en retard sur le mode le temps du passage par le noir (`app_view_mode`) | `firmware/App/app/app.c` |
| L'écran suit cette vue | `firmware/App/ui/ui.c` |
| Avant d'endormir la dalle, attendre que l'éclairage soit descendu (une seconde au plus) | `firmware/App/power/power.c` |

Le mode du poste, lui, change tout de suite : le son, la télécommande de la page et les réveils ne dépendent pas
de ce fondu. L'attente avant le sommeil de la dalle est bornée à une seconde, et placée avant l'arrêt du module
sans fil : un toucher pendant le fondu annule la veille sans que le module ait à redémarrer.

## Essais

Sur ordinateur seulement :

- logique de l'application (`sim`, `ctest`) : allumage et extinction dans les deux réglages de veille, la vue qui
  ne change que dans le noir, jamais de niveau où la dalle s'éteindrait d'elle-même, extinction puis rallumage
  pendant la descente, réveil pendant la descente et réveil arrêté, station choisie en veille, heure montrée un
  instant ;
- l'interface dans le simulateur : « Radio » touché en veille, l'heure est encore à l'écran un quart de seconde
  après alors que le poste est déjà en marche, puis la vue de la radio ;
- `tests/veille` (le vrai `power.c`) : la dalle n'est endormie qu'une fois l'éclairage à zéro, elle l'est quand
  même au bout d'une seconde si le fondu ne finit pas, un toucher pendant le fondu annule la veille, et rien de
  tout cela quand l'heure doit rester affichée ;
- deux relectures indépendantes. La première : deux défauts mineurs corrigés (un menu resté ouvert sur un écran
  qui s'éteint, des paliers d'éclairage qui restaient permis en basse consommation), et sept trous dans les
  essais, comblés. La seconde a trouvé un défaut sérieux, corrigé avant publication : « Rappel », puis
  « Arrêter » touché sur l'écran du réveil en train de s'éteindre, et le rappel était perdu sans rien dire ;
  un essai le couvre maintenant (appui 100, 300 et 500 ms après le rappel : le réveil sonne de nouveau). Chaque
  correction a été vérifiée en la retirant exprès : l'essai échoue sans elle ;
- tous les bancs du dépôt, simulateur, construction de la radio.

**Pas encore essayé sur le poste.** À regarder en premier : qu'aucune image de l'ancienne vue ne reparaisse un
instant quand l'éclairage remonte, et la durée du noir entre les deux vues (un dixième de seconde).
