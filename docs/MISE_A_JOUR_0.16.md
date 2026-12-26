# Mise à jour : radio 0.16.0 et module 0.15.0

26 décembre 2026. Une chose : un bouton « Déclarer un bug » sur le poste. On saisit un titre, le poste
ouvre un ticket sur GitHub avec son état et son journal, et GitHub prévient par courriel.

**Cela n'a pas tourné sur une carte.** Ce qui a été essayé, sur le Mac et sur un ESP32 émulé, est au
§ « Essais ». Ce qu'il reste à constater sur le poste est au § « Vérifier ensuite ». **Avant le premier
bug, deux choses sont à faire une fois** : coller un jeton GitHub dans la page du poste (§ « Le
jeton »), et avoir poussé cette version sur GitHub pour le courriel (§ « Le courriel »).

**Cette version contient aussi** la fin de la « Liste périmée » du replay, un réglage d'essai de la
fréquence des bus du processeur pour la réception DAB+, la réception écrite dans le journal, la
liste des stations gardée après une recherche vide, et les lignes du Wi-Fi recollées dans le
journal : voir [`MISE_A_JOUR_0.16_RECEPTION.md`](MISE_A_JOUR_0.16_RECEPTION.md).

## Sur le poste

Réglages → Infos : en bas, à droite de « Mises à jour », **« Déclarer un bug »**.

1. Le clavier s'ouvre. Le titre fait de 3 à 80 octets (une lettre accentuée en compte deux), en
   quelques mots : « Le réveil n'a pas sonné », « Plus de son après la pause ». La croix referme sans
   rien déclarer.
2. La touche de validation lance l'envoi. Une fenêtre le suit : envoi du titre au module, connexion
   au Wi-Fi, lecture du journal, envoi du ticket, envoi de la suite du journal. Compter dix à trente
   secondes, selon que le Wi-Fi était déjà allumé.
3. « **Ticket n° 12 créé** », en vert. C'est fini.

La fenêtre peut être fermée avant la fin : l'envoi continue, et une notification donne le numéro du
ticket, ou dit qu'il n'est pas parti. Pendant l'envoi, le poste ne s'endort pas et le module garde son
Wi-Fi, même si l'on met la radio en veille ou qu'un réveil se met à sonner.

Redéclarer le même titre dans les cinq minutes ne crée pas de second ticket : le poste rend le numéro
déjà donné. C'est fait pour le cas où l'écran annonce un échec alors que le ticket est parti (la
réponse du module s'est perdue) : « Réessayer » ne le double pas.

La liaison entre la radio et le module saute un instant quand le module démarre son Wi-Fi : 0,2 s
dans le journal du poste du 26/12/2026 à 12:16:29. La radio n'y voit plus un échec : elle attend le
module jusqu'à dix secondes (au-delà d'une seconde et demie, la fenêtre affiche « La liaison avec le
module reprend… »), puis lui renvoie le titre pour savoir où il en est. Elle fait de même quand le
module reste muet quinze secondes : s'il a créé le ticket entre-temps, il en redonne le numéro.

Si le ticket ne part pas, la fenêtre dit pourquoi, en rouge, et propose « Réessayer » :

| Ce qui s'affiche | Ce qu'il faut faire |
|---|---|
| Le module n'a pas de jeton GitHub | le coller dans la page du poste, section Bugs |
| Aucun réseau Wi-Fi n'est réglé / Le réseau Wi-Fi ne répond pas | Réglages → Wi-Fi |
| GitHub est injoignable pour l'instant | réessayer plus tard |
| GitHub refuse le jeton | il est faux, expiré ou révoqué : en coller un nouveau |
| Le jeton n'a pas le droit de créer un ticket | lui donner la permission « Issues » en écriture sur le dépôt |
| GitHub a refusé le ticket (réponse 403, 500…) | réessayer ; le nombre est le statut rendu par GitHub |
| Le module est pris par une recherche de mise à jour ou par un autre ticket | attendre qu'elle finisse, puis « Réessayer » |
| Le module sans fil ne répond pas / ne répond plus | le module est trop ancien, ou il s'est bloqué |
| La liaison avec le module sans fil a été perdue / est instable | absent plus de dix secondes, ou cinq coupures de suite : réessayer |

Fermée par sa croix après un échec, la fenêtre oublie l'envoi ; le clavier reproposera le même titre.
Avec un module d'avant la 0.15.0, le bouton répond « Il faut le module 0.15.0 : Mises à jour ».

## Ce que contient le ticket

Il arrive dans le dépôt du poste, `patrick-reybaud/radio-reveil-dab`, avec les étiquettes `bug` et
`poste` :

