# Écran principal et effets sur la radio

19 décembre 2026, pour la radio 0.8.0. Deux choses : l'écran principal réarrangé, et une fenêtre
« Effets » qui fait de la radio en direct une bande qu'on manipule, dans l'esprit du TP-7 de
teenage engineering.

**Rien de tout cela n'a tourné sur une carte.** Le micrologiciel compile. Deux programmes d'essai
passent sur Mac (`make -C tests/effets`) : le moteur d'effets (23 550 vérifications) et la tâche
audio de la radio elle-même, dont le texte est extrait de `radio.c` et tourne face à une horloge,
une sortie son et un émetteur simulés (118 vérifications). L'écran a été vérifié dans le
simulateur, où la radio s'entend maintenant avec ses effets. Une relecture indépendante a été
faite, ses huit remarques corrigées (voir plus bas). Ce qui reste à vérifier sur le poste est listé
à la fin.

## L'écran principal

![écran principal](../sim/screenshots/radio.png)

- **Trois touches à droite de « • EN DIRECT »** : retour de 10 s, pause, avance de 10 s.
  - **Retour de 10 s** : pour réécouter ce qu'on a mal entendu. Chaque appui recule de 10 s de plus,
    tant que la mémoire du différé en contient (24 minutes au plus).
  - **Pause** : la touche passe à l'ambre et son symbole clignote une fois par seconde. Un second
    appui reprend l'écoute là où elle s'est arrêtée.
  - **Avance de 10 s** : grisée en direct, puisqu'il n'y a rien devant.
  - Dès qu'on est en retard, le texte devient le retard (« −00:10 »), une petite barre montre où
    l'on en est dans ce qui est gardé, et « DIRECT » apparaît au bout de la ligne.
- **Barre du bas** : « Effets » à la place de « Pause », puis Stations, **Réveils et Minuteur côte à
  côte**, Réglages. Quand un effet est en route, le bouton « Effets » passe à l'ambre et dit lequel
  (« Ambient », « Boucle », « Envers », « ×0,80 »).
