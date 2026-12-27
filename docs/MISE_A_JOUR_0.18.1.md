# Radio 0.18.1, module 0.17.1 : écran tactile, enceinte à son plein volume, bips forts

27 décembre 2026. Les deux vont ensemble : installez la radio et le module.

**Si l'écran tactile ne répond plus, débranchez le poste et rebranchez-le** : il revient, et la mise à jour peut
s'installer depuis l'écran.

## Ce qui change

### L'écran tactile ne se bloque plus

Le tactile s'est arrêté après le lancement d'une mesure depuis le téléphone. La cause la plus probable : la radio
calculait les bips à ce moment-là, 41 ms pendant lesquelles l'écran attendait. Tombée au milieu d'une lecture du
tactile, cette attente laissait la liaison avec lui coupée jusqu'à l'arrêt du poste. L'essai sur ordinateur, avec
le vrai pilote du fabricant, donne exactement cette panne ; rien ne prouve encore que c'est elle qui a eu lieu.

- Les deux longs calculs (bips, et conversion du son pour l'enceinte) se font au démarrage du poste.
- Quelle que soit la cause, la radio remet cette liaison en marche à la lecture suivante, sans qu'on le voie.
- Le journal le note, et dit aussi si le tactile ne répond plus, ou s'il croit un doigt posé en permanence.

### L'enceinte à son plein volume

Beaucoup d'enceintes sans bouton de volume attendent que l'appareil qui les commande le règle. Le poste ne le
faisait pas : elles restaient à leur volume de départ. Il leur demande maintenant leur maximum, une fois à chaque
connexion. La page, section « Enceinte », dit si c'est fait ou si l'enceinte ne se laisse pas régler.

- « 0 dB » (ou « entier » dans la page) veut dire que l'enceinte suit le volume du poste sans être baissée, pas
  qu'elle joue au plus fort. Pour cela, montez le volume du poste. Il s'arrête au volume maximal choisi dans les
  Réglages, 90 d'origine, soit 5 dB sous le plein volume : 100 donne tout.
- L'enceinte jouera donc plus fort qu'avant au même réglage : commencez bas la première fois.
- Quand elle joue seule, le bas de la course descend plus bas, pour la nuit.

### La mesure avec le téléphone

- Les bips sont forts, où que soit le volume d'écoute (au plus le volume maximal réglé). Ils suivaient ce volume,
  et le micro ne les entendait sans doute pas assez.
- La page montre les deux parties pendant l'écoute : **synchronisation** (les deux ensemble), puis **volumes** (le
  poste seul, l'enceinte seule). Six mesures au lieu de cinq, une demi-minute.
- Le résultat les donne séparément : le retard mesuré et celui appliqué, puis l'écart de volume et ce qui est
  baissé. Si la mesure échoue, la page dit que rien n'a été réglé, et pourquoi.
- L'écran du téléphone reste allumé pendant l'écoute.
- Un retard qui change en cours de mesure est mieux reconnu, et refusé.
- Des bips trop forts pour le micro : le retard est réglé, pas les volumes, et la page demande d'éloigner le
  téléphone.

### Au journal du poste

Le résultat chiffré de chaque mesure, réussie ou non ; pourquoi la liaison avec l'enceinte est tombée ; et, quand
le son manque, si c'est la liaison Bluetooth ou le son de la radio qui n'arrivait pas.

## Comment c'est fait

| Partie | Fichier |
|---|---|
| Remise en marche du bus I2C du tactile et du codec | `firmware/App/drivers/i2c_bus.c` |
| Lecture du tactile, pannes au journal | `firmware/App/drivers/touch.c` |
| Volume et ampli des bips, courbe de l'enceinte à son maximum | `firmware/App/audio/audio_out.c` |
| Volume propre de l'enceinte (AVRCP, « volume absolu ») | `esp32/main/bt.c` |
| Bilan des mesures (`BILAN …`) | `esp32/main/synchro.c` |

## Essais

Sur ordinateur seulement :

- `tests/i2c` : le vrai pilote I2C de ST face à un bus simulé, interrompu à chaque instant d'une lecture.
- `tests/btduo` : le vrai AVRCP de BTstack face à des enceintes simulées, qui acceptent le volume, le refusent, ne
  répondent pas, n'ont pas la commande, l'ouvrent elles-mêmes, ou s'éteignent au milieu.
- `tests/duo` : volume des bips, ampli allumé sous son seuil, courbes de l'enceinte.
- `tests/page` : 46 enregistrements fabriqués, dont une enceinte qui saute des cycles et un micro saturé ;
  `navigateur.js` : la mesure entière dans Chrome.
- `tests/pageqemu` : le vrai serveur sur un ESP32 émulé.

**Pas encore essayé sur le poste.** À vérifier en premier : l'enceinte KALLSUP accepte-t-elle qu'on règle son
volume, et la mesure aboutit-elle. Dans les deux cas, le journal le dit.
