# Radio 0.16.0 et module 0.15.0 : replay, réception DAB+, journal

26 décembre 2026. Dans la même version que « Déclarer un bug » ([`MISE_A_JOUR_0.16.md`](MISE_A_JOUR_0.16.md)) :

1. le replay n'affiche plus « Liste périmée » à tout bout de champ ;
2. un réglage d'essai déplace l'horloge des bus du processeur, qui tombe dans la bande DAB+ ;
3. le journal dit la qualité de la réception ;
4. une recherche de stations qui ne capte rien ne vide plus la liste, et elle insiste sur les canaux
   déjà connus ;
5. les lignes du Wi-Fi ne sont plus coupées en deux dans le journal.

**Cela n'a pas tourné sur une carte**, aucune n'étant branchée. Ce qui a été essayé est au § « Essais ».
Le point 2 change les horloges du processeur sans avoir pu être essayé ailleurs que sur le poste :
c'est un réglage d'essai, éteint d'origine, avec retour automatique (voir « Garde-fous »).

## 1. « Liste périmée » en replay

Le module garde en mémoire vive l'adresse des émissions qu'il a listées ; la radio ne connaît que
leurs numéros. Quand le module redémarre, ces numéros ne valent plus rien, et la radio périme ses
listes. Mais elle le faisait à chaque présentation du module (« HELLO »), et le module se présente
aussi chaque fois que la liaison revient après avoir sauté. Or elle saute 0,2 s à chaque démarrage
de son Wi-Fi, donc à la première demande de replay. Journal du poste, 26 décembre :

```
12:16:28.447 M I main: commande : RP WTOP FR 1        première demande : le Wi-Fi démarre
12:16:29.282 R W bt: liaison perdue
12:16:29.469 R I bt: liaison établie, 3125 kHz
12:16:29.490 R I bt: ← HELLO bt_modem 0.14.0 cablage A
```

La liste en cours de réception était alors jetée, avec le message « Liste périmée, rouvrez la
journée », alors que le module n'avait rien oublié.

Désormais la radio ne périme ses listes que si le module a vraiment redémarré : il envoie « PROBE »
une seule fois, quand il établit la liaison après son démarrage, ou sa version a changé. Après un
simple saut, les listes restent, l'écoute en cours continue, et la demande en cours est refaite
d'elle-même. Le message, quand il reste justifié, dit « Liste périmée : touchez Réessayer ».

Radio seule (`replay/rpplayer.c`, `replay/rpcat.c`) ; fonctionne avec tout module depuis la 0.5.0.

## 2. Fréquence des bus, à l'essai

Les bus du processeur tournent à 200 MHz, exactement dans le multiplex 8C (198,6 à 200,1 MHz) ;
leurs horloges de 100 MHz y tombent aussi par leur harmonique 2. En octobre, le même tuner sur le
Mac recevait 8C ; dans le poste il ne le trouve plus, et s'y attarde à chaque recherche.

Seul le cœur M7 tourne (le M4 est arrêté par l'option BCM4 = 0). Les bus ne peuvent pas monter : 200
MHz est leur maximum avec l'alimentation de cette carte. Il faut passer sous la bande III (174 à
240 MHz), et rester au-dessus de 161 MHz, sans quoi le triple de l'horloge des APB y retombe.

| Réglage | Bus AHB | APB et SDRAM | Harmoniques | |
|---|---|---|---|---|
| d'origine | 200 MHz | 100 MHz | **200** | dans 8C |
| essai | 170 MHz | 85 MHz | 170, 255, 340 | hors bande |
| essai | 165 MHz | 82,5 MHz | 165, 247,5, 330 | hors bande |
| essai | 162,5 MHz | 81,25 MHz | 162,5, 243,75, 325 | hors bande |
| témoin | 197,5 MHz | 98,75 MHz | **197,5** | exprès dans 8B (France Inter, FIP…) |

Le témoin sert de preuve : si 8B se dégrade quand l'horloge est posée dessus, c'est bien elle qui
brouille le tuner, et les réglages d'essai doivent rendre 8C.

