# Radio 0.19.0, module 0.18.0 : l'enceinte synchronisée par les micros du poste

27 décembre 2026. Les deux vont ensemble : installez la radio et le module. Rien de ceci n'a encore tourné sur
le poste : voir « Ce qui reste à vérifier ».

## Pourquoi

Une enceinte bien réglée ne l'est plus à l'allumage suivant : le temps qu'elle met à jouer change d'une connexion
à l'autre. Le régler une fois pour toutes, à l'oreille ou au téléphone, ne peut donc pas suffire.

La carte du module (ESP32-Audio-Kit) porte deux micros, que le poste laissait éteints. Ils servent maintenant à
mesurer ce retard, sans téléphone, **à chaque connexion de l'enceinte**.

## Ce qui change

### À chaque connexion de l'enceinte

Trois secondes après que l'enceinte s'est mise à jouer avec le poste :

1. le son se coupe ;
2. un bip de 80 ms part au même instant dans le poste (très bas : les micros sont dans la même caisse) et dans
   l'enceinte ;
3. les micros entendent celui du poste aussitôt, celui de l'enceinte après son retard : l'écart est le retard à
   donner au poste ;
4. le son reprend, le poste retardé d'autant.

L'écran affiche « Synchronisation de l'enceinte… ».

- **La coupure dure un tiers de seconde** pour une enceinte déjà mesurée : le poste n'attend son bip qu'autour de
  son retard habituel (de 120 ms avant à 180 ms après). Le son reprend dès que ce bip est passé, sans attendre le
  résultat : chacun ne rejoue qu'après son propre retard, ce qui laisse le temps au bip d'arriver.
- La première fois, ou s'il ne trouve pas le bip là où il l'attend, le poste écoute jusqu'à une seconde : la
  coupure dure alors une seconde environ. Ce second essai vient une seconde et demie après le premier.
- Le résultat arrive une demi-seconde environ après la reprise. Si le retard a changé, le poste se recale à ce
  moment-là : un léger accroc dans le poste seul, d'autant plus petit que le retard a peu changé.
- Si la mesure échoue, le retard gardé reste en service et l'écran le dit une fois. Rien n'est redemandé avant
  la connexion suivante.
- Elle ne se fait pas tant que rien ne joue (station qui s'accroche encore, pause, sourdine), pendant un réveil ou
  un minuteur, en veille, volume à zéro, sur une station qui n'est pas à 48 kHz, ni quand le poste se tait
  (« Le poste se tait »). Elle attend, et vient trois secondes après que c'est redevenu possible : une enceinte
  reliée pendant que le DAB s'accroche est mesurée trois secondes après le retour du son.
- Le niveau des deux bips se règle seul, d'une fois sur l'autre : celui du poste pour arriver à −30 dB au micro,
  celui de l'enceinte pour être juste assez net. Aucun ne dépasse de plus de 6 dB le niveau où son côté joue le
  programme : à bas volume, la nuit, ils restent discrets, quitte à ne pas être entendus ; un bip retenu ainsi
  n'est jamais monté pour la fois suivante.
- Un bip trop fort pour les micros n'empêche pas la mesure (l'écrêtage ne déplace pas l'instant où il est
  reconnu) : il est baissé de 12 dB pour la fois suivante.

### Le réglage guidé

Réglages › Bluetooth › « Haut-parleur du poste », touche **« Réglage automatique »** :

1. posez l'enceinte allumée devant le poste, à un mètre au plus ;
2. touchez « Régler » : le poste fait deux mesures, ou plus, jusqu'à ce que deux de suite tombent d'accord à 3 ms
   près (cinq au plus). S'il n'y arrive pas, il remet le retard d'avant ;
3. remettez l'enceinte à sa place et réglez, dans la même fenêtre, le volume de l'un par rapport à l'autre.

Si le poste se taisait quand l'enceinte joue, « Régler » le fait jouer avec elle.

L'interrupteur **« Refaire la mesure à chaque connexion »** est en service d'origine. Retiré, le poste garde le
retard du dernier réglage.

### Ce que les micros ne règlent pas

**Les volumes.** Des micros enfermés dans le poste, à dix centimètres de son haut-parleur, n'entendent pas ce
qu'on entend dans la pièce. L'équilibre reste à faire à l'oreille (les deux curseurs, les bips d'essai) ou au
téléphone, comme avant. La mesure au téléphone et le réglage à la main ne changent pas.

