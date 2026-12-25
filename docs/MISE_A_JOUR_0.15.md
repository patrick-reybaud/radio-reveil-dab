# Mise à jour : radio 0.15.0 et module 0.14.0

25 décembre 2026. Deux choses : un journal du poste, qui garde les traces de la radio et du module et
se lit dans un navigateur ; une page de configuration refaite, rangée par sections.

**Cela n'a pas tourné sur une carte.** Ce qui a été essayé, sur le Mac et sur un ESP32 émulé, est au
§ « Essais ». Ce qu'il reste à constater sur le poste est au § « Vérifier ensuite ».

## La page de configuration

Même adresse qu'avant : celle de l'onglet Réglages → Wi-Fi du poste. Cinq sections, dans une barre à
gauche sur un ordinateur, en onglets sur un téléphone :

| Section | Ce qu'on y fait |
|---|---|
| **État** | Voir d'un coup d'œil le poste, le module, le réseau et le journal : versions, heure, cause du dernier démarrage, ce qui s'écoute, tuner, téléphone et enceinte, mémoire libre, niveau du Wi-Fi |
| **Sonneries** | Déposer et supprimer les musiques du réveil et du minuteur (comme en 0.14.0) |
| **Radio France** | Donner ou effacer la clé de l'Open API (l'effacement se confirme maintenant en deux temps) |
| **Journal** | Lire, filtrer, suivre en direct et télécharger les traces |
| **Mise à jour** | Voir les versions en place ; envoyer un micrologiciel à la main, en secours (clé de la session) |

La page n'interroge que ce que la section affichée demande, et rien quand son onglet n'est pas au
premier plan. Tant qu'elle est ouverte et visible, le Wi-Fi du module reste allumé.

## Le journal

### Ce qu'il garde