**Sur le poste** : Réglages → Stations → Rechercher les stations → « Fréquence des bus (essai de
réception)… ». Choisir, « Appliquer » ; le son s'arrête quelques secondes. Refaire une recherche
 (« Compléter la liste »), écouter, puis lire le journal (§ 3).

**Ce qui change avec la fréquence** : le processeur calcule 15 à 19 % moins vite (il passe de
lui-même au double quand la charge le demande, comme avant) ; le rafraîchissement de la SDRAM est
recalculé ; la flash externe, la liaison avec le module et l'I2C ralentissent d'autant, sans
conséquence. L'écran, le son et l'USB ont leurs propres horloges et ne changent pas.

**Ce que le réglage ne retire pas** : le quartz de 25 MHz de la radio (8 × 25 = 200) et celui de 40
MHz du module (5 × 40 = 200), plus faibles ; les 60 MHz de l'USB (3 × 60 = 180, canal 5D).

### Garde-fous

Depuis la radio 0.16.4, le changement se fait sans redémarrer, et **tout redémarrage ramène 200 MHz** : voulu,
par une panne, ou en débranchant le poste. (De la 0.16.0 à la 0.16.3, il passait par un redémarrage et le
réglage y survivait : voir la section « Radio 0.16.4 ».)

`CM7/Core/Src/main.c` (« fréquence des bus, à l'essai »), `ui/ui_horloge.c`.

## 3. La réception dans le journal

Jusqu'ici le journal ne disait rien de la réception pendant l'écoute. Il écrit maintenant :

```
R I radio: réception FRANCE INTER 8B : verrouillé au 3e essai, qualité 96/100 (chiffre du tuner 107, 0 = parfait)
R I radio: réception FRANCE INTER 8B : qualité 71/100 (tuner 870) ; depuis la dernière ligne, trames 5210 bonnes, 12 fausses, …
R I radio: réception FRANCE INTER 8B : plus de données, qualité 0/100 (tuner 3200) ; …
```

une ligne deux secondes après le verrouillage, une quand la qualité bouge de 15 points (au plus
toutes les 15 secondes), une quand les données s'arrêtent ou reviennent, et une toutes les dix
minutes. Les chiffres de cet exemple sont inventés. Les recherches écrivaient déjà une ligne par
canal verrouillé ; le démarrage écrit la fréquence des bus en service.

## 4. Recherche des stations

- **Rien capté : la liste est gardée**, même après « Repartir de zéro ». Le 25 décembre, une
  recherche sans réception avait effacé les 49 stations du poste. L'écran dit « Rien capté : les N
  stations connues sont gardées ».
- **Un canal où l'on a déjà des stations a six secondes pour répondre** au lieu d'une. Quand la
  réception est faible, un multiplex met plusieurs essais à verrouiller (France Inter au troisième,
  ce soir-là) ; la recherche le croyait disparu. Une recherche dure au plus une demi-minute de plus.

## 5. Lignes du Wi-Fi dans le journal (module)

La bibliothèque Wi-Fi d'ESP-IDF écrit chaque ligne en trois fois ; le journal en faisait deux lignes,
« M I wifi: » puis le texte sans son nom. Elles sont recollées (`esp32/main/traces.c`).

## Essais

| Essai | Résultat |
|---|---|
| `make -C tests/replay` : la liaison saute pendant une journée, au milieu d'une tranche, pendant une page d'épisodes, pendant l'écoute ; vrai redémarrage ; version qui change | tout passe |
| Bancs Mac de la radio et du module (`tests/bug`, `veille`, `btveille`, `journal`, `majauto`, `horloge`, `btduo`, `sons`, `modem`, `effets`, `wifi`, `btmaj`, `codec`, `egaliseur`, `ampli`) | tout passe |
| Simulateur : compilation, captures de la recherche et de la fenêtre des fréquences, `ctest` | 4 essais sur 4 |
| `tests/pageqemu`, avec et sans mémoire externe : une ligne écrite en trois fois n'en fait qu'une | 107 contrôles bons les deux fois |
| `tests/majqemu` : la version publiée est trouvée, téléchargée et installée par le nouveau module | 9 contrôles bons |
| Compilation de la radio et du module | sans avertissement nouveau |

## Ce qui n'a pas été essayé

- **Aucune des fréquences d'essai n'a tourné sur une carte.** Le calcul des horloges vient de la
  documentation de la puce et de la lecture de tout ce qui en dépend dans le code ; il peut rester
  un réglage oublié. D'où les garde-fous, et le réglage éteint d'origine.
- Le saut de liaison n'a été vu qu'une fois dans le journal (187 ms) ; s'il lui arrive de durer
  plus d'une seconde et demie, la demande refaite peut encore échouer avec « Le module Wi-Fi ne
  répond pas » et sa touche « Réessayer ».
- La recherche plus patiente et la réception au journal sur le vrai tuner.

## À faire sur le poste

1. Replay juste après l'allumage : la journée se charge sans « Liste périmée ».
2. À 200 MHz : recherche « Compléter la liste », puis télécharger le journal (lignes `scan` et
   `réception`). C'est la référence.
3. Témoin 197,5 MHz : France Inter (8B) se dégrade-t-elle ? Qualité dans Réglages → Infos et dans le
   journal.
4. 170 MHz : recherche. 8C revient-il (Radio Grenouille, Radio Galère, Fun Marseille…) ? Les autres
   multiplex changent-ils ? Puis 165 et 162,5 MHz si l'on veut comparer.
5. Envoyer le journal : il contient une ligne par démarrage (fréquence en service), par canal
   verrouillé et par changement de réception.

## Radio 0.16.1 : les fréquences réelles dans l'onglet Infos

La ligne « Processeur » de Réglages → Infos affichait le nom de la vitesse du cœur, « 200 MHz » ou
« 400 MHz », quel que soit le réglage des bus : à 170 MHz elle disait encore 400 pour 340. Elle donne
maintenant la fréquence réelle du cœur, celle des bus et la charge : « 340 MHz (bus 170) à 20 % ».

Ce qui n'a pas changé : dès qu'on touche l'écran, le cœur passe au double de la fréquence des bus, et
il n'en redescend qu'après une minute de calme sans toucher. Comme il faut toucher l'écran pour
ouvrir l'onglet, on y lit presque toujours la valeur haute ; la valeur basse apparaît au bout d'une
minute sans toucher, avant le retour à l'écran radio (une minute et demie).

Radio seule ; le module reste en 0.15.0.

## Radio 0.16.2 : le récepteur DAB est relancé de lui-même

Journal d'un poste, 26 décembre 2026, pendant l'essai des fréquences des bus :

```
16:16:29 R I radio: réception FRANCE CULTURE 8B : qualité 0/100 (tuner 8000) ; … 756 non corrigées, 15 pertes de synchro
16:16:31 R I radio: réception FRANCE CULTURE 8B : plus de données, qualité 0/100 (tuner 8000)
16:16:36 R I main: fréquence des bus : 197,5 MHz demandés, le poste redémarre
16:16:53 R E radio: dongle absent
16:18:47 R I usb: USB Device Connected / USB Device Reset Completed / connexion      puis plus rien
16:19:45 R I main: fréquence des bus : 200,0 MHz demandés, le poste redémarre
16:20:02 R E radio: dongle absent
16:20:05 R I usb: USB Device Connected / USB Device Reset Completed / connexion      puis plus rien
```

Le récepteur avait cessé de donner des données cinq secondes avant le redémarrage. Ensuite il ne
s'est plus annoncé dans les quinze secondes, ou s'est annoncé sans jamais répondre à
l'énumération, même revenu à 200 MHz : ce n'est donc pas la fréquence des bus du moment. La cause
n'est pas connue (récepteur planté, son alimentation, ou l'état du circuit USB de la carte après
cinq redémarrages en quatre minutes). Ce qui est sûr : après un échec, le poste laissait le 5 V
allumé et ne réessayait rien.