La mesure se fait à l'endroit du poste et non à celui où l'on écoute : le trajet du son de l'enceinte jusqu'au
poste s'y ajoute, 3 ms par mètre. Enceinte à 4 m du poste, auditeur à mi-chemin : une dizaine de millisecondes
d'écart entre les deux, moins qu'il n'en faut pour entendre un écho. Suite possible si cela gêne : garder pour
chaque enceinte l'écart entre la mesure au téléphone, faite là où l'on écoute, et celle des micros, et l'ajouter
à chaque connexion.

## Ce qui reste à vérifier sur le poste

1. **Les micros de la carte.** D'après les schémas ils sont sur les entrées 1 du codec, mais certaines cartes
   demandent deux condensateurs, ou sont câblées sur les entrées 2. Le module écoute les deux à la fois : la voie
   gauche sur l'entrée 1, la droite sur l'entrée 2 ; l'un des micros s'entend donc dans les deux cas. Le journal
   dit lequel a servi (« micro gauche (entrée 1) »). Si aucun ne donne rien, il dira « les micros n'ont rien
   donné » ou « bip du poste pas entendu ».
2. **Ce qu'ils entendent de l'enceinte**, enfermés dans la caisse. Sur ordinateur, un bip encore 4 dB plus faible
   que le bruit se retrouve à 0,1 ms près ; rien ne dit ce que la caisse en laisse passer.
3. **Le temps que l'enceinte met à se poser** après sa connexion. Trois secondes sont une estimation. Si le son
   se décale dans la minute qui suit, il faudra attendre davantage.
4. **Le temps de calcul du module**, écrit au journal (« analyse … ms »). Plus il est long, plus le recalage du
   poste arrive tard après la reprise.

### Ce qu'il faut m'envoyer

Le journal du poste après deux ou trois connexions de l'enceinte, et après un réglage guidé. Les lignes utiles :

```
bt     synchro par les micros du module : essai 1, bip de l'enceinte attendu de 220 à 520 ms après celui du poste
micro  écoute de 960 ms, micro gauche (entrée 1) : OK, retard 337,1 ms, poste -25,1 dB (ressemblance 784), enceinte -45,1 dB (912), fond -79,9 dB, crête -3, bip du poste à 109 ms, analyse 143 ms
bt     synchro par les micros du module : enceinte 337 ms après le poste ; bips joués à -300 et -200 dixièmes de dB, entendus à …
bt     poste et enceinte, synchronisés par les micros du module : poste retardé de 337 ms (350 avant)
```

« Ressemblance » va de 0 à 1000 : 1000 pour un bip seul, 100 pour du bruit, 300 au moins pour être retenu.

En cas d'échec, la page du poste donne ce que les micros ont entendu : section « Enceinte », **« Garder la
dernière écoute du poste »** (fichier WAV, deux voies, une par micro). Elle s'efface à l'extinction du module.

## Comment c'est fait

| Partie | Fichier |
|---|---|
| Réveil du codec ES8388, son entrée seule, puis remise en veille | `esp32/main/board.c` |
| Enregistrement des micros (I2S, 16 kHz), messages `MIC`, son perdu détecté, dernière écoute gardée | `esp32/main/micro.c` |
| Recherche des deux bips par corrélation, jugée par ressemblance | `esp32/main/ecoute.c` |
| `GET /micro.wav`, touche dans la page | `esp32/main/update.c`, `esp32/main/page.html` |
| Bip éclair : coupure, poste coupé après son retard, les deux balayages, reprise | `firmware/App/audio/audio_out.c`, `bips.c` |
| Déroulement : attente, demande, bip, résultat, second essai, niveaux | `firmware/App/bt/duoctl.c` |
| Niveau du bip gardé par enceinte, et celui du poste | `firmware/App/storage/spkprof.c`, `settings.h` |
| Fenêtre « Réglage automatique » | `firmware/App/ui/ui_duo.c` |

Les micros ne sont en service que le temps d'une écoute : le codec est réveillé (0,3 s), enregistré, rendormi, et
son horloge s'arrête. Le reste du temps la carte consomme et rayonne comme avant.

