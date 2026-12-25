# Mise à jour : radio 0.14.0 et module 0.13.0

25 décembre 2026. Trois choses : des musiques à soi pour le réveil et le minuteur, déposées depuis un
navigateur ; une page de configuration ouverte sans code, dont l'adresse est dans l'onglet Wi-Fi ; des
curseurs faits pour le doigt.

**Cela n'a pas tourné sur une carte.** Ce qui a été essayé, sur le Mac et sur un ESP32 émulé, est au
§ « Essais ». Ce qu'il reste à constater sur le poste est au § « Vérifier ensuite ».

## La page de configuration

**Son adresse est dans Réglages → Wi-Fi**, sous le nom du réseau : `http://192.168.x.x`. On l'ouvre
depuis un téléphone ou un ordinateur relié au même réseau.

- Afficher l'onglet Wi-Fi allume le Wi-Fi du module et ouvre la page. Elle reste ouverte un quart
  d'heure après le dernier usage (l'onglet affiché, ou une demande du navigateur), puis le Wi-Fi
  s'éteint comme avant s'il ne sert à rien d'autre.
- Le poste doit être allumé : en veille, le module dort avec lui.
- Le Bluetooth reste en marche. Ce n'est plus le « mode mise à jour » : rien ne redémarre.

**Plus de code à recopier** pour la clé Radio France ni pour les musiques. La clé de la session,
affichée sur l'écran du poste, ne sert plus qu'à envoyer un micrologiciel par la page, en secours ;
cette partie de la page reste grisée tant que la « mise à jour sans fil » n'est pas lancée sur le
poste (Réglages → Infos).

Ce que cela change : tout appareil relié au réseau de la maison peut déposer ou supprimer une
musique, et changer ou effacer la clé Radio France. Deux contrôles restent, pour que ce ne soit le cas
de personne d'autre : la demande doit venir de la page du poste (une page d'un autre site, ouverte
dans le même navigateur, est refusée), et elle doit être faite à l'adresse du poste en chiffres.

## Musiques du réveil et du minuteur

Dans la page, on dépose des fichiers MP3 (glisser-déposer, ou choix du fichier sur un téléphone). Ils
passent du module à la radio, qui les garde dans sa mémoire externe : ils sonnent donc sans Wi-Fi, module
éteint, comme les sonneries du poste.

- **Format : MP3 seulement.** Ni M4A, ni WAV, ni FLAC : la page le dit avant d'envoyer, la radio
  revérifie à l'arrivée (trois trames MP3 de suite, contenu relu et comparé).
- **Limites : 8 Mo par fichier, 8 fichiers.** 8 Mo, c'est 8 minutes à 128 kbit/s ou 3 min 20 à
  320 kbit/s. Les étiquettes ID3 (titre, pochette) ne sont pas envoyées et ne comptent pas.
- Le nom est celui du fichier, sans extension, réduit à 30 octets et aux caractères que le poste sait
  afficher. Deux fichiers ne peuvent pas porter le même nom.
- **Où les choisir** : Réveils → un réveil → « Sonnerie » : la liste donne les cinq sonneries du
  poste, puis les fichiers, une note devant leur nom. Pour le minuteur : Réglages → Son → « Sonnerie
  du minuteur ». La touche d'écoute les joue comme les autres.
- Le fichier **reprend au début** quand il finit. La montée progressive, le volume et le snooze du
  réveil s'appliquent comme à une sonnerie.
- Un réveil réglé sur « Radio » garde sa sonnerie de secours : si c'est un fichier, c'est lui qui
  sonne quand la radio ne vient pas.
- **Un réveil sonne toujours.** Si le fichier est absent, illisible, ou ne donne aucun son pendant
  deux secondes, la cloche prend sa place.
- **Supprimer** un fichier se fait dans la page (deux appuis). Les réveils et le minuteur qui le
  faisaient sonner reviennent à la cloche.
- L'envoi devrait prendre quelques secondes par mégaoctet (débit de la liaison entre le module et la
  radio ; non mesuré). Pendant ce temps le poste ne se met pas en veille ; une écoute par le Wi-Fi (replay, radio en ligne) ou depuis un téléphone peut se couper, le
  DAB+ continue. Le poste annonce le fichier reçu, et l'onglet Wi-Fi montre l'avancement.

## Curseurs

Tous les curseurs de l'interface (volume, montée et snooze d'un réveil, luminosités, volume maximal,
graves et aigus, vitesse et profondeur des effets, position dans une émission) :