- le titre saisi ;
- **l'état du poste** au moment de la déclaration : versions, heure, durée de marche, cause du dernier
  démarrage, ce qui s'écoute, volume, tuner, mémoire, liaison ; et celui **du module** : version,
  cause du dernier démarrage, mémoire libre, niveau du Wi-Fi, Bluetooth ;
- **le journal** : ses 56 derniers kilo-octets dans le ticket, les lignes les plus récentes en bas.
  Sa dernière ligne de la radio est « `bug: déclaré à l'écran : <titre>` » : tout ce qui précède est
  ce que le poste faisait avant. S'il y en a plus, trois commentaires portent ce qui précède,
  60 Ko chacun : 236 Ko en tout, soit plusieurs jours d'usage courant. GitHub ne prend pas plus de
  65 536 caractères par message, d'où ce découpage. Pour remonter plus loin, il reste « Télécharger »
  dans la section Journal de la page.

Si la mémoire externe de la radio ne répond pas, donc sans journal du poste, le ticket part quand même,
avec les traces que le module a encore en mémoire, et le dit.

### Le ticket est public

Le dépôt est public, ses tickets aussi : n'importe qui peut les lire. Le journal ne contient ni mot de
passe, ni clé Radio France, ni jeton. Le module y **masque** en plus, avant l'envoi :

- la seconde moitié de toute adresse MAC (`a4:3e:51:xx:xx:xx`) : celle d'une box permet de retrouver
  une adresse postale dans des bases publiques ;
- les noms de réseaux Wi-Fi, remplacés par « (réseau) » : le vôtre, ceux que vous avez réglés
  auparavant, et **ceux des voisins**, que chaque recherche de réseaux écrit dans le journal ;
- les noms d'appareils Bluetooth, remplacés par « (appareil) », « (téléphone) » ou « (enceinte) » : le
  téléphone et l'enceinte reliés, ceux qui l'ont été un jour, et ceux qu'une recherche d'enceintes a
  vus autour du poste ;
- les titres, artistes et albums joués depuis un téléphone, remplacés par « (titre) ».

Le journal couvre des jours : la plupart de ces noms ne sont plus connus du poste quand le ticket
part. Le module les reconnaît donc à la forme de la ligne qui les porte, une quinzaine de formes
listées dans `esp32/main/bugcat.c`. **Une trace ajoutée plus tard au micrologiciel, si elle écrit un
nom, doit être ajoutée à cette liste** : rien d'autre ne l'arrêterait.

Ce qui reste lisible : l'adresse du poste sur le réseau de la maison (192.168.x.x), les stations et
les émissions écoutées, les mots d'une recherche d'émissions ou de radios en ligne, les heures de
réveil, le nom des musiques déposées pour le réveil. Le titre du bug est publié tel que saisi.

## Le jeton GitHub, à donner une fois

Créer un ticket demande de s'identifier auprès de GitHub. Le micrologiciel est publié : un jeton mis
dedans serait à tout le monde. Il se colle donc dans la page du poste, comme la clé Radio France, et
reste dans le module.

1. Sur github.com : photo de profil → Settings → Developer settings → Personal access tokens →
   **Fine-grained tokens** → Generate new token.
2. Repository access : **Only select repositories**, et le seul `radio-reveil-dab`.
3. Permissions → Repository permissions → **Issues : Read and write**. Rien d'autre (GitHub ajoute
   de lui-même « Metadata : Read-only »).
4. Choisir l'échéance. Passé cette date, le poste répondra « GitHub refuse le jeton » : il faudra en
   coller un nouveau.
5. Copier le jeton (`github_pat_…`), ouvrir la page du poste (son adresse est dans Réglages → Wi-Fi),
   section **Bugs**, le coller, « Enregistrer le jeton ».

La page dit en quelques secondes ce que GitHub en pense : « accepté par GitHub », « refusé par
GitHub », ou « sans le droit de créer un ticket ». Pour le savoir sans créer de ticket, le module
demande à GitHub un ticket sans titre : GitHub vérifie d'abord le droit d'en créer, puis refuse
celui-là. Le jeton n'est jamais réaffiché ni écrit dans le journal ; « Effacer le jeton » l'oublie.

Un jeton ainsi limité ne permet que de créer et de modifier des tickets de ce dépôt : ni le code, ni
les versions publiées. Le même peut servir à plusieurs postes ; il se colle dans chacun.

La section Bugs donne aussi le numéro du dernier ticket créé par le poste, avec son lien, et la liste
de tous ses tickets.

## Le courriel

