# Mise à jour : radio 0.12.0 et module 0.11.0

24 décembre 2026. Le poste écoute les radios en ligne : une nouvelle liste, à côté de celle du DAB+,
remplie par l'annuaire libre radio-browser.info. Un réveil peut jouer l'une d'elles, et sonne si elle
ne vient pas.

Les deux cartes vont ensemble : la radio 0.12.0 ne propose les radios en ligne qu'à un module 0.11.0
ou plus, et le module seul ne change rien. Le module 0.11.0 contient aussi le module 0.10.0 (la liste
d'épisodes lue sur le site de Radio France, [`MISE_A_JOUR_MODULE_0.10.md`](MISE_A_JOUR_MODULE_0.10.md)),
écrit le même jour dans les mêmes fichiers.

**Cela n'a pas tourné sur une carte avant d'être publié.** Ce qui a été essayé, sur le Mac et sur un
ESP32 émulé, est au § « Essais » ; une relecture indépendante a suivi, et ce qu'elle a trouvé est
corrigé (§ « Relecture »). Ce qu'il reste à constater sur le poste est au § « Vérifier ensuite ».

Publiée sur GitHub, la radio la trouve seule (Réglages → Infos → Mises à jour) et installe les deux
fichiers, le module d'abord.

## Ce qui change

**« MON PETIT INTER » est déjà dans le DAB+.** Les notices précédentes disaient le contraire, à
tort : le balayage du projet du 27 octobre la contient, sur le multiplex de France Inter
(Métropolitain 2, canal 8B). Elle se cherche sous ce nom dans la liste des stations ; si elle n'y
est pas, relancer une recherche (Réglages → Stations). Elle s'écoute donc sans Wi-Fi.

**Stations → « En ligne ».** La touche ouvre les radios en ligne favorites. Deux touches en haut :

- **Chercher** : le clavier, puis les stations de l'annuaire dont le nom contient ce qu'on a tapé,
  les plus écoutées d'abord (« fip », « nova », « bbc »…) ;
- **Populaires** : les soixante stations les plus écoutées de France.

Toucher une ligne lance l'écoute. L'étoile à droite range la station dans les favorites, ou l'en
retire ; il y en a vingt-quatre au plus. L'annuaire répond en deux secondes, le temps que le Wi-Fi
s'allume en plus la première fois.

**Pendant l'écoute**, l'écran principal montre le nom de la station, son pays et son format, et le
titre en cours quand la station le donne. Les touches sont celles du replay :

- **−10 s, pause, +10 s** : dans ce que le poste a gardé, une à trois minutes selon le débit. En
  pause, le direct continue sans nous : l'écran dit le retard (« −00:42 ») et une touche
  **DIRECT** y ramène. Après une pause plus longue que ce que le poste garde (65 s à 128 kbit/s),
  on entend ce qui a été gardé, puis la station saute à ce qu'elle diffuse à ce moment-là ;
- **Favori** : la même étoile que dans la liste ;
- **Radios** : retour à la liste ;
- **Revenir au DAB+** : la station DAB+ est restée accordée dessous, elle revient aussitôt.

Le joystick fait de même : gauche et droite pour dix secondes, appui pour la pause.

**Le poste se souvient de la radio en ligne écoutée.** Éteint puis rallumé, il joue le DAB+ tout de
suite et repasse à la radio en ligne dès que le module a redémarré (quelques secondes). Il la
demande une fois : si elle échoue, l'écran dit pourquoi ; si elle ne s'entend pas en trente
secondes, il la lâche ; dans les deux cas il en reste au DAB+. « Revenir au DAB+ » ou le choix d'une
station DAB+ la lui font oublier.

**Réveils.** Dans « Réveil avec : Radio », la liste commence par « Dernière station », puis les
radios en ligne favorites (marquées du signe Wi-Fi), puis les stations DAB+. Avec une radio en
ligne :

- le poste la prépare 90 secondes avant l'heure, en sourdine : le module redémarre, rejoint le
  Wi-Fi, ouvre le flux ;
- à l'heure, le son monte comme pour une station DAB+ ;
- si rien ne s'entend 20 secondes après l'heure, **la sonnerie du réveil prend le relais** : pas de
  Wi-Fi, box éteinte, station muette, module en panne. Même chose si la station se perd en cours de
  route. Tant que la sonnerie n'a pas pris le relais, la station est redemandée toutes les cinq
  secondes ;
- une favorite retirée alors qu'un réveil la jouait : ce réveil passe à sa sonnerie, et l'écran le
  dit au moment où on la retire.

Le choix « Radio » ou « Sonnerie » de chaque réveil existait déjà, comme le relais par la sonnerie
quand le DAB+ ne se reçoit pas.

## Ce que le poste sait lire

Les flux en direct en **MP3** ou en **AAC** (AAC LC, et HE-AAC, que l'annuaire appelle « AAC+ »),
par HTTP ou HTTPS, à 48, 44,1, 32, 24 ou 22,05 kHz. Mesuré le 24 décembre sur les 3 196 stations
françaises de l'annuaire : 3 040 sont dans ce cas. Les autres ne sont pas proposées, et le bas de la
liste dit combien ont été écartées :

- les flux **HLS** (une liste de morceaux de quelques secondes) : RTL, BBC Radio 4, et l'entrée
  « Mon Petit France Inter » de l'annuaire (elle s'écoute en DAB+, ou par son adresse directe : la
  chercher sous « petit » ne donne donc rien) ;
- l'Ogg, le FLAC, et les stations dont l'annuaire ne connaît pas le format.

Une station peut aussi être mal décrite par l'annuaire ou par son propre serveur. Le module regarde
donc le début du flux avant de l'envoyer, et refuse ce qui n'est ni du MP3 ni de l'AAC (dont le
MPEG couche II, servi sous le même nom que le MP3). Si un flux passait quand même sans que le poste
en tire un son, il renonce au bout de quelques secondes : « Cette radio émet dans un format que le
poste ne lit pas ». L'écran ne dit « EN DIRECT » qu'une fois du son sorti.

