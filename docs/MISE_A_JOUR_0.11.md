# Mise à jour : radio 0.11.0 et module 0.9.0

24 décembre 2026. Le replay lit les émissions que Radio France ne publie qu'en M4A : *Affaires
sensibles*, la plupart des chroniques, les émissions de la nuit.

| Fichier | Carte | Version |
|---|---|---|
| `outputs/maj-0.11.0/bt_modem.bin` | module (ESP32) | 0.9.0 |
| `outputs/maj-0.11.0/radio_reveil.bin` | radio (STM32) | 0.11.0 |

Les deux vont ensemble, et le poste les installe l'un après l'autre (Réglages → Infos → Mises à
jour), le module d'abord. Avec un seul des deux, rien ne change par rapport à avant : c'est la radio
qui dit au module qu'elle sait lire ces émissions, et il ne les propose qu'à cette condition.

**Cela n'a pas tourné sur une carte.** Essayé sur Mac (`make -C tests/replay`) : la lecture des
fichiers M4A comparée octet pour octet à celle de ffmpeg (dont deux chroniques entières de Radio
France), des fichiers abîmés ou fabriqués pour nuire, et le lecteur de la radio avec son vrai
décodeur. Et sur un ESP32 émulé (`tests/rpqemu`), où le vrai code du module est allé chercher les
vraies émissions chez Radio France : aucun échec. Une relecture indépendante a suivi ; ce qu'elle a
trouvé est corrigé (une trame abîmée pouvait rendre muette la suite d'une émission).

## Ce qui change

**Les listes se remplissent, sans être complètes.** Mesuré le 24 décembre :

| | Avant | Maintenant |
|---|---|---|
| *Affaires sensibles*, 20 dernières diffusions | 1 écoutable | **19** |
| *Affaires sensibles*, 120 dernières diffusions (51 jours d'antenne) | 2 | **74** |
| France Inter, hier de 7 h à 10 h | 12 sur 19 | **16** sur 19 |
| France Inter, une journée entière | 37 sur 71 | **62** sur 71 |

Ce qui manque encore, et pourquoi :

- **Les morceaux d'une émission déjà présente en entier** (32 des 120). Radio France publie chaque
  *Affaires sensibles* trois fois : l'intégrale, le récit, l'invité. Avant la mi-novembre, l'Open
  API ne donne une page qu'à l'intégrale. Rien n'est perdu : l'intégrale contient les deux autres.
- **Les rediffusions** (14 des 120 : les vendredis, la semaine du 30 novembre, la nuit). L'Open API
  ne leur donne ni fichier ni page. Le site, lui, les rattache à la page de la première diffusion
  (2022, 2024…), qui a bien un fichier M4A ; le module ne lit pas encore cette liste-là.
- **Ce que Radio France ne met pas en réécoute** : la météo, le journal de 9 h (aucun fichier sur
  les douze derniers jours).

Comptées en jours d'antenne, 37 émissions sur 51 s'écoutent en entier ; restent 13 jours de
rediffusion et un jour coupé par la fin de la liste. Six de ces rediffusions ont été retrouvées dans
la liste du site, rattachées à une page plus ancienne ; les trois pages ouvertes ont bien un fichier.

L'appli de Radio France montre tout parce qu'elle lit la liste d'épisodes du site, qui remonte
jusqu'au début de l'émission (plus de 180 pages de 20). L'Open API ne donne que les diffusions à
l'antenne, sans lien vers l'original d'une rediffusion. Lire cette liste dans le module est la suite
possible : voir « Suite possible » plus bas.

La ligne « Radio France ne propose à la réécoute que … » compte donc encore ces diffusions-là.

**L'écoute d'une de ces émissions met quelques secondes de plus à démarrer** : le module lit d'abord
sa page sur le site, puis la table du fichier (600 Ko pour une heure). Six secondes sur l'ESP32
émulé ; sur le poste, avec le Bluetooth en même temps, peut-être dix. L'écran dit « Chargement… ».
Ensuite tout est comme avant : pause, curseur, −10 s et +10 s, et un saut loin dans l'émission
repart en une à deux secondes.

**Le son est meilleur** sur ces émissions : AAC à 192 kbit/s, contre 128 kbit/s pour les MP3.

Deux messages nouveaux, s'ils se présentent : « Radio France ne propose pas cette émission à la
réécoute » (sa page n'a pas de fichier) et « Cette émission est dans un format que le poste ne lit
pas ».

## Comment cela marche

L'Open API donne, pour chaque diffusion, soit un fichier MP3 (lu comme avant), soit seulement
l'adresse de sa page sur le site de Radio France. Pour celles-là :

1. le module lit la page jusqu'à l'adresse du fichier audio, qui s'y trouve dans les quinze premiers
   kilo-octets, et raccroche ;
2. il télécharge la table du fichier M4A, qui dit la taille et la place de chaque trame de son ;
3. il envoie les trames à la radio une à une, chacune derrière une étiquette de sept octets (ADTS)
   qui lui permet de s'y retrouver après un saut ;
4. la radio les décode avec le décodeur AAC qu'elle a déjà pour le DAB+. Celui du direct rend sa
   mémoire pendant ce temps et la reprend au retour : il n'y en a jamais deux ouverts.

Rien n'est enregistré, comme avant.

## Limites

- **Cela sort de l'API officielle** : le module lit les pages du site, comme un navigateur. Si Radio
  France change la forme de ses pages, ces émissions redeviendront « non proposées » ; le direct et
  les émissions en MP3 n'en dépendent pas.
- **Trois heures au plus** par émission (table de 2 Mo). Au-delà : « format que le poste ne lit pas ».
- **AAC ordinaire seulement** (AAC LC, à 48 ou 44,1 kHz) : c'est ce que publie Radio France. Un autre
  profil serait refusé. Les vidéos du site (`.mp4`) ne sont pas lues.
- **Le son demande une fois et demie le débit d'un MP3** (24 Ko par seconde au lieu de 16). Rien n'a
  pu dire si le Wi-Fi le tient quand une enceinte Bluetooth joue en même temps : c'est le premier
  point à vérifier.
- La durée d'un épisode n'est connue qu'une fois l'écoute lancée : la liste des épisodes d'une
  émission ne l'affiche pas pour ceux-là.

## Suite possible

Pour avoir tous les épisodes, rediffusions et années passées comprises, le module devrait lire la
liste d'épisodes du site au lieu de celle de l'Open API. Constaté le 24 décembre sur
*Affaires sensibles* :

| Source | Ce qu'elle contient | Poids |
|---|---|---|
| Page de l'émission sur le site (`?p=2`, `?p=3`…) | 20 épisodes par page, plus de 180 pages, les rediffusions rattachées à leur page d'origine ; chaque page d'épisode donne son M4A | 465 Ko par page ; les 20 adresses sont dans les 15 premiers Ko, les titres plus loin |
| La même liste en données (`__data.json?p=2`) | les mêmes 20 épisodes, avec titres et durées | 50 Ko, dans un format propre au site |
| Flux de podcast (`rss_13940.xml`) | 163 épisodes avec l'adresse directe du M4A ; chaque émission n'y paraît que quatre semaines après son passage à l'antenne | 450 Ko |

Le champ `podcast` de l'Open API, qui devrait donner l'adresse du flux, répond par une erreur.

**Fait depuis, dans le module 0.10.0** : il lit la liste en données du site et la complète par celle
de l'Open API. Voir [`MISE_A_JOUR_MODULE_0.10.md`](MISE_A_JOUR_MODULE_0.10.md).

## Vérifier ensuite

- [ ] Réglages → Infos : « radio 0.11.0 · module 0.9.0 ».
- [ ] Replay → ★ → *Affaires sensibles* : plusieurs dizaines d'épisodes, les plus récents en tête.
- [ ] En lancer un : le son vient en une dizaine de secondes, la durée s'affiche, le curseur avance.
- [ ] Curseur au milieu, puis −10 s, +10 s, pause : comme pour les autres émissions.
- [ ] Laisser finir, ou « Revenir au direct » : la radio reprend sans bruit ni retard.
- [ ] Une émission en MP3 (un journal) : rien de changé.
- [ ] Un épisode en AAC vers l'enceinte Bluetooth : pas de coupure.
- [ ] `replay status` sur la console pendant une écoute en AAC : « trames sautées » ne doit pas monter.