Désormais :

- **trois mises sous tension au lieu d'une.** Après un échec, le 5 V du récepteur est coupé et
  l'hôte USB entièrement remis à zéro (cœur USB compris), 5 s puis 20 s, avant de réessayer. Le
  journal le dit : « récepteur absent (ou : branché mais muet) : 5 V coupé 5 s, puis nouvel essai
  (2 sur 3) », puis « récepteur revenu à la mise sous tension n° 2 » ou « dongle absent ». Au pire,
  l'écran reste sur « Démarrage du récepteur » une minute dix ;
- **avant un redémarrage pour changer la fréquence des bus, le récepteur est arrêté** et son 5 V
  coupé, au lieu d'être interrompu en plein travail.

Rien de cela n'a pu être essayé : il faut un vrai récepteur sur une vraie carte. Le premier essai
de mise sous tension est le même qu'avant ; les deux suivants ne servent que quand il a échoué.

Radio seule (`radio/radio.c`, `usb/usbh_c100.c`, `power/platform_board.c`) ; module inchangé, 0.15.0.

## Radio 0.16.3 : l'accord du récepteur refait

Signalé le 26 décembre 2026 : « il m'était impossible de capter et à force d'éteindre rallumer d'un coup
exactement dans les mêmes circonstances je suis passé à 92 sur 100 ». Le journal le confirme :

