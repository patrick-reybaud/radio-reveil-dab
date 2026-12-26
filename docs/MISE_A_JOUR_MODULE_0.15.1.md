# Mise à jour : module 0.15.1

26 décembre 2026. **Aucune enceinte Bluetooth ne marchait** : le module s'arrêtait à la première trame de son
envoyée, redémarrait, recommençait, et laissait le Bluetooth éteint au troisième arrêt. Publiée avec la radio
0.16.3 ([`MISE_A_JOUR_0.16_RECEPTION.md`](MISE_A_JOUR_0.16_RECEPTION.md)).

## Le défaut

Journal du poste, en reliant une enceinte :

```
17:20:20.689 M I bt: enceinte : SBC 44100 Hz, mode 4, bitpool 38
17:20:21.489 M E journal: cause : IntegerDivideByZero, tâche btstack, cœur 0, à l'adresse 0x400dc1e4 (version 0.15.0)
17:20:44.252 M E main: 3 arrêts sur erreur de suite : Bluetooth laissé éteint
```

L'adresse est celle de `fill_sbc()` (`esp32/main/bt.c`, ligne 256) : le code divisait par la longueur d'une
trame de son, demandée à l'encodeur. Or celui-ci ne la connaît qu'après avoir encodé une première trame, et
répond zéro jusque-là. La ligne date de la revue du 18 décembre (c13ff4b) : **tous les modules depuis
s'arrêtent avec n'importe quelle enceinte**. Le téléphone vers le poste n'est pas concerné.

Le banc d'essai ne l'a pas vu : son faux encodeur connaissait la longueur d'emblée, et une division par zéro
n'arrête pas un Mac.

## Ce qui change

- La longueur est calculée à la configuration (`esp32/main/sbclen.h`), les trames sont comptées : plus
  aucune division par la réponse de l'encodeur.
- Un paquet qui atteint quinze trames part, même s'il reste de la place. Il ne partait jamais dans ce cas, et
  le son se serait arrêté avec une enceinte qui accepte de longs paquets.
- Les dernières traces d'avant un arrêt sont lisibles : elles étaient encore dans le cache de la mémoire
  externe, et le journal rendait des caractères quelconques à leur place (défaut du module 0.14.1).

Le Bluetooth revient de lui-même après la mise à jour : rien à débrancher.

## Essais

| Essai | Résultat |
|---|---|
| `tests/btduo` : longueur calculée face au vrai encodeur de BTstack | 3 328 configurations, 0 écart ; l'encodeur répond bien zéro avant la première trame dans toutes |
| `tests/btduo` : faux encodeur rendu fidèle, division par zéro qui arrête le banc | l'ancien code s'arrête (« bt.c:256 : division by zero ») ; le nouveau passe les 21 scénarios, 343 trames par seconde pour 344 attendues, aucun paquet mal formé |
| `tests/pageqemu`, avec et sans mémoire externe, arrêt sur erreur provoqué | 107 contrôles bons les deux fois ; le module redémarre et ses traces sont retrouvées. L'émulateur n'a pas de cache : la correction des caractères illisibles n'y est donc pas prouvée |

Relu par une seconde session, qui a comparé la longueur au vrai encodeur sur 36 224 réglages : aucun écart.

**Pas essayé sur une vraie enceinte.** À vérifier sur le poste : relier l'enceinte, l'écouter quelques
minutes, puis la même chose avec le téléphone relié.