- **poignée allongée**, deux demi-disques et un rectangle, large de 56 points sur 36 ; elle change
  de couleur quand on la tient ;
- **prise par la poignée, la valeur ne saute plus** : elle part de là où elle est et suit le doigt
  dès le premier point. Avant, elle allait se mettre sous le doigt à la prise, puis ne bougeait
  qu'après dix points de course : régler d'un cran était affaire de chance ;
- zone sensible plus haute (56 points), et un geste parti de la poignée reste au curseur même s'il
  penche ;
- le petit glissement d'un doigt arrêté qui se lève (4 points au plus) n'est pas compté ;
- toucher la piste ailleurs y amène la poignée, comme avant.

Les curseurs ont été raccourcis de 28 points à chaque bout, pour que la poignée reste à l'écran aux
deux extrémités.

## Compatibilité

- Les deux fichiers s'installent dans n'importe quel ordre. Radio 0.14.0 avec un module plus ancien :
  l'onglet Wi-Fi dit « Module à mettre à jour », la page reste celle du mode mise à jour. Module
  0.13.0 avec une radio plus ancienne : la page dit que le poste ne répond pas pour les sons.
- Une radio antérieure, remise par un retour en arrière, prend un fichier pour la cloche. Les
  fichiers restent dans la mémoire externe pour le jour où la 0.14.0 revient.
- Plan de la mémoire externe : `firmware/App/audio/sons.h`. Les zones de la mise à jour ne bougent
  pas ; les sons commencent à 15 Mo. Avant de s'en servir, la radio vérifie que ces adresses hautes
  ne retombent pas sur les zones de la mise à jour ; sinon elle n'écrit rien et il n'y a pas de sons.

## Choix faits sans demander

À revoir s'ils ne conviennent pas :

- 8 Mo et 8 fichiers (la mémoire externe en permettrait plus) ; MP3 seul ;
- la clé de la session gardée pour les micrologiciels envoyés par la page ;
- le Wi-Fi allumé par le seul affichage de l'onglet Wi-Fi ;
- pas de touches « − » et « + » au bout des curseurs : si le réglage fin reste malaisé, c'est la suite
  naturelle.

## Essais

| Essai | Ce qu'il fait tourner | Résultat |
|---|---|---|
| `make -C tests/sons` | le vrai code de la radio (rangement, réception, lecture MP3, repli sur la cloche) face à la vraie logique du module, flash externe et liaison simulées, pannes comprises | 9 963 contrôles, 0 échec |
| `tests/pageqemu/lancer.sh` | le vrai serveur du module sur un ESP32 émulé, interrogé depuis le Mac : dépôts acceptés et refusés, suppression, clé, contrôles d'origine | 34 contrôles, 0 échec |
| `tests/page/faux_poste.py` + Chrome | la vraie page face à un faux poste : dépôt, refus, avancement, suppression, clé | fait à la main |
| `sim/tests/test_touch.py` | l'interface dans le simulateur sous un doigt simulé, dont 12 cas « curseur » | 73 cas, 0 échec |
| `make -C tests/btmaj` | la mise à jour de la radio, passée par le nouvel accès partagé à la mémoire externe | tout est bon |
| les autres bancs (`veille`, `btveille`, `wifi`, `replay`, `majauto`…) | inchangés ou adaptés | passent |

Le banc des sons a trouvé un défaut avant la publication : un fichier dont le son commençait à une
position impaire (après une étiquette ID3 de longueur impaire) restait muet. Corrigé, et la garde des
deux secondes ajoutée à la suite.

Ce que rien n'a essayé : la vraie mémoire externe au-delà de 16 Mo, la vraie liaison pendant un envoi
de plusieurs mégaoctets, le serveur avec le Bluetooth allumé, le toucher d'un vrai doigt.

## Vérifier ensuite

1. Réglages → Infos : radio 0.14.0, module 0.13.0.
2. Réglages → Wi-Fi : l'adresse s'affiche en quelques secondes ; la page s'ouvre depuis un téléphone.
3. Déposer un MP3 de quelques mégaoctets : l'avancement, puis l'annonce sur le poste. Noter la durée.
4. Réveils → un réveil → Sonnerie → le fichier → touche d'écoute, puis « Essayer ».
5. Minuteur d'une minute avec un fichier pour sonnerie, radio allumée.
6. Curseurs : le volume d'un réveil, d'un cran ; la luminosité.
7. Si un fichier est refusé avec « La mémoire du poste a refusé le fichier », ou si l'onglet Wi-Fi
   dit « Pas de musiques : la mémoire externe du poste ne répond pas » : le dire, c'est elle.
