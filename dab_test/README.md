# dab_test — test du dongle DAB/DAB+ wRadio C100

Application en ligne de commande pour scanner et écouter la radio DAB+ avec le
dongle USB « DAB USB Dongle » (`16c0:05dc`, fabricant `yonghx`, module wRadio C100).

## Installation (macOS)

```sh
brew install libusb ffmpeg
python3 -m venv .venv
.venv/bin/pip install -r requirements.txt
```

## Utilisation

```sh
.venv/bin/python dabtest.py info              # firmware, identité, statut
.venv/bin/python dabtest.py scan              # balaye la bande III → stations.json
.venv/bin/python dabtest.py scan -c 7A,8C     # (re)scanne quelques canaux, fusionne
.venv/bin/python dabtest.py list              # stations connues
.venv/bin/python dabtest.py play "france inter"         # écoute (ffplay), Ctrl-C pour arrêter
.venv/bin/python dabtest.py play 12 -o rec.aac -d 60    # écoute + enregistre 60 s
.venv/bin/python dabtest.py play FIP --no-play -o fip.aac
.venv/bin/python dabtest.py time              # heure diffusée par chaque multiplex connu
.venv/bin/python dabtest.py time -p -c 5B     # mesure l'écart avec l'heure du Mac (attend le changement de minute)
```

`play` accepte le numéro affiché par `list`, le SId en hexadécimal ou un morceau du nom.
La ligne d'état indique le signal (0 = parfait), les superframes reçues, les AU
décodées / en erreur, les octets corrigés par Reed-Solomon et les pertes de synchro.

Un scan **complète** `stations.json` : un multiplex non capté lors d'un scan est
conservé. `--reset` repart de zéro. Si des canaux ne verrouillent que par moments,
c'est la réception (antenne, placement) ; relancer `scan -c <canal>` suffit.

## Organisation

| Fichier | Rôle |
|---|---|
| `c100.py` | pilote USB (bulk 0x02/0x82) : init, tune, FIC, MSC, start audio |
| `fic.py` | décodage FIC : FIG 0/0, 0/1 (débits), 0/2 (services), 0/9 (décalage local), 0/10 (date et heure UTC), 0/17 (genre), 1/0 et 1/1 (labels EBU Latin) |
| `dabplus.py` | superframes DAB+ : fire code, Reed-Solomon (120,110), AU → trames ADTS |
| `crc.py` | CRC-16 CCITT et fire code |
| `dabtest.py` | interface en ligne de commande |

## Protocole (firmware 10, identité `C2W`)

Une écriture sur EP 0x02 puis une lecture sur EP 0x82 ; réponse[0] = commande | 0x80.

| Commande | Requête | Réponse |
|---|---|---|
| echo | `00 00 00 00` | `80 'DAB'` |
| version | `01 00 00 00` | `81 00 00 <fw>` |
| identify | `02 00 00 00` | `82 'C2W'` (`'C2D'` = double antenne) |
| tune | `48 00` + kHz (u32 LE) | `C8 <1 = verrouillé> ..` |
| flux on/off | `43 00 00 <1/0> 00` | `C3 ..` |
| statut | `46 00 00 00` | `C6 00` + MSC, FIC, paquets, signal (u16 LE) |
| FIC | `44 00 80 01` | `C4 00 80 01` + 384 octets (12 FIB) |
| start audio | `49 00` + kHz (u32) + débit (u16) + sous-canal (u8) + `01` | `C9 ..` |
| MSC | `40 00` + n (u16) | `C0 00` + n (u16) + n octets |
| stop | `58 00 00 00` | `D8 ..` |

Le MSC se lit par CIF de 24 ms (débit × 3 octets). Le FIC arrive dès le verrouillage,
sans activer le flux.

Référence : [jvspier/dabplayplus](https://github.com/jvspier/dabplayplus) (`docs/protocol-c100-highlevel.md`).