| Heure | Ce que dit le journal (multiplex 8B, même endroit, bus à 200 MHz sauf la première ligne) |
|---|---|
| 17:08:44 | cinq essais de 9,5 s chacun, le récepteur détecte un signal sans le verrouiller ; puis verrouillé, qualité **96** (bus à 170 MHz) |
| 17:11:47 | verrouillé en moins d'une seconde |
| 17:12:00 | douze secondes plus tard, neuf essais : **rien** |
| ensuite | coupure du secteur, puis quatre fois radio éteinte et rallumée : **rien** pendant deux minutes et demie |
| 17:16:08 | un autre choix de station, sans rien redémarrer : verrouillé au premier essai, qualité **93** ; puis sept minutes d'écoute, presque sans défaut |

Deux choses en ressortent. **Ce n'est pas l'éteindre-rallumer qui débloque** : quatre fois de suite il n'a
rien changé, et le déblocage est venu sans lui. Et **un signal noté 96 n'était pas verrouillé** pendant 47
secondes : ce n'est pas un signal faible, c'est l'accroche qui échoue.

### Le défaut trouvé dans la radio

L'ordre d'accord était donné **dix fois de suite, toutes les 0,19 s**, puis la radio attendait deux secondes
**sans regarder le récepteur**, et recommençait. S'il lui faut plus de 0,2 s pour se caler, chaque ordre
l'interrompt ; et s'il se calait pendant l'attente, personne ne le voyait. (La notice de la version
préparée juste avant celle-ci, jamais publiée, parlait de « deux secondes » laissées au récepteur : c'était
faux, il n'avait que 0,19 s.)

Ce que fait maintenant la radio (`radio/accord.c`) :

- elle alterne trois façons : les dix ordres rapprochés, comme avant ; un seul ordre, puis cinq secondes
  sans y toucher ; l'écoute lancée sans ordre, puis cinq secondes ;
- elle **regarde l'état du récepteur pendant toutes les attentes**, et se lance dès que des données arrivent ;
- la remise à l'heure et la recherche des stations (canaux déjà connus) font de même ;
- un récepteur branché qui ne répond plus est réinitialisé, puis remis sous tension.

Le journal décrit les huit premiers essais manqués, puis un sur dix, et dit laquelle des façons a verrouillé :

```
R I radio: essai 1 sur 8B sans verrouiller (ordres répétés) : 2900 ms, dont ordres 1880 ms ; réponse 00 .. .. .., tuner 8000
R I radio: réception FIP 8B : verrouillé au 2e essai (un ordre puis attente, pendant l'attente, 3200 ms), qualité 93/100
```