- **Replay** : la pause, qui était dans la barre du bas, est maintenant entre « −10 s » et
  « +10 s » (30 s jusqu'à la radio 0.9.0), à la place des stations. Les trois touches du direct n'y
  sont pas affichées.
- Le bouton « Replay » de la ligne du direct a pris le symbole de liste, pour ne pas être confondu
  avec le retour de 10 s.

## La fenêtre « Effets »

![fenêtre des effets](../sim/screenshots/fx.png)

| Commande | Ce qu'elle fait |
|---|---|
| **Disque** | Il tourne avec la bande (33 tours ⅓ : un tour = 1,8 s de son). Le doigt posé dessus arrête le son ; en tournant, la bande suit le doigt, en avant comme en arrière : c'est le scratch. Le doigt peut sortir du disque sans le lâcher. Doigt levé, la lecture repart. |
| **Vitesse** | De ×0,5 à ×2, avec un cran à ×1. La hauteur du son suit la vitesse, comme sur une bande ; le changement se fait avec l'inertie d'un moteur. « ×1 » y revient d'un appui. |
| **Boucle** | ¼ s, ½ s, 1 s, 2 s ou 4 s : les dernières secondes entendues tournent sans fin. Un appui sur une autre longueur la change à la volée en gardant la même fin ; un second appui sur la même la relâche, et la radio reprend juste après la boucle. |
| **À l'envers** | La bande est relue en reculant. Arrivée au début de ce qu'elle garde (21 s), la lecture repart d'elle-même à l'endroit et la fenêtre l'indique. |
| **Ambient** | Un paysage sonore fait de la radio : des fragments de 0,25 à 1,5 s pris dans les dernières secondes, joués à l'octave grave, à l'unisson, à la quinte ou à l'octave, parfois à l'envers, placés à gauche ou à droite, dans une longue réverbération. « Profondeur » va d'un halo autour de la radio (0) à la nappe seule (100) : fragments plus longs, pris plus loin en arrière, réverbération de 1,5 à 8 s. Sur une boucle, le paysage se fige sur elle. |
| **Son normal** | Remet tout au neutre. |

Les effets se combinent (une boucle ralentie et à l'envers, un scratch sur une boucle, Ambient sur
une bande ralentie). Ils **continuent fenêtre fermée**. Ils **s'arrêtent d'eux-mêmes** quand la radio
est éteinte et quand un réveil sonne : le poste se rallume toujours avec le son normal. Changer de
station garde la vitesse et le mode Ambient, mais relâche la boucle et l'envers, puisque la bande
repart vide.

Sous le disque, la fenêtre dit où en est l'écoute : « • En direct », ou le retard pris, avec son
propre bouton « DIRECT ». La pause (joystick, ou touche de l'écran principal) y arrête la bande en
la freinant, et la relance de même.

### Le retard sur le direct

Ralentir, reculer ou boucler fait prendre du retard : c'est le différé habituel du poste, gardé
dans la même mémoire que pour une pause. On le rattrape en accélérant ou par « DIRECT ».

**On ne dépasse pas le direct.** En direct, une vitesse supérieure à ×1 ne peut rien accélérer : la
tête reste à ×1 et la fenêtre l'écrit à côté de la vitesse (« au direct : pas plus vite que lui »).
L'accélération prend dès qu'il y a du retard à rattraper.

**Ce que la bande garde.** Le scratch et la lecture à l'envers remontent dans les 21 dernières
secondes entendues (« Bande : 12 s en arrière », sous le disque). Après un retour au direct, ou un
saut plus long que ce que la bande contient, elle repart de cet endroit : on ne remonte pas, en
tournant le disque, dans ce qui précédait. Le retour de 10 s, lui, n'a pas cette limite : au-delà
de la bande, il va chercher dans la mémoire du différé, effets en service ou non.

### Ce sur quoi les effets portent

Sur la radio DAB+ seulement. Pendant l'écoute du téléphone ou d'un replay, le bouton « Effets » est
grisé et la fenêtre se ferme ; l'effet réglé reprend quand la radio revient. Le minuteur et les
sons de touche passent par-dessus sans être transformés. L'enceinte Bluetooth reçoit le son avec
ses effets, en stéréo.

## Comment c'est fait

Le moteur est `firmware/App/audio/fx.c` (interface : `fx.h`), portable et sans système.

- **La bande.** Tout le son décodé de la radio est couché, en plus de sa route habituelle, dans un
  anneau de 2²⁰ trames stéréo en SDRAM : 21,8 s à 48 kHz (32,8 s à 32 kHz), 4 Mio. C'est ce qui
  restait de libre ; la SDRAM est maintenant occupée à 93 %.
- **Tant qu'aucun effet n'est demandé, rien d'autre ne change** : la tâche audio décode et écrit
  dans le tampon de sortie comme avant. Ce chemin est celui des réveils.
- **Dès qu'un effet est voulu** (fenêtre ouverte ou réglage sorti du neutre), la tâche audio passe
  par le moteur : le tampon de sortie est ramené de 300 à 50 ms pour que le geste s'entende
  aussitôt, la tête de lecture se place sur la bande à l'endroit exact où ce tampon s'arrête, le
  décodeur garde la bande une demi-seconde en avance sur la tête. L'entrée et la sortie du moteur
  ne s'entendent pas : au neutre, il recopie la bande au bit près.
- **La tête** avance à une vitesse signée, lissée comme un moteur (90 ms, 180 ms pour s'arrêter à
  la pause) ; elle lit entre les trames par interpolation de Hermite sur 4 points. Sous un douzième
  de la vitesse normale le son s'efface, si bien qu'un disque tenu à l'arrêt se tait.
- **La boucle** fond ses 10 dernières millisecondes dans celles qui précèdent son début : le
  raccord ne s'entend pas, dans un sens comme dans l'autre. Tout saut de la tête (boucle lancée,
  ±10 s, retour au direct) est adouci en 4 ms.
- **Le scratch** : l'écran transmet la rotation du doigt (4096 pas par tour) et sa vitesse ; la tête
  suit cette vitesse et résorbe l'écart de position en 80 ms. Si le doigt demande d'aller plus vite
  que le direct, ou que ce que le décodeur fournit, le disque « glisse ». Si l'écran ne donne plus
  de nouvelles du doigt pendant 0,2 s, sa dernière vitesse est oubliée.
- **La bande et la file différée vont ensemble** : la bande est ce que le décodeur a tiré de la
  file, dans l'ordre. Quand le lecteur de la file recule pour décoder de nouveau ce qui n'a pas été
  entendu (pause), la bande recule d'autant de trames ; quand il saute ailleurs, la bande est
  « coupée » et rien ne retourne avant la coupe. C'est ce qui rend exacts les sauts et le retard
  affiché.
- **La tâche audio rend la main à chaque tour**, même quand la bande est à remplir : l'écran doit
  pouvoir lire le doigt, et la tâche radio recevoir.
- **Ambient** : huit voies de grains à fenêtre lissée, puis une réverbération à huit lignes à
  retard bouclées par une matrice de Hadamard, amorties dans l'aigu, et un écrêtage doux. Niveau
  mesuré par les essais : à 1,5 dB près celui de la radio, quelle que soit la profondeur.
- **L'horloge** : au direct, à vitesse normale (mode Ambient compris), la dérive entre l'émetteur
  et le codec reste corrigée comme hors effets.

Le retour au direct et les sauts sont maintenant faits par la tâche audio elle-même, entre deux
blocs de son, et non plus par la tâche de l'écran. Le saut compte au passage les trames par unité
décodée réelles : l'ancien calcul supposait 40 ms par unité, ce qui est faux en AAC sans SBR et à
32 kHz.

### Charge du processeur

Non mesurée sur la carte. Sur le Mac (M2 Max), une trame coûte 8 ns à vitesse variable et 29 ns en
mode Ambient. En comptant un Cortex-M7 à 200 MHz soixante-dix fois plus lent, cela ferait environ
3 % et 10 % d'un cœur à 48 kHz, en plus du décodage. C'est une estimation grossière. Le régulateur
de vitesse (`cpugov.c`) passe à 400 MHz si la charge monte, et le toucher l'y met de toute façon.

### Relecture

Une relecture indépendante du code a construit un modèle de la tâche audio et n'a trouvé **aucune
régression dans l'écoute ordinaire, la pause, le différé ou les réveils** quand la fenêtre n'est
jamais ouverte. Elle a trouvé huit défauts dans le chemin des effets, tous corrigés, et couverts
depuis par `tests/effets/test_tache.c` :

| Défaut | Correction |
|---|---|
| Sous un doigt tournant vite avec du retard à rattraper, la tâche audio pouvait ne plus rendre la main (écran figé, réception arrêtée) | elle la rend à chaque tour ; la tête ne va pas plus vite que le décodeur ; une vitesse du doigt sans nouvelles est oubliée |
| Après « DIRECT » ou un saut, −10 s pouvait retomber sur un son vieux d'une minute resté sur la bande | la bande est coupée à chaque saut de la file différée |
| Effets en service, −10 s butait au début de la bande (21 s) | au-delà, la file différée fait le reste du chemin |
| En quittant les effets, un trou de 38 ms dans certains cas (fenêtre ouverte dès le départ d'une station) | l'attente du démarrage n'est plus gardée, périmée, pendant les effets |
| Ambient sur une boucle de ¼ s : presque muet | dans une boucle, les grains y tournent, quelle que soit leur longueur |
| Bouton « Effets » actif pendant le téléphone ou le replay, pour une fenêtre qui se refermait | grisé hors de l'écoute de la radio |
| Durée gardée comptée deux fois sur la barre du différé | corrigé |
| Minuterie d'affichage laissée en route si la fenêtre était ouverte deux fois de suite (console) | supprimée à la réouverture |

## Essayer sur le Mac

```sh
cd sim && cmake -B build -G Ninja && ninja -C build
SIM_RADIO=1 ./build/radio_sim                      # radio allumée, on l'entend
SIM_RADIO=1 SIM_WAV=extrait.wav ./build/radio_sim  # avec un vrai son (WAV 16 bits, 48 kHz)
```

La radio du simulateur joue un air synthétique, ou le fichier donné par `SIM_WAV`, à travers le
même moteur, nourri comme sur la carte. La souris fait tourner le disque.

```sh
make -C tests/effets            # les essais du moteur et de la tâche audio
make -C tests/effets ecoute     # un extrait par effet dans tests/effets/build/*.wav
tests/effets/build/test_fx --wav <dossier> extrait.wav    # les mêmes, sur un vrai son
```

## À la console de la carte

`fx` affiche l'état (moteur en service ou au repos, vitesse réglée et réelle, boucle, Ambient,
bande derrière la tête, coupures du son). `fx speed 800`, `fx rev 1`, `fx loop 1000`,
`fx amb 1 70`, `fx off` règlent les effets sans l'écran. `fx open 1` met le moteur en service au
neutre, comme la fenêtre ouverte : le son doit rester le même, sans clic ni à l'entrée ni à la
sortie (`fx open 0`).

## À vérifier sur le poste

1. **Écoute ordinaire inchangée**, sans ouvrir la fenêtre : station, pause, reprise, « DIRECT »,
   changement de station, réveil sur la radio, minuteur.
2. **−10 s et +10 s** : le saut fait bien 10 s ; le son reprend sans hachures.
3. **`fx open 1` puis `fx open 0`** en écoute : aucun clic, aucune coupure, et `fx` ne compte pas de
   coupure du son de plus.
4. **Le scratch** : le retard entre le doigt et le son (prévu vers 70 ms : 50 ms de tampon, 10 à
   20 ms de sortie), et s'il n'y a pas de hachures quand le processeur est à 200 MHz. Le temps que
   prend le décodage d'une unité n'est pas connu : les essais l'ont supposé de 6 à 14 ms.
5. **Charge du processeur** en mode Ambient (Réglages → Infos, ou `cpu` à la console), et l'image :
   le disque qui tourne redessine trois petites zones trente fois par seconde.
6. **Stations à 32 kHz** : la bande et la réverbération suivent la fréquence de sortie ; essayé sur
   Mac seulement.
7. **Enceinte Bluetooth** : les effets doivent s'y entendre comme dans le poste.

## Fichiers

| Fichier | Rôle |
|---|---|
| `firmware/App/audio/fx.c`, `fx.h` | la bande, la tête, la boucle, le scratch, Ambient |
| `firmware/App/radio/radio.c` | tâche audio : bande nourrie, moteur mis en service et retiré, sauts et retour au direct |
| `firmware/App/audio/audio_out.c` | `audio_out_trim` : raccourcir le tampon de sortie en sachant ce qu'on retire |
| `firmware/App/ui/ui_fx.c` | la fenêtre |
| `firmware/App/ui/scr_radio.c` | l'écran principal |
| `firmware/App/drivers/shell.c` | commande `fx` |
| `sim/radio_sim.c` | la radio du simulateur s'entend, par le même moteur |
| `tests/effets/` | `test_fx.c` : le moteur, et les extraits à écouter ; `test_tache.c` : la tâche audio de `radio.c` face à un poste simulé |