Le bip du poste ne passe pas par son retard, celui de l'enceinte part au même échantillon : l'écart entendu est
donc le retard à donner, tel quel. Le poste est coupé à sa sortie le temps que son retard finisse de rendre le
programme d'avant la coupure ; sans cela ce programme couvrirait les deux bips, pour des micros enfermés avec lui.
Comme il ne rejoue qu'après son retard, celui-ci peut être corrigé avant qu'il reprenne.

Les réglages gardés ne changent pas de taille : le niveau du bip d'une enceinte tient dans l'octet « mesurée » de
son profil, celui du poste et l'interrupteur dans l'octet de réserve des réglages. Une radio plus ancienne,
remise par un retour en arrière, les relit sans erreur ; elle affichera seulement « mesuré au micro » pour une
enceinte que les micros du module ont mesurée.

Mémoire du module : 184 octets de mémoire interne de plus en permanence ; pendant une écoute, 5 Ko pour sa tâche
et 6 Ko pour le pilote I2S, rendus à la fin ; le reste (370 Ko au plus) en mémoire externe, sans repli sur
l'interne. S'il reste moins de 24 Ko de mémoire interne (Wi-Fi, replay et page ouverts en même temps), le module
refuse l'écoute et l'écrit au journal, avec ce qu'il restait : le Bluetooth et le Wi-Fi passent avant. Si la
tâche d'écoute prend du retard et que du son se perd, l'écoute est rejetée et refaite, plutôt que de donner un
retard faux.

## Essais

Sur ordinateur seulement. Une relecture indépendante du code a trouvé, et j'ai corrigé : un bip de l'enceinte trop
fort faisait baisser celui du poste ; le bip du poste montait sans limite d'une fois sur l'autre ; un réglage guidé
manqué laissait un retard non confirmé ; une station qui n'est pas à 48 kHz faisait manquer la mesure au lieu de
la faire attendre ; un trou dans l'enregistrement serait passé inaperçu. La session qui a écrit la mesure au
téléphone l'a relue ensuite : une enceinte reliée pendant que la station s'accroche perdait sa mesure pour toute la
connexion (bips joués à volume nul) ; corrigé, la mesure attend le son.

- `make -C tests/micro` : l'analyse du module sur des scènes fabriquées avec les vrais balayages de la radio
  (programme encore audible au début, échos de la caisse et de la pièce, bruit, ronflement, micro saturé, enceinte
  qui ne monte pas dans l'aigu). Retard retrouvé à 0,1 ms près de 130 à 1000 ms ; 300 écoutes sans enceinte, aucun
  faux retard.
- `make -C tests/duo` : le bip éclair dans la vraie sortie audio, bloc par bloc (rien du programme d'avant ne sort
  du poste, même quand le retard change pendant l'écoute) ; le déroulement complet face à un faux module (premier
  essai, second essai, échecs, abandon, réveil qui sonne pendant le bip, module trop ancien, bips saturés, bas
  volume, station à 32 kHz, niveaux gardés, retard remis après un réglage guidé manqué).
- `make -C tests/codec` : réveil et remise en veille du codec face à un codec simulé.
- `tests/pageqemu` : le fichier de la dernière écoute, donné par le vrai serveur du module.
- Simulateur : la fenêtre « Réglage automatique », du premier bip au résultat.

## Choix faits sans vous

- La mesure d'office **remplace** le retard gardé pour cette enceinte, même s'il venait du téléphone : c'est le
  but, puisqu'il change à chaque connexion. Les volumes mesurés au téléphone, eux, ne bougent pas.
- Un seul bip à la connexion, pour la coupure la plus courte. Le réglage guidé, lui, en compare deux.
- Trois secondes d'attente après la connexion.
- Le son reprend sans attendre le résultat (coupure d'un tiers de seconde), au prix d'un léger accroc dans le
  poste quand le retard a changé. Attendre le résultat éviterait l'accroc, mais doublerait la coupure.
- Bip de l'enceinte limité à 6 dB au-dessus de son niveau d'écoute, et pas de second essai quand cette limite
  l'a retenu.
- Pas de mesure quand le poste se tait pendant que l'enceinte joue : il n'y a rien à accorder.
- Une station qui n'est pas à 48 kHz (rare, DAB ancien) : pas de mesure, comme pour les bips au téléphone.