(chiffres inventés pour l'exemple.)

### Ce qui est prouvé, et ce qui ne l'est pas

`make -C tests/accord` : face à un récepteur simulé à qui il faut de 0,5 à 4 s de recherche sans
interruption, l'ancienne façon ne verrouille **jamais**, la nouvelle en 2 à 7 s. Mais on ne sait pas si le
vrai récepteur est ainsi fait : il n'est pas documenté. S'il n'accroche qu'au hasard d'un ordre, la nouvelle
façon est environ deux fois plus lente que l'ancienne. Le prochain journal le dira.

Restent possibles, et le logiciel n'y peut rien : un **contact d'antenne** intermittent (la fiche du câble côté
récepteur n'a jamais été identifiée avec certitude, SMB ou MCX), et un défaut propre à ce type de récepteur :
un projet libre qui pilote une clé de la même famille note qu'elle échouait parfois au démarrage, puis
remarchait « toute seule » au bout de 50 secondes à 9 minutes, sans en connaître la cause.

### Fréquence des bus

Rien ne montre que l'abaisser aide : à 200 MHz la qualité a tenu entre 65 et 98 pendant sept minutes. Le
réglage d'origine est gardé ; la fenêtre d'essai reste là, sans conséquence tant qu'on n'y touche pas.

## Radio 0.16.4 : changer la fréquence des bus sans perdre le récepteur

Signalé le 26 décembre 2026 : « quand je change de fréquence je n'arrive jamais à accrocher le DAB ». Le
journal montre que l'accroche n'est pas en cause : le récepteur **disparaît du port USB**.

```
18:17:42 R I radio: réception FRANCE INTER 8B : verrouillé au 1er essai, qualité 93/100        bus à 200 MHz
18:17:53 R I main: fréquence des bus : 170,0 MHz demandés, le poste redémarre
18:18:12 R W radio: récepteur absent : 5 V coupé 5 s, puis nouvel essai (2 sur 3)
18:18:46 R E radio: dongle absent
18:19:58 R I main: démarrage … bus 200 MHz                                                       revenu à 200 MHz
18:20:15 R W radio: récepteur absent : 5 V coupé 5 s …                                          toujours absent
(coupure du secteur)  verrouillé au 1er essai, qualité 93/100
```

Absent aussi une fois revenu à 200 MHz : ce n'est donc pas la fréquence, mais le **redémarrage logiciel** par
lequel passait le changement. Il laisse le récepteur et le circuit USB de la carte sous tension, dans l'état
où ils étaient, et l'un des deux n'en revient pas toujours. On ne sait pas lequel.

- **Le changement se fait sans redémarrer.** Il emprunte le chemin d'une veille, que le poste parcourt tous les
  jours : radio, récepteur et module arrêtés, une seconde de sommeil du processeur, horloges relancées avec
  la nouvelle fréquence, puis l'écoute reprend. Le module se rallume : la page de configuration et une
  enceinte reliée sont coupées quelques secondes. Refusé pendant une mise à jour ou à l'approche d'un réveil.
- **La relance du récepteur va au bout.** Choisir une autre station l'interrompait (18:19:19, puis « dongle
  absent » 0,2 s plus tard) : seule l'extinction de la radio l'interrompt encore.
- **Le journal décrit le port USB** quand le récepteur manque : 5 V commandé et présent, appareil vu ou non,
  contrôleur en erreur. C'est ce qui dira, si cela revient après une mise à jour, qui est resté bloqué.
- L'écran dit quoi faire : « Récepteur absent : débranchez le poste 10 s ».

Essais : `tests/veille` (2 475 contrôles, dont le changement de fréquence, un récepteur lent ou qui ne s'arrête
pas, un refus) ; `tests/accord` (la relance, neuf contrôles) ; simulateur. **Le changement de fréquence en
marche n'a pas tourné sur une carte.** S'il tournait mal, débrancher le poste ramène 200 MHz.

### Ce que ce journal dit de la réception

À 200 MHz, France Culture : 48 minutes, 73 000 trames, aucune erreur ; et trois accords, tous réussis au premier
essai, en 1 à 5 secondes (« ordres répétés » : la nouvelle façon d'attendre n'a pas encore eu à servir). Il n'y a rien à gagner sur 8B à changer la fréquence des bus. L'essai ne garde
d'intérêt que pour les multiplex qui manquent (8C surtout).

La réception se dégrade en revanche **quand la liaison interne entre la radio et le module travaille sans
pause** : son envoyé à une enceinte, fichier de mise à jour, journal lu par la page. Constat de la session qui
travaille sur le Bluetooth ; la correction viendra avec sa version.
