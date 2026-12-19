# Mise à jour : radio 0.8.2

19 décembre 2026. Une correction de plus du toucher, par-dessus la 0.8.1. Le module ne change pas.

| Fichier | Carte | Version |
|---|---|---|
| `outputs/maj-0.8.2/radio_reveil.bin` | radio (STM32) | 0.8.2 |
| `outputs/maj-0.8.2/bt_modem.bin` | module (ESP32) | 0.7.1, le même fichier que dans `maj-0.8.1` |

- **La 0.8.1 est déjà installée** : envoyer seulement `radio_reveil.bin`.
- **Elle ne l'est pas** : envoyer ces deux fichiers à la place des siens ; tout ce que décrit
  [`MISE_A_JOUR_0.8.1.md`](MISE_A_JOUR_0.8.1.md) (favoris, son dans les listes, éclairage de nuit) y est.

**Cela n'a pas tourné sur une carte.** Essayé sur Mac avec la vraie interface dans le simulateur :
35 gestes (`sim/tests/test_touch.py`), dont 16 donnaient le mauvais résultat avant la correction.

## Ce qui change

**Un doigt qui quitte un bouton annule l'appui.** Jusqu'ici, le bouton agissait au relâchement où
que soit le doigt. Maintenant il s'éteint dès que le doigt s'en éloigne, et rien ne se passe ;
y revenir sans lever le doigt ne le rallume pas. Cela vaut aussi pour les onglets, les cartes des
réveils, les présélections (appui long compris), la croix des fenêtres et les menus déroulants.

**Un doigt posé à côté puis glissé sur un bouton ne le déclenche plus.** Même cause, même correction.

Trois précisions :

- Une marge de 2,5 mm autour de chaque bouton pardonne un doigt qui tremble au bord.
- Un interrupteur se fait toujours glisser du doigt, en travers. Les curseurs, les molettes et le
  disque des effets suivent toujours le doigt hors de leur bord.
- Le « clic » d'un bouton reste joué à l'appui : on l'entend donc même si l'on annule ensuite.

Sur l'écran d'un réveil qui sonne, glisser de SNOOZE à ARRÊTER ne fait plus rien : le réveil
continue de sonner. Avant, cela lançait le snooze.

## Vérifier ensuite

- [ ] Réglages → Infos : « Logiciel 0.8.2 ».
- [ ] Poser le doigt sur « Réglages », glisser vers le haut, lever : la touche s'éteint, rien ne s'ouvre.
- [ ] Appuyer normalement, vite, sur de petites touches (flèches, croix, − et +) : aucune ne doit
      être manquée. Si c'est le cas, la marge est à agrandir (`LEAVE_MARGIN`, `firmware/App/ui/ui.c`).
- [ ] Basculer un interrupteur d'un toucher, puis en le faisant glisser.
- [ ] Effets : tourner le disque en sortant du bord, le son suit toujours.