GitHub ne prévient personne de ce qu'il fait lui-même, et le ticket est créé avec votre jeton, donc
en votre nom : seul, il n'enverrait rien. Le dépôt reçoit donc un flux de travail,
`.github/workflows/bug-du-poste.yml` : à chaque ticket portant l'étiquette `poste`, « github-actions »
y ajoute un commentaire qui vous nomme, et GitHub vous envoie alors le courriel habituel d'une mention,
avec le lien du ticket. Le courriel part une vingtaine de secondes après le ticket.

Deux conditions :

- **le fichier doit être sur GitHub**, dans la branche `main` : il y sera quand cette version sera
  commitée et poussée. Pousser un flux de travail demande la connexion SSH (elle marche sur ce Mac) :
  `git push git@github.com:patrick-reybaud/radio-reveil-dab.git main` ;
- dans vos réglages GitHub, Settings → Notifications → « Participating, @mentions and custom », la case
  **Email** doit être cochée. Elle l'est d'origine.

Le flux ne lit rien du ticket : ni son titre ni son texte n'entrent dans la commande qu'il lance.

## Compatibilité

Les deux fichiers s'installent ensemble par GitHub. Entre-temps :

- radio 0.16.0, module 0.14.x : le bouton est là et répond qu'il faut le module 0.15.0 ;
- radio 0.15.0, module 0.15.0 : pas de bouton ; la section Bugs de la page marche déjà (jeton).

## Choix faits sans demander

- Le jeton se donne par la page, poste par poste, et non dans le micrologiciel.
- Les tickets vont dans le dépôt public du poste. Un dépôt privé à part garderait les journaux pour
  vous seul : c'est une ligne à changer (`BUG_DEPOT`, dans `esp32/main/bug.h`) et un jeton pour ce
  dépôt-là, si vous le préférez.
- Ce qui est masqué dans le journal, et ce qui ne l'est pas (voir plus haut).
- Le même titre redéclaré dans les cinq minutes rend le même ticket.
- 236 Ko de journal au plus, en quatre messages ; pas de pièce jointe (l'API de GitHub n'en a pas).
- Un titre seulement, pas de description : le clavier du poste n'est pas fait pour un texte long. Le
  ticket se complète ensuite sur GitHub.
- Un bug déclaré sans Wi-Fi ou sans jeton n'est pas gardé pour plus tard : il échoue, avec sa cause.
- Un ticket et une recherche de mise à jour ne tournent jamais ensemble : ils partagent la même tâche
  du module, pour ne pas prendre deux fois la mémoire d'une connexion chiffrée.
- Le courriel passe par une mention de GitHub plutôt que par un serveur de courrier : rien à régler,
  aucun mot de passe à garder.

## Essais

- `make -C tests/bug` : le vrai code de la radio (`bugctl.c`) face à la vraie logique du module
  (`bugcat.c`). 233 416 contrôles, 0 échec. Le titre arrive entier et une seule fois quel que soit le
  message perdu en route, dans un sens ou dans l'autre ; chaque cause d'échec est dite ; l'issue d'une
  déclaration plus ancienne n'est pas prise pour celle de la nouvelle ; 200 000 commandes quelconques ne
  font rien déborder. La liaison coupée 0,2 s ou 3 s à chaque instant de la déclaration, messages en
  attente perdus ou non : un ticket, un seul, y compris quand la coupure emporte « ticket créé » ; le
  module qui redémarre pendant la coupure reprend le travail ; une liaison absente dix secondes ou qui
  ne tient pas est dite, sans attente sans fin. Puis 72 tickets, écrits depuis des journaux de toutes tailles et relus comme
  GitHub les lirait (`verifier.py`, 4 546 contrôles, 0 échec) : JSON et UTF-8 stricts, moins de
  65 536 octets par message, aucune ligne perdue ni doublée d'un message à l'autre, aucun des noms à
  masquer (chaque forme de ligne y est), bloc du journal effacé pendant la lecture, radio qui se tait
  au milieu, journal qui continue de s'écrire.
- `tests/pageqemu/lancer.sh` : le vrai envoi (`bug.c`) sur un ESP32 émulé, vers un faux GitHub tenu
  par le Mac (`faux_github.py`), qui garde chaque requête. 106 contrôles, 0 échec, dont 36 nouveaux :
  le ticket et ses trois commentaires reçus, le journal relu ligne pour ligne, le jeton en en-tête et
  nulle part dans les traces, la vérification du jeton sans ticket créé, le même titre redemandé qui ne
  crée pas de second ticket, chaque réponse de travers de GitHub (401, 403, 500, trop de demandes,
  injoignable), la radio sans journal. Le même avec un module sans mémoire externe (`SANS_EXT=1`) : un
  seul message de 8 Ko, 106 contrôles, 0 échec.