## Les podcasts

L'annuaire ne contient que des radios en direct, pas de podcasts. Ceux de Radio France passent par
le replay, qui existe déjà : en écoutant France Inter, « Replay », la loupe, puis « odyssées » ou
« bestioles » ; l'étoile de l'écran des épisodes les garde en favoris. Le replay ne s'ouvre que
depuis France Inter, France Culture, France Musique, franceinfo et les « ici » : pas depuis « MON
PETIT INTER ».

Pour les podcasts d'ailleurs, le standard ouvert est le flux RSS de chaque podcast ; il n'y a pas
d'annuaire libre aussi simple que celui des radios. Ce n'est pas fait.

## Comment cela marche

```
radio-browser.info ──HTTPS──> module ──liste (texte)──> radio : écran « Radios en ligne »
station (MP3, AAC) ──HTTP(S)─> module ──son compressé──> radio : décodage, tampon, haut-parleur
```

- **Module** (`esp32/main/wradio.c`, et l'écoute dans `replay.c`) : il interroge l'annuaire
  (200 stations par demande, 250 Ko) en lisant la réponse au fil de son arrivée, sans la garder ; il
  ne rend que les stations lisibles, une fois chacune. À l'écoute il suit les redirections,
  reconnaît le genre du flux à son début (les serveurs annoncent parfois un type faux), retire les
  titres que le serveur glisse dans le son et les envoie à part. Si le serveur raccroche, il rouvre
  le flux.
- **Radio** : le lecteur du replay (`firmware/App/replay/rpplayer.c`) lit ici un flux sans fin. Il
  garde ce qui vient d'être joué, d'où la pause et les sauts. Les fréquences autres que 48 et
  44,1 kHz sont converties. L'annuaire (`wrcat.c`), les favorites et la dernière station
  (`wrfav.c`, en mémoire permanente, clés 4 et 5) sont à côté.
- **C'est la radio qui garde l'adresse de chaque station**, pas le module : une favorite se rejoue
  sans repasser par l'annuaire, même s'il est en panne.

Protocole entre les deux cartes : [`esp32/README.md`](../esp32/README.md), « Radios en ligne ».

## Limites

- **Le Wi-Fi.** Sans lui, pas de radio en ligne ; un réveil sonne alors (voir plus haut).
- **Le retard.** Une radio en ligne a de quelques secondes à une demi-minute de retard sur le DAB+ :
  c'est l'avance que le serveur donne en ouvrant le flux, plus longue pour les petits débits.
- **L'adresse d'une station peut changer.** La favorite garde celle du jour où elle a été rangée. Si
  elle cesse de répondre (« Cette radio ne répond pas »), la rechercher et la ranger de nouveau ; un
  réveil réglé dessus sonne en attendant.
- **L'annuaire est tenu par des bénévoles** : doublons, noms approximatifs, stations disparues.
  Les stations y sont triées par nombre d'écoutes, ce qui met les vraies en tête.
- **Les serveurs qui répondent « ICY 200 OK »** (vieux SHOUTcast) ne sont pas compris par le module :
  « Cette radio ne répond pas ». Aucune des stations essayées n'est dans ce cas.
- **Débit.** Le MP3 à 320 kbit/s demande 40 Ko/s à la liaison entre les deux cartes, deux fois et
  demie ce que le replay lui demande aujourd'hui. Non mesuré sur le poste, Bluetooth allumé.
- **Horloges.** Le serveur envoie le son au rythme de son horloge, le poste le joue au rythme de la
  sienne. L'écart (quelques secondes par jour au plus) est pris sur l'avance ; si elle s'épuise, le
  son s'arrête une à quatre secondes, le temps de la refaire. Non mesuré.
- **Les présélections** de l'écran principal restent des stations DAB+.

## Essais

Sur le Mac, `make -C tests/replay` (tout passe) :

- la lecture de l'annuaire par le code du module, sur quatorze descriptions de stations prises dans
  de vraies réponses, découpées de toutes les façons ; des réponses fausses ou coupées ;
- le genre d'un flux reconnu à son début ; les titres retirés du son, le son comparé octet pour
  octet à l'original ;
- le lecteur de la radio, avec ses vrais décodeurs (minimp3, et FAAD2 compilé comme sur la carte),
  face à un serveur de direct simulé : mise en route en plein milieu d'une trame, pause, retour en
  arrière, retour au direct, pause de deux minutes et demie, réseau coupé, module qui redémarre,
  adresse perdue en route, module trop ancien ; en MP3, en AAC à 48 et 44,1 kHz ; des flux à 22,05,
  24 et 32 kHz et en HE-AAC, dont la vitesse de lecture dit que la conversion est juste ; du MPEG
  couche II, que le lecteur doit abandonner en le disant ;
- l'annuaire vu de la radio, le partage du canal des listes avec le replay, les favorites.

`make -C tests/replay web`, face aux vrais serveurs : quatre réponses de l'annuaire, où le code du
module trouve les mêmes stations qu'un autre programme (`compte_annuaire.py`) ; les flux de France
Inter, Mon petit France Inter, FIP, franceinfo (HE-AAC), RFI (22,05 kHz), BBC World Service (24 kHz),
Nova et Radio Paradise, écoutés par le lecteur de la radio sans un trou.

La logique des réveils, `test_app` du simulateur : la radio en ligne préparée puis entendue à
l'heure, le module absent, le Wi-Fi absent, la station qui ne fait rien entendre, celle qui se perd,
la favorite retirée, le rappel, le pré-démarrage annulé, la station laissée en pause ; la reprise à
l'allumage, réussie, refusée, muette, ou avec un module qui tarde.

Sur un ESP32 émulé, `tests/wrqemu` : le vrai code du module face au vrai annuaire et à de vraies
stations. Résultats au § suivant.

Les écrans : dans le simulateur (`sim/screenshots.sh web web_find web_top`, `SIM_REPLAY=web`).

## Relecture

Une relecture indépendante du code a rejoué les réveils et le lecteur dans ses propres essais. Ce
qu'elle a trouvé, et ce qui a été fait :

| Constat | Correction |
|---|---|
| **Réveil muet.** Un flux en MPEG couche II annoncé comme du MP3 passait le module ; le poste n'en tirait aucun son, mais se disait « en écoute » par instants, ce qui repoussait la sonnerie sans fin : une heure de silence dans l'essai | Le lecteur n'est « en écoute » qu'une fois du son sorti ; il renonce après huit secondes de flux sans son ; le module refuse la couche II. Essais ajoutés (`--muet`) |
| À l'allumage, une radio en ligne qui se connectait sans rien jouer gardait le DAB+ muet jusqu'à 60 s ; un échec immédiat était redemandé six fois, avec six messages | Une seule demande, lâchée au bout de trente secondes si rien ne s'entend |
| Réveil sur la station qu'on écoutait, laissée en pause : 61 s de silence, puis la sonnerie | Le réveil lève la pause |
| Pause pendant « Connexion… » : un retard de quelques secondes affiché pour toujours, et quatre secondes de silence à chaque appui sur DIRECT | La pause ne compte comme un retard qu'après le premier son ; DIRECT garde toujours de quoi jouer |
| Le module ne relançait pas le Wi-Fi pendant une écoute, après une longue coupure de la box | Il le redemande à chaque reprise du flux |
| Dans la liste des résultats, une étoile ou la station en écoute pouvaient rester marquées après un détour par les favorites | Chaque liste a son propre état |
| Après des jours d'écoute sans interruption (30 h à 320 kbit/s, 75 h à 128), les compteurs du lecteur repassent par zéro : −10 s et DIRECT se trompaient pendant quelques secondes | Tout se compte en écarts ; les essais font passer chaque direct par ce point |

Elle n'a rien trouvé sur les débordements (200 000 noms et 74 000 titres fabriqués pour nuire), les
fuites de mémoire du module, les écrans, ni la compatibilité avec un module ou une radio plus
anciens.

## Mesures sur l'ESP32 émulé (24 décembre)

Le vrai code du module, relié à Internet par la carte réseau de l'émulateur : 102 contrôles, aucun
échec. Chaque trame reçue est suivie : une seule rupture d'enchaînement se verrait.

| Demande | Résultat |
|---|---|
| Les plus écoutées de France | 60 stations (48 MP3, 12 AAC), 4 écartées, en 2,0 s |
| Recherche « fip » | 46 stations, 27 écartées (HLS), en 1,8 s |
| Recherche « chérie fm » (espace, accent) | 60 stations, en 1,7 s |
| Un nom que rien ne porte | liste vide, sans erreur |
| France Inter, MP3 par HTTPS | premier son après 1,8 s ; 814 trames en 15 s, aucune rupture |
| Mon petit France Inter | premier son après 1,6 s |
| FIP, AAC à 192 kbit/s | premier son après 1,9 s ; 855 trames, aucune rupture |
| franceinfo « lofi », HE-AAC à 32 kbit/s | reconnu, 675 trames |
| RFI, MP3 à 22,05 kHz, serveur en HTTP/1.0 | reconnu |
| Skyrock, par HTTP sans chiffrement | premier son après 0,9 s ; titre reçu : « SKYROCK - Les Dédicaces » |
| France Inter par son ancienne adresse | la redirection est suivie |
| RFM, un titre glissé tous les 1 024 octets | 1 484 trames en 20 s, aucune rupture ; deux titres reçus |
| Flux HLS, page web | refusés : `FORMAT` |
| Adresse qui n'existe pas (404) | refusée aussitôt : `FILE` |
| Adresse dont un morceau s'est perdu | `GONE` : la radio la redonne |
| France Inter, 50 s de pause | rien ne vient pendant la pause ; à la reprise, 1,2 Mo en 25 s sans rupture : le serveur de Radio France a gardé le retard au lieu de raccrocher |
| Mémoire, de la première liste à la fin | 296 octets de moins en mémoire interne, 0 en externe ; 252 Ko internes libres |
| Piles des deux tâches | 5,3 Ko de marge sur 8 |

Ce que ce banc n'essaie pas : le Wi-Fi, le Bluetooth en même temps, la vraie liaison entre les deux
cartes, le décodage (fait par la radio : `tests/replay`).

## Vérifier ensuite, sur le poste

- [ ] « MON PETIT INTER » dans la liste des stations DAB+ ;
- [ ] Stations → En ligne → Populaires : la liste arrive ; toucher France Inter : le son, et en
      combien de temps ;
- [ ] une station AAC (FIP), une à petit débit (RFI), une à titres (RFM, Skyrock) ;
- [ ] pause d'une minute, reprise, DIRECT ; −10 s et +10 s ; « Revenir au DAB+ » ;
- [ ] une heure d'écoute : coupures, `replay status` sur la console (attentes, trames sautées) ;
- [ ] enceinte Bluetooth reliée pendant l'écoute ; téléphone qui joue, puis reprise ;
- [ ] éteindre, rallumer : la radio en ligne revient ;
- [ ] un réveil sur une favorite : essai par « Essayer », puis un vrai réveil depuis la veille écran
      éteint ; le même, box Wi-Fi débranchée : la sonnerie doit partir 20 s après l'heure ;
- [ ] mémoire du module pendant l'écoute et une recherche en même temps (`bt send RP STAT`).

Console : `replay web find <nom>`, `replay web top`, `replay web list`, `replay web play <n>`,
`replay web url <adresse>` (un flux donné à la main), `replay web favs`.
