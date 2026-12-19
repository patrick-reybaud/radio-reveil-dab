# Mise à jour : radio 0.9.0 et module 0.8.0

19 décembre 2026. La radio trouve et installe elle-même ses mises à jour, publiées sur GitHub.

| Fichier | Carte | Version |
|---|---|---|
| `bt_modem.bin` | module Bluetooth et Wi-Fi (ESP32) | 0.8.0 |
| `radio_reveil.bin` | radio (STM32) | 0.9.0 |

**Cette version-ci s'installe encore à la main**, par la page web : Réglages → Infos → « Mise à jour
sans fil ». Envoyer le module d'abord, attendre qu'il soit confirmé, puis la radio. Les deux fichiers
contiennent tout ce que les précédents apportaient. Les suivantes arriveront toutes seules.

**Cela n'a pas tourné sur une carte.** Le téléchargement a été essayé sur un ESP32 émulé, face au
vrai GitHub ; les décisions de la radio, la signature, la veille et les écrans, sur Mac.

## Ce qui change

Réglages → Infos → **Mises à jour** :

- **Chercher une fois par jour** (actif d'origine). La radio le fait en veille, quand personne ne
  s'en sert, et jamais la nuit. Le module s'allume une minute, Bluetooth coupé ; l'écran ne change pas.
- **Une nouvelle version est annoncée** à l'allumage de la radio, un point ambre reste sur
  « Réglages », et la fenêtre dit en une ligne ce qu'elle change. « Installer » fait le reste : le
  module, puis la radio, qui redémarre. Compter quelques minutes.
- **Installer sans demander** (éteint d'origine). La radio s'en charge alors en veille, le jour, si
  aucun réveil ne sonne dans la demi-heure. Si l'on rallume le poste pendant ce temps, elle remet à
  plus tard.
- **Par la page web** : l'ancienne méthode, gardée en secours.

## Ce qui protège le poste

- **Signature.** Le module n'accepte que des fichiers décrits par une fiche signée, et dont
  l'empreinte est la bonne. La clé qui signe n'est pas sur GitHub : prendre le compte ne suffit pas.
- **Jamais en arrière.** Une version plus ancienne que celle en place est refusée.
- **Retour automatique.** Comme avant, une version de la radio qui ne démarre pas, ou perd le module,
  est remplacée par la précédente. Le module, lui, doit maintenant prouver qu'il sait encore aller
  sur GitHub (ou que sa page s'ouvre) pour garder sa nouvelle version.
- **Pas d'acharnement.** Une version refusée n'est plus installée d'office ; « Installer » reste
  possible. Si c'est le module qui n'a pas gardé la sienne, la radio reçoit quand même la sienne.
- **Les réveils d'abord.** Rien ne commence si un réveil tombe dans la demi-heure, même demandé. Si un
  réveil sonne, qu'un rappel attend ou que le minuteur tourne alors que tout est prêt, la radio attend
  pour redémarrer. Cela vaut aussi, maintenant, pour un fichier envoyé par la page web : avant, le
  redémarrage pouvait couper une sonnerie ou perdre un rappel.

Ce que cela ne voit pas : une version qui démarre, parle au module, et dont un réveil ne sonnerait
plus. D'où l'installation automatique éteinte d'origine.

## Vérifier sur le poste

- [ ] Réglages → Infos : « radio 0.9.0 · module 0.8.0 ».
- [ ] « Mises à jour », puis « Chercher maintenant » : « Le poste est à jour » en moins de trente
      secondes, radio en écoute, sans coupure du son (le refaire avec une enceinte Bluetooth).
- [ ] Laisser le poste en veille une minute et demie le jour : `update` sur la console, ou la
      fenêtre, dit l'heure de la recherche ; il se rendort.
- [ ] À la version suivante : « Installer », fenêtre ouverte, puis une autre fois avec
      l'installation automatique.
- [ ] **Avant d'allumer l'installation automatique** : un retour en arrière vu de ses yeux, sur une
      carte encore accessible par câble ([`BLUETOOTH_ESP32.md`](BLUETOOTH_ESP32.md), §10).

## Publier une version (sur le Mac)

```sh
cmake -S firmware -B firmware/build -G Ninja && ninja -C firmware/build
. ~/esp/esp-idf/export.sh && idf.py -C esp32 build
scripts/publier_maj.py --note "Ce qui change, en une ligne"                     # prépare et contrôle
git push
scripts/publier_maj.py --note "…" --publier --texte docs/MISE_A_JOUR_X.md       # les radios la trouvent
```

Augmenter d'abord les numéros (`FW_VERSION` dans `firmware/CM7/Core/Inc/main.h`, `PROJECT_VER` dans
`esp32/CMakeLists.txt`) : une version égale ou plus petite n'est pas installée. `--essai` publie une
version que les radios ne voient pas, à éprouver avec [`tests/majqemu`](../tests/majqemu/README.md).

La clé de signature est dans `~/.radio-reveil/signature_maj.pem`. **En garder une copie ailleurs, hors
du dépôt.** Perdue, les postes refusent les versions suivantes, et il faut en repasser par la page web.