- `tests/pageqemu/github_vrai.sh` : depuis l'ESP32 émulé, la connexion chiffrée au vrai
  `api.github.com`, avec les autorités de certification que le module connaît, et un jeton inventé :
  GitHub le refuse (401) comme attendu, rien n'est créé. Il reste 4 672 octets de pile sur 8 192 à la
  tâche qui s'en charge. `api.github.com` n'a pas le même certificat que `github.com`, d'où cet essai.
- Une relecture indépendante du code, avant ces derniers essais. Elle a trouvé, et tout cela est
  corrigé : des noms qui sortaient encore dans le ticket (réseaux des voisins, appareils Bluetooth vus
  ou reliés auparavant, titres joués) ; une écriture en mémoire au mauvais endroit quand le module n'a
  plus de place pour ouvrir la connexion ; le Wi-Fi coupé sous l'envoi par une mise en veille ; un
  second ticket créé par « Réessayer » quand la réponse du premier s'était perdue ; un titre fait
  d'espaces qui ouvrait la fenêtre de suivi pour rien.
- Le journal du poste du 26/12/2026 (lu par l'autre session de travail) : la liaison y tombe 187 ms
  au premier démarrage du Wi-Fi. Avant correction, la déclaration d'un bug aurait affiché « liaison
  perdue » à ce moment-là alors que le module créait le ticket. Corrigé dans `bugctl.c` (attente du
  module, titre renvoyé) et dans `bug.c` (l'état du poste et celui du journal redemandés jusqu'à trois
  fois, sans quoi le ticket pouvait partir sans journal). Essayé au banc seulement : le saut lui-même
  ne se reproduit pas sur l'ESP32 émulé.
- Avec votre identité GitHub, depuis le Mac : un ticket sans titre est bien refusé par un statut 422,
  sans que rien soit créé. C'est ce sur quoi repose la vérification du jeton.
- Simulateur : le bouton, le clavier, la fenêtre (en cours, ticket créé, chaque échec), le module trop
  ancien, le libellé « Version 0.99.0 disponible » qui tient toujours dans son bouton, plus étroit.
  `SIM_BUG` et l'écran `bug` : `sim/README.md`. Ses quatre essais passent.
- La section Bugs de la page, dans Chrome, face à `tests/page/faux_poste.py` : jeton déposé, refusé,
  effacé en deux temps, lien du dernier ticket ; aucune erreur dans la console.
- Tous les autres bancs repassent : ampli, btduo, btmaj, btveille, codec, dab, effets, egaliseur,
  ethernet, horloge, journal, majauto, modem, replay, sons, wifi ; veille : 2 418 contrôles, dont le
  poste qui ne s'endort pas tant qu'un ticket est en route.

**Non essayé** : tout ce qui demande le poste. La saisie du titre sur la vraie dalle ; l'envoi de
60 Ko en HTTPS avec le Bluetooth allumé, et la mémoire interne du module à ce moment-là ; la demi-seconde
que prend le rangement du journal au moment de valider. **Aucun vrai ticket n'a été créé** : votre
dépôt n'en a toujours aucun, et le flux de travail du courriel n'a jamais tourné.

## Vérifier ensuite

1. Réglages → Infos : radio 0.16.0, module 0.15.0, et le bouton « Déclarer un bug ».
2. Page du poste, section Bugs : coller le jeton. La pastille doit passer à « accepté par GitHub ».
3. Sur le poste, déclarer un bug d'essai, titre « Essai », **radio allumée depuis peu et sans replay
   ni radio en ligne en cours** : c'est le cas où le module démarre son Wi-Fi et où la liaison saute.
   Noter le temps que cela prend et ce que la fenêtre affiche.
4. Sur GitHub : le ticket, ses étiquettes, l'état, le journal (se termine-t-il par « bug: déclaré à
   l'écran : Essai » ?), les commentaires s'il y en a. Y chercher le nom de votre réseau Wi-Fi, celui
   d'un voisin, celui de votre téléphone et une adresse MAC entière : il ne doit pas y en avoir. **S'il
   en reste un, supprimez le ticket** (et non seulement fermez-le) et dites-moi la ligne.
5. Dans la minute : le commentaire de « github-actions », et le courriel.
6. Fermer le ticket d'essai. Si quelque chose manque, le journal du poste (page, section Journal,
   « Télécharger ») dit ce que le module a fait : lignes `M … bug:`.