Tout ce que les deux cartes écrivaient jusqu'ici sur leur port série, que plus personne ne lit boîtier
fermé : les traces de la radio (STM32) et celles du module (ESP32, y compris celles du Wi-Fi et du
serveur web d'ESP-IDF). Une ligne :

```
2026-12-25 14:03:22.123 R I bt: liaison établie, 3125 kHz, MISO sur D3, PRÊT sur D12
```

date et heure du poste, source (`R` radio, `M` module), niveau (`E` erreur, `W` avertissement, `I`
information), partie du logiciel, texte. Tant que l'horloge n'est pas réglée, la date est remplacée
par les secondes depuis le démarrage (`---------- +0000123.456`).

Il est rangé dans la mémoire externe de la radio (4 Mio, à côté des sonneries), en anneau : quand il
est plein, le plus ancien s'efface. À quelques centaines de lignes par jour, cela fait des semaines.
Il survit aux redémarrages, aux mises à jour et aux coupures de courant. Les traces du module passent
par la liaison et y sont rangées avec celles de la radio, à l'heure où le module les a écrites.

### Ce qu'il retient d'un plantage

C'est fait pour cela.

- **Radio.** Les dernières lignes attendent en mémoire vive, deux secondes au plus, avant d'aller en
  flash. Cette mémoire n'est effacée ni par le redémarrage ni par le chargeur : après un arrêt sur
  erreur ou un chien de garde, elles sont retrouvées et écrites, marquées `[avant le redémarrage]`.
  Une faute y laisse l'adresse de l'instruction (`pc`), celle de l'appelant (`lr`) et les registres
  de faute ; une assertion, le fichier et la ligne ; un chien de garde, une ligne d'erreur au
  démarrage suivant.
- **Module.** Ses traces vivent dans une mémoire que son redémarrage n'efface pas : celles qui
  n'étaient pas encore parties vers la radio partent après. Après un arrêt sur erreur, il écrit la
  cause, la tâche et la pile d'appels (des adresses).

Les adresses se traduisent en noms de fonctions avec les fichiers de la version, gardés dans
`outputs/maj-0.15.0/symboles/` :

```sh
arm-none-eabi-addr2line -pfiC -e outputs/maj-0.15.0/symboles/radio_reveil.elf 0x0802beef
xtensa-esp32-elf-addr2line -pfiC -e outputs/maj-0.15.0/symboles/bt_modem.elf 0x400d9e66 0x400dad7b
```

### Le lire

Section **Journal** de la page :

- **Journal du poste** : les dernières lignes d'abord ; « Charger plus ancien » remonte. Filtres par
  source et par niveau, recherche de texte, suivi en direct.
- **Direct du module** : ce que le module a encore en mémoire (12 Ko), sans passer par la radio.
  C'est ce qui reste lisible quand la radio ne répond pas, et la page y passe d'elle-même.
- **Télécharger** : un fichier texte avec l'état du poste, tout le journal et le direct du module.
  **C'est ce fichier qu'il faut garder ou envoyer quand quelque chose ne va pas.** Compter une minute
  pour un journal plein.

Le journal se lit sans code, comme les sonneries, par qui est sur le réseau de la maison. Il contient
le nom du réseau Wi-Fi, l'adresse du poste, le nom des téléphones et des enceintes reliés, ce qui
s'écoute. Il ne contient ni mot de passe du Wi-Fi, ni clé Radio France, ni clé de la session : la
radio écrivait cette dernière dans ses traces, elle ne sort plus que sur le port série.

### Ses limites

- **Sans la mémoire externe de la radio, pas de journal du poste** : la page le dit (« Mémoire
  externe : ne répond pas ») et il reste le direct du module.
- Les lignes que le module écrit dans le dixième de seconde qui précède sa mise en veille par la
  radio peuvent ne pas avoir eu le temps de partir : la veille coupe son alimentation logique.
- L'heure est celle du poste à la seconde près : son horloge ne donne pas les millièmes, qui ne
  valent que pour l'écart entre deux lignes.
- Trop de traces à la fois : chaque source a droit à 300 lignes d'un coup, puis à une par seconde.
  Le reste est écarté et compté (« 4 700 lignes écartées »). Une ligne qui se répète n'est écrite
  qu'une fois, avec le nombre de répétitions.
- Les compteurs que le module écrivait toutes les cinq secondes (paquets de la liaison, débit du
  son) ne vont pas au journal : ils l'auraient rempli en trois jours. Ils restent sur le port série ;
  le journal reçoit une ligne quand des paquets sont refusés.

## Compatibilité

Les deux fichiers s'installent ensemble par GitHub. Entre-temps, ou si l'un des deux est refusé :

- radio 0.15.0, module 0.13.0 : la radio tient son journal, sans les traces du module ; l'ancienne
  page ne sait pas le lire.
- radio 0.14.0, module 0.14.0 : la nouvelle page marche ; l'État n'a pas de carte « Poste », le
  Journal montre le direct du module seul et dit qu'il faut la radio 0.15.0.

## La clé Radio France : pourquoi elle se donne poste par poste

L'application de Radio France ne demande pas de clé parce qu'elle en porte une, celle de son éditeur,
pour un service qui lui est réservé. L'Open API, que le poste utilise, est la porte ouverte aux
autres : une clé par personne, avec un quota.

La clé n'est pas dans le micrologiciel parce que celui-ci est publié : le dépôt et les fichiers des
versions sont publics sur GitHub. Une clé mise dedans serait lisible par quiconque télécharge le
fichier, qui pourrait vider le quota ou la faire révoquer. Rien d'autre ne s'y oppose. Trois façons
d'en finir avec la saisie poste par poste, aucune n'est faite dans cette version :

1. **La mettre dans les fichiers publiés**, en acceptant ce risque. Le plus simple : chaque poste l'a
   dès sa mise à jour. Une clé donnée par la page garderait la priorité.
2. **Se passer de clé** : lire le site de Radio France, comme le poste le fait déjà pour la liste des
   épisodes et l'adresse des fichiers. Il reste à y lire la grille du jour et la liste des émissions.
   Plus long à écrire, et à la merci d'un changement du site.
3. **La passer d'un poste à l'autre** sur le réseau de la maison : un poste qui n'en a pas la demande
   à un poste qui en a une.

## Choix faits sans demander

- 4 Mio de journal, entre les zones de la mise à jour et celles des sonneries.
- Le journal se lit sans code de session, comme les sonneries.
- Les traces de mise au point périodiques du module restent hors du journal.
- Pas de bouton pour effacer le journal, ni pour redémarrer le poste depuis la page.
- Niveaux : environ quarante traces de la radio sont passées en erreur ou en avertissement d'après
  leur texte ; les autres sont des informations.
- La radio trace maintenant ce que fait l'utilisateur à gros traits : radio allumée ou éteinte,
  réveil qui sonne, rappel, arrêt, minuteur.

## Essais

- `make -C tests/journal` : le vrai code de la radio (journal, passage par la liaison) face à la
  vraie logique du module, flash externe et liaison simulées. 27 199 contrôles, 0 échec. Aucune ligne
  perdue ni doublée avec 0, 5 et 30 % de paquets perdus ; journal relu octet pour octet par la
  liaison avec 0, 10 et 30 % de pertes ; 60 coupures de courant au milieu d'une écriture, puis
  pendant un effacement et pendant un changement de bloc ; anneau rempli deux fois ; plantages avec
  et sans mémoire vive gardée ; flash absente ou qui lâche ; paquets et messages quelconques.
  Il a trouvé un défaut avant publication : les numéros de paquets, sur 8 bits, repassent par la même
  valeur tous les 256 échanges, et un côté devenu sourd passait alors pour avoir reçu. Corrigé.
- `tests/pageqemu/lancer.sh` : le vrai serveur du module et ses vraies traces sur un ESP32 émulé.
  70 contrôles, 0 échec, dont un bloc de 128 Ko lu en entier, la radio muette, et un arrêt sur erreur
  provoqué : au démarrage suivant, la cause, la tâche et la pile d'appels sont dans les traces, et la
  pile désigne la bonne ligne. Marge de la pile du serveur : 4 252 octets.
- La page, dans Chrome, face à `tests/page/faux_poste.py` : chaque section en largeur d'ordinateur et
  de téléphone ; un journal de 1,9 Mo ouvert en 0,4 s, remonté en entier (24 686 lignes identiques au
  journal brut), téléchargé en 12 s ; blocs effacés pendant la lecture ; radio muette puis revenue.
  Aucune erreur dans la console.
- Tous les autres bancs repassent : ampli, btduo, btmaj, btveille, codec, dab, effets, egaliseur,
  ethernet, horloge, majauto, modem, replay, sons, veille (2 399 contrôles, dont le journal rangé
  avant chaque sommeil), wifi ; simulateur : 4 essais sur 4.

**Non essayé** : la page face au vrai module dans un navigateur (les deux l'ont été séparément, contre
la même description des échanges) ; la flash externe et la liaison réelles ; le temps d'effacement
d'un bloc pendant qu'une sonnerie joue un fichier ; la mémoire vive de la radio après un vrai
chien de garde ; Safari et Firefox.

## Vérifier ensuite

1. Réglages → Infos : radio 0.15.0, module 0.14.0.
2. Ouvrir la page (adresse de l'onglet Wi-Fi). Section État : la carte « Poste » est remplie, la
   carte « Journal » donne une taille.
3. Section Journal : des lignes `R` et des lignes `M`, datées. Allumer et éteindre la radio : deux
   lignes `app:` arrivent en quelques secondes, suivi en direct coché.
4. « Télécharger », et garder le fichier : c'est le premier journal d'un vrai poste.
5. Mettre le poste en veille une minute, le rallumer, rouvrir la page : les lignes d'avant la veille
   sont toujours là, suivies de « modem rallumé ».
6. Si la carte « Poste » dit « Mémoire externe : ne répond pas », ou si le Journal reste vide : le
   dire, avec ce que montre « Direct du module ».
