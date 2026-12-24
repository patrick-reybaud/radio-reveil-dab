# Mise à jour : module 0.10.0 (radio inchangée, 0.11.0)

24 décembre 2026. La liste des épisodes d'une émission vient maintenant du site de Radio France,
complétée par l'Open API. Les rediffusions s'écoutent, chaque jour d'antenne a son émission, et la
touche « Épisodes plus anciens » répond en une à deux secondes au lieu de dix.

| Fichier | Carte | Version |
|---|---|---|
| `outputs/maj-0.11.0/bt_modem.bin` | module (ESP32) | 0.10.0 |
| `outputs/maj-0.11.0/radio_reveil.bin` | radio (STM32) | 0.11.0, la même qu'avant |

Seul le module change ; le poste n'installe que lui. Il lui faut la radio 0.11.0 : c'est elle qui
lit les fichiers M4A vers lesquels mène la liste du site. Avec une radio plus ancienne, le module se
comporte comme avant.

**Cela n'a pas tourné sur une carte.** Essayé sur Mac (`make -C tests/replay`) : la lecture de la
liste du site sur de vraies réponses et sur des réponses abîmées, la réunion des deux sources. Et
sur un ESP32 émulé (`tests/rpqemu`), où le vrai code du module a demandé les vraies listes à Radio
France et écouté ce qu'elles désignent : aucun échec. Une relecture indépendante a suivi ; ce
qu'elle a trouvé est corrigé (voir « Ce que la relecture a trouvé »).

## Ce qui change

Mesuré le 24 décembre sur *Affaires sensibles*, du 15 octobre au 23 décembre : 50 jours d'antenne,
119 diffusions.

| | Module 0.9.0 | Module 0.10.0 |
|---|---|---|
| Jours qui ont leur émission à écouter | 37 sur 50 | **50 sur 50** |
| Diffusions à écouter | 74 sur 119 | **88** sur 119 |
| Première page (les 20 plus récentes) | 19 | **20** |
| « Épisodes plus anciens », sur l'ESP32 émulé | 4 à 11 secondes | **1,5 seconde** |

Les 13 jours qui manquaient étaient des rediffusions. Les 31 diffusions qui restent sans fichier
sont toutes le récit ou l'invité d'une émission présente en entier.

**Les rediffusions s'écoutent.** L'Open API ne leur donne ni fichier ni page. Le site les rattache à
la page de leur première diffusion (2022, 2024…), qui a son fichier : le module passe par là.

**Ce qui reste sans fichier n'est plus compté comme manquant quand l'émission est là en entier.**
Radio France publie chaque *Affaires sensibles* en trois : l'intégrale, le récit, l'invité. Avant la
mi-novembre, seuls les intégrales ont une page. Le récit et l'invité de ces jours-là ne
s'affichent pas, et la ligne « Radio France ne propose à la réécoute que … » ne les compte plus :
ils sont dans l'intégrale, proposée juste à côté.

**La première ligne peut être l'émission de demain.** Quand la diffusion à venir est une
rediffusion, le site l'annonce déjà, et elle s'écoute déjà.

**Rien ne change pour les émissions que l'API donne en MP3** (les journaux de 7 h et de 8 h) :
même liste, même lecture qu'avant.

## Comment cela marche

Aucune des deux listes n'est complète. Le site a tous les épisodes qui ont une page, depuis le début
de l'émission (181 pages de 20 pour *Affaires sensibles*, jusqu'à 2012). L'Open API donne en MP3
des émissions qui n'ont pas de page sur le site (le journal de 7 h), et parfois le dernier épisode
d'une chronique avant que sa page ne paraisse.

À la première page d'une émission, le module :

1. demande la liste à l'Open API, comme avant ;
2. si elle donne tout en MP3, s'en tient à elle, et la suite viendra d'elle aussi ;
3. sinon lit la liste du site (50 Ko) et y reporte les MP3 que donne l'API pour les mêmes diffusions
   (l'heure de diffusion est la même des deux côtés, à la seconde) ;
4. rend la liste du site ainsi complétée, sauf si l'émission vit sur l'API : liste de l'API plus
   fournie, surtout en MP3, ou plus d'un épisode sur cinq qui n'a de fichier que par elle. Dans ce
   cas il rend la liste de l'API, et la suite viendra d'elle.

Aux pages suivantes d'une liste venue du site, il ne lit que le site. Si le site ne répond pas ou
change de forme, la première page retombe sur la liste de l'API, comme avec le module 0.9.0.

Un épisode de la liste du site s'écoute comme ceux de la version précédente : le module lit sa page
jusqu'à l'adresse du fichier, puis le fichier M4A.

## Ce que la relecture a trouvé

Tout est corrigé, et chaque cas a maintenant son essai.

- **Un journal pouvait perdre toutes ses pages après la première.** Le journal de 7 h n'a aucune
  page sur le site. Si l'API n'avait pas encore le MP3 du jour (19 sur 20), les deux listes étaient
  à égalité, celle du site l'emportait, et les pages suivantes, lues sur le site seul, étaient
  vides. Le choix regarde maintenant d'où viennent les fichiers, pas seulement leur nombre.
- **Une réponse faite pour nuire pouvait faire redémarrer le module** (cent crochets emboîtés
  suffisaient à faire déborder la pile) ou prendre la mémoire de l'écoute en cours. La forme d'une
  réponse est vérifiée avant sa lecture, pour l'Open API comme pour le site.
- **La demande au site ne se laissait pas interrompre** et pouvait, après une API très lente,
  dépasser le temps que la radio accorde. Elle se fait par pas d'une demi-seconde, dans un temps
  compté.
- **Une heure de diffusion démesurée** faussait les calculs : hors des bornes, elle vaut « inconnue ».
- **Deux contrôles du banc émulé ne prouvaient rien** (ils comparaient des numéros toujours neufs,
  et supposaient que la page 181 resterait la dernière) : refaits.

## Limites

- **Cela s'éloigne encore de l'API officielle** : la liste elle-même vient du site, dans un format
  qui lui est propre et qu'il peut changer sans prévenir. Le secours est la liste de l'API.
- **La radio garde 160 épisodes par émission** (huit pages). Pour *Affaires sensibles*, en trois
  morceaux par jour, cela fait trois mois. Le site remonte à 2012 ; aller plus loin demande de
  changer la radio, pas le module.
- **La première page met autant de temps qu'avant** : c'est l'Open API qui est lente, et le module
  l'interroge toujours en premier pour ne rien changer aux émissions en MP3.
- **La météo et le journal de 9 h restent sans réécoute** : le site sait qu'un son existe, mais ne
  leur donne pas de page où le prendre.
- **Le programme d'une journée** (l'écran d'accueil du replay) vient toujours de l'Open API seule :
  une rediffusion n'y apparaît pas. Elle est dans les épisodes de son émission.

## Vérifier ensuite

- [ ] Réglages → Infos : « radio 0.11.0 · module 0.10.0 ».
- [ ] Replay → ★ → *Affaires sensibles* : vingt épisodes, sans ligne « Radio France ne propose… ».
- [ ] « Épisodes plus anciens » : vingt de plus en quelques secondes ; un vendredi (rediffusion)
      est dans la liste et s'écoute.
- [ ] Répéter jusqu'à ce que la touche disparaisse : 160 épisodes au plus.
- [ ] Les épisodes d'un journal (7 h ou 8 h) : rien de changé, ils s'écoutent comme avant.
