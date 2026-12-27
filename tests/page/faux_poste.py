#!/usr/bin/env python3
"""Faux poste pour essayer la page de configuration (esp32/main/page.html) dans un navigateur.

    python3 tests/page/faux_poste.py [port]         # puis ouvrir http://127.0.0.1:8075/

Il sert la vraie page et répond comme le module (esp32/main/update.c) : état, liste des sons, dépôt
d'un MP3, suppression, clé Radio France, jeton GitHub, refus des micrologiciels hors mode mise à jour, état détaillé
(« /etat »), journal du poste par blocs (« /journal ») et traces en mémoire du module
(« /journal/module »). Les mêmes contrôles : en-tête « X-Tuner », adresse demandée en chiffres,
taille, nom déjà pris, emplacements, trois trames MP3 de suite. Les fichiers ne sont gardés qu'en
mémoire. Un dépôt est ralenti au débit de la liaison entre le module et la radio (FAUX_DEBIT, en
kilo-octets par seconde, 250 d'origine).

Le journal est un flux d'octets rangé par blocs numérotés, comme dans la flash du poste : des lignes
de la radio (R) et du module (M) aux trois niveaux, un démarrage sans horloge, une ligne abîmée par
une coupure de courant, et de nouvelles lignes qui s'ajoutent tant que le faux poste tourne. Quand il
y a trop de blocs, le plus ancien s'efface.

Comme le vrai, le faux poste ne traite qu'une requête à la fois ; il compte celles qui ont dû
attendre qu'une autre finisse (« GET /faux »), ce que la page ne doit jamais provoquer.

Variables :
    FAUX_MAJ=1       mode mise à jour lancé, clé 1234567890
    FAUX_ANCIEN=1    radio d'avant la version 0.14.0 : elle ne répond ni pour les sons, ni pour son
                     état, ni pour son journal
    FAUX_MUET=1      radio non reliée au module
    FAUX_BLOC        capacité d'un bloc du journal, en octets (8192 ; 131056 sur le poste)
    FAUX_MORCEAU     octets rendus au plus par « /journal » (4096 ; 16384 sur le poste)
    FAUX_PREMIER     numéro du plus ancien bloc au départ (12)
    FAUX_BLOCS       blocs remplis au départ (4,5), FAUX_GARDE : blocs gardés au plus (7)
    FAUX_ADRESSE     adresse où écouter (127.0.0.1). Celle du Mac sur le réseau local, pour essayer la page
                     comme sur le poste : le navigateur n'y tient plus la page pour sûre (ni partage, ni
                     presse-papiers moderne, ni micro)
    FAUX_RYTHME      secondes entre deux lignes nouvelles (1.5 ; 0 : aucune)

Pour changer d'état sans relancer : « POST /faux?muet=1 », « ?ancien=1 », « ?maj=1 », « ?essai=1 »
(0 pour revenir), « ?ligne=<texte> » ajoute une ligne d'erreur de la radio au journal, « ?ticket=<n> » fait
comme si le poste venait de créer le ticket n° <n>, « ?enceinte=0 » détache l'enceinte (1 pour revenir). Un jeton qui contient « refus » ou « droit » est mal reçu.
"""
import json
import os
import random
import re
import socket
import ssl
import subprocess
import sys
import tempfile
import threading
import time
from datetime import datetime, timedelta
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

PAGE = os.path.join(os.path.dirname(__file__), "..", "..", "esp32", "main", "page.html")
PLACES, MAXI = 8, 8 * 1024 * 1024
DEBIT = int(os.environ.get("FAUX_DEBIT", "250")) * 1000
CLE = "1234567890"
CAP = int(os.environ.get("FAUX_BLOC", "8192"))
MORCEAU = int(os.environ.get("FAUX_MORCEAU", "4096"))
PREMIER = int(os.environ.get("FAUX_PREMIER", "12"))
BLOCS = float(os.environ.get("FAUX_BLOCS", "4.5"))
GARDE = int(os.environ.get("FAUX_GARDE", "7"))
RYTHME = float(os.environ.get("FAUX_RYTHME", "1.5"))
MODULE_MAX = 12 * 1024
REFUS = "Requête refusée : ouvrez la page par l'adresse affichée sur le poste."

etat = {"maj": bool(os.environ.get("FAUX_MAJ")), "ancien": bool(os.environ.get("FAUX_ANCIEN")),
        "muet": bool(os.environ.get("FAUX_MUET")), "essai": False}
sons = {}           # emplacement -> (nom, contenu)
rf = {"cle": ""}
gh = {"jeton": "", "ticket": 0}     # jeton GitHub et dernier ticket (module 0.15.0)
# réglage du poste avec son enceinte (synchro.c) : phase 0 sans enceinte, 1 prête, 2 bips en cours
enceinte = {"phase": 1, "mode": 0, "retard": 350, "poste": 0, "enceinte": 0, "mesure": False,
            "np": 0, "ne": 0, "propre": int(os.environ.get("FAUX_PROPRE", 127))}     # volume propre de l'enceinte : -1 pas su, -2 ne se règle pas
enceinte_fin = [0.0]
demandes = []       # bips demandés
bilans = []         # « BILAN … », ce que la page a dit de ses mesures
# télécommande (tele.c du module, telctl.c de la radio) : ce que montre le poste, ses touches, ses stations
STATIONS = [(0xF224, "FIP"), (0xF22A, "FIP JAZZ"), (0xF229, "FIP ROCK"), (0xF202, "FRANCE CULTURE"), (0xF206, "FRANCE INFO"),
            (0xF201, "FRANCE INTER"), (0xF203, "FRANCE MUSIQUE"), (0xF21A, "FRANCE BLEU PROVENCE"), (0xF2F8, "MOUV'"),
            (0xF210, "MON PETIT INTER"), (0xF8E1, "NOSTALGIE"), (0xF8D2, "NRJ"), (0xF21C, "RADIO CLASSIQUE"),
            (0xF8A3, "RADIO \"GUILLEMETS\" & <b>"), (0xF213, "RFI"), (0xF8F2, "RTL"), (0xF8F4, "TSF JAZZ")]
TEXTES = {0xF201: "Le 7/9.30 avec les invités de la matinale et le journal de 8 heures",
          0xF224: "So What · Miles Davis", 0xF203: "Musique matin"}
tel = {"mode": 1, "vol": 30, "max": 90, "src": "D", "sid": 0xF201, "web": "",
       "presets": [["D", "FRANCE INTER"], ["-", ""], ["D", "FIP"], ["W", "Radio Meuh"], ["-", ""], ["-", ""], ["-", ""], ["-", ""]],
       "sig": 0xB00B, "liste_du": 0xB00B, "ordres": [], "lectures": 0, "listes": 0, "age": -1, "telephone": False}
trace = []
T0 = time.time()

# ---------------------------------------------------------------- journal

verrou = threading.Lock()       # le journal et le tampon du module
flux = bytearray()              # octets du journal encore présents
base = (PREMIER - 1) * CAP      # position dans le flux du premier octet gardé (début d'un bloc)
module = bytearray()            # tampon du module, au format d'ESP-IDF
hasard = random.Random(1975)

RADIO = [
    ("I", "bt", "← HELLO bt_modem 0.14.0 cablage A"),
    ("I", "bt", "liaison établie, 3125 kHz, MISO sur D3, PRÊT sur D12"),
    ("I", "radio", "station : FRANCE INTER (bloc 11D), 96 kbit/s"),
    ("I", "radio", "station : FIP (bloc 11D), 88 kbit/s"),
    ("I", "radio", "signal : -71 dBm, 0 erreur sur 250 trames"),
    ("I", "app", "réveil 1 armé pour 07:00, sonnerie « Cloche »"),
    ("I", "app", "volume 12"),
    ("I", "power", "mise en veille, écran éteint"),
    ("I", "power", "réveil par le toucher, 14 ms"),
    ("I", "bt", "modem en veille"),
    ("I", "bt", "modem rallumé"),
    ("I", "clock", "horloge réglée par le DAB+, écart de 2 s"),
    ("I", "rp", "écoute : France Culture, « Les Pieds sur terre », 28 min"),
    ("I", "maj", "recherche d'une mise à jour : la version 0.15.0 est la dernière"),
    ("I", "sons", "son 2 « Debout les gars » : 3 412 Ko, contrôle bon"),
    ("W", "radio", "signal perdu depuis 3 s, nouvelle recherche du bloc 11D"),
    ("W", "bt", "modem muet depuis 30 s : relance 1 sur 3"),
    ("W", "rp", "tampon vide pendant 800 ms, la lecture reprend"),
    ("W", "usb", "le tuner a mis 2 400 ms à répondre"),
    ("E", "bt", "liaison perdue"),
    ("E", "radio", "tuner débranché : plus de réponse sur l'USB"),
    ("E", "sons", "son 4 illisible (3 erreurs de lecture) : la cloche sonne à sa place"),
]
MODULE = [
    ("I", "main", "commande : WSTAT"),
    ("I", "link", "câblage A : 48 211 paquets reçus corrects (+2 140), 0 refusés (+0), 48 198 des nôtres acquittés (+2 139)"),
    ("I", "wifi", "relié à « Maison », canal 6, -58 dBm"),
    ("I", "esp_netif_handlers", "sta ip: 192.168.1.42, mask: 255.255.255.0, gw: 192.168.1.1"),
    ("I", "bt", "téléphone relié : Pixel 8, A2DP en 44 100 Hz"),
    ("I", "bt", "enceinte : aucune"),
    ("I", "replay", "liste : 20 épisodes en 640 ms (site 20, API 12)"),
    ("I", "maj", "/sons : liste envoyée"),
    ("W", "wifi", "réseau perdu (raison 200), nouvel essai dans 2 s"),
    ("W", "link", "événement perdu (file pleine) : WFOUND -81 1 Livebox-4F20"),
    ("W", "bt", "téléphone : 3 paquets de son en retard"),
    ("E", "replay", "Radio France ne répond pas (délai dépassé après 8 s)"),
    ("E", "bt", "connexion à l'enceinte refusée, cause 0x04"),
]


def choisir(liste):
    """Une ligne au hasard : surtout des infos, quelques avertissements, de rares erreurs."""
    tirage = hasard.random()
    niveau = "E" if tirage < 0.04 else "W" if tirage < 0.14 else "I"
    return hasard.choice([x for x in liste if x[0] == niveau])


def ecrire(octets):
    """Ajoute au flux du journal ; le plus ancien bloc s'efface s'il y en a trop."""
    global base
    flux.extend(octets)
    while (base + len(flux) - 1) // CAP + 1 - (base // CAP + 1) + 1 > GARDE:
        del flux[:CAP]
        base += CAP


def ligne_radio(quand, source, niveau, origine, texte, date=True):
    if date:
        tete = quand.strftime("%Y-%m-%d %H:%M:%S.") + "%03d" % (quand.microsecond // 1000)
    else:
        tete = "---------- +%011.3f" % quand
    l = ("%s %s %s %s: %s" % (tete, source, niveau, origine, texte)).encode()
    if len(l) % 2 == 0:
        l += b" "               # la flash du poste s'écrit par nombre pair d'octets, retour à la ligne compris
    return l + b"\n"


def ligne_module(niveau, origine, texte, recul=0):
    """Une trace dans le tampon du module, datée de son horloge (`recul` millisecondes plus tôt)."""
    module.extend(("%s (%d) %s: %s\n" % (niveau, horloge() - recul, origine, texte)).encode())
    if len(module) > MODULE_MAX:
        del module[:len(module) - MODULE_MAX]       # coupe au milieu d'une ligne, comme un tampon circulaire


def horloge():
    return int((time.time() - T0) * 1000) + 754321


def remplir():
    """Le journal tel qu'on le trouve à l'ouverture de la page."""
    cible = int(BLOCS * CAP)
    lignes, quand, coupure = [], datetime.now() - timedelta(seconds=2), False
    taille = 0
    while taille < cible:
        if len(lignes) == 60 and not coupure:
            # un démarrage après une coupure de courant : la ligne en cours d'écriture est abîmée, puis
            # l'horloge n'est pas réglée tant que le DAB+ ne l'a pas donnée
            coupure = True      # (les lignes se préparent de la plus récente à la plus ancienne)
            lignes.append(ligne_radio(8.2, "M", "I", "main", "modem Bluetooth du radio-réveil, version 0.14.0", date=False))
            for n, (niv, org, txt) in enumerate(reversed([
                    ("I", "main", "Radio-réveil 0.15.0 (Dec 25 2026 12:00:00), cœur 200 MHz, bus 100 MHz"),
                    ("W", "main", "démarrage après une coupure de courant : horloge à régler"),
                    ("I", "journal", "bloc 14 repris à la position 3 318, 1 ligne abîmée"),
                    ("I", "main", "prêt, 42 stations, tas libre 61234"),
                    ("I", "bt", "liaison établie, 3125 kHz, MISO sur D3, PRÊT sur D12"),
                    ("I", "radio", "station : FRANCE INTER (bloc 11D), 96 kbit/s")])):
                lignes.append(ligne_radio(6.812 - n * 1.07, "R", niv, org, txt, date=False))
            quand -= timedelta(seconds=9)
            lignes.append(quand.strftime("%Y-%m-%d %H:%M:%S.").encode()[:-2] + b"\xff\xff\xff\xff\xff\xff\n")
        elif hasard.random() < 0.3:
            niv, org, txt = choisir(MODULE)
            lignes.append(ligne_radio(quand, "M", niv, org, txt))
        else:
            niv, org, txt = choisir(RADIO)
            lignes.append(ligne_radio(quand, "R", niv, org, txt))
        taille += len(lignes[-1])
        quand -= timedelta(seconds=hasard.choice([0.02, 0.4, 2, 7, 31, 95, 240, 600]))
    lignes.reverse()
    tout = b"".join(lignes)
    ecrire(tout[len(tout) - cible:])    # le bloc le plus ancien commence au milieu d'une ligne
    for n in range(40, 0, -1):
        ligne_module(*choisir(MODULE), recul=n * 4700 + hasard.randrange(900))


def vivre():
    """De nouvelles lignes tant que le faux poste tourne."""
    n = 0
    while RYTHME > 0:
        time.sleep(RYTHME)
        with verrou:
            n += 1
            if n % 3 == 0:
                niv, org, txt = choisir(MODULE)
                ligne_module(niv, org, txt)
                if not (etat["muet"] or etat["ancien"]):
                    ecrire(ligne_radio(datetime.now(), "M", niv, org, txt))
            elif not (etat["muet"] or etat["ancien"]):
                niv, org, txt = choisir(RADIO)
                ecrire(ligne_radio(datetime.now(), "R", niv, org, "%s (n° %d)" % (txt, n)))


def blocs():
    """(premier, dernier, rempli) : numéros des blocs présents, octets écrits dans le dernier."""
    premier = base // CAP + 1
    fin = base + len(flux)
    dernier = max(premier, (fin - 1) // CAP + 1)
    return premier, dernier, fin - (dernier - 1) * CAP


# ---------------------------------------------------------------- sons

def trame(b, i):
    """Longueur de la trame MP3 (couche III) en b[i], 0 si ce n'en est pas une : comme audio/sons.c."""
    if i + 4 > len(b) or b[i] != 0xFF or (b[i + 1] & 0xE0) != 0xE0:
        return 0
    ver, layer, br, sr = b[i + 1] >> 3 & 3, b[i + 1] >> 1 & 3, b[i + 2] >> 4, b[i + 2] >> 2 & 3
    if ver == 1 or layer != 1 or br in (0, 15) or sr == 3:
        return 0
    kbps = ([0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320] if ver == 3 else
            [0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160])[br]
    hz = [44100, 48000, 32000][sr] >> (0 if ver == 3 else 1 if ver == 2 else 2)
    return (144000 if ver == 3 else 72000) * kbps // hz + (b[i + 2] >> 1 & 1)


def est_mp3(b):
    for i in range(min(len(b), 262144)):
        a = trame(b, i)
        c = a and trame(b, i + a)
        if c and trame(b, i + a + c):
            return True
    return False


def nettoyer(nom):
    """Comme sonscat_clean_name, en plus simple : caractères des polices de la radio, 30 octets."""
    nom = re.sub(r"\.[^.]{1,4}$", "", nom)
    nom = "".join(c if (0x20 <= ord(c) <= 0x7E or 0xA0 <= ord(c) <= 0x17F) else " " for c in nom)
    nom = nom.replace("_", " ").replace('"', "'").replace("\\", "-").replace("/", "-")
    nom = re.sub(r" +", " ", nom).strip()
    while len(nom.encode()) > 30:
        nom = nom[:-1]
    return nom.strip() or "Son"


# ---------------------------------------------------------------- serveur

une = threading.Lock()          # une requête à la fois, comme le serveur du module
compte = {"requetes": 0, "attentes": 0, "en_cours": 0}
compte_verrou = threading.Lock()


class Poste(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        trace.append(fmt % args)
        del trace[:-200]
        if not os.environ.get("FAUX_SILENCE"):
            sys.stderr.write("  %s\n" % (fmt % args))

    def repondre(self, code, texte, genre="text/plain; charset=utf-8", entetes=()):
        corps = texte if isinstance(texte, (bytes, bytearray)) else texte.encode()
        self.send_response(code)
        self.send_header("Content-Type", genre)
        self.send_header("Content-Length", str(len(corps)))
        self.send_header("Cache-Control", "no-store")
        for k, v in entetes:
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(corps)

    def de_notre_page(self):
        hote = self.headers.get("Host", "")
        return self.headers.get("X-Tuner") is not None and re.fullmatch(r"\d+\.\d+\.\d+\.\d+(:\d+)?", hote)

    def un_seul(self, faire):
        """Sert la requête quand la précédente est finie, et note si elle a dû attendre."""
        with compte_verrou:
            compte["requetes"] += 1
            if compte["en_cours"]:
                compte["attentes"] += 1
                sys.stderr.write("  !! deux requêtes à la fois : %s\n" % self.path)
            compte["en_cours"] += 1
        try:
            with une:
                faire()
        finally:
            with compte_verrou:
                compte["en_cours"] -= 1

    def do_GET(self):
        chemin = urlparse(self.path).path
        if chemin == "/faux":       # propre au faux poste, hors du compte
            with compte_verrou:
                self.repondre(200, json.dumps({**compte, **etat, "blocs": blocs(), "tel": tel, "bilans": bilans, "demandes": demandes}), "application/json")
            return
        self.un_seul(self.servir_get)

    def do_POST(self):
        if urlparse(self.path).path == "/faux":
            q = parse_qs(urlparse(self.path).query)
            self.lire(False)
            with verrou:
                for k in etat:
                    if k in q:
                        etat[k] = q[k][0] not in ("0", "")
                if "ligne" in q:
                    ecrire(ligne_radio(datetime.now(), "R", "E", "essai", q["ligne"][0]))
                if "enceinte" in q:
                    enceinte["phase"] = int(q["enceinte"][0])
                if "propre" in q:               # volume propre de l'enceinte
                    enceinte["propre"] = int(q["propre"][0])
                if "ticket" in q:
                    gh["ticket"] = int(q["ticket"][0])
                if "reveil" in q:               # 2 : un réveil sonne, 3 : le minuteur
                    tel["mode"] = int(q["reveil"][0])
                if "touche" in q:               # « 2:D:FRANCE CULTURE » : une touche rangée sur le poste
                    n, k, nom = q["touche"][0].split(":", 2)
                    tel["presets"][int(n) - 1] = [k, nom]
                    tel["sig"] += 1
                if "tel" in q:                  # « oubli » : la liste des ordres reçus repart de zéro
                    del tel["ordres"][:]
                if "age" in q:                  # la radio n'a rien redit depuis tant de millisecondes (-1 : elle parle)
                    tel["age"] = int(q["age"][0])
                if "vol" in q:                  # la molette du poste
                    tel["vol"] = int(q["vol"][0])
                if "telephone" in q:            # un téléphone joue sur le poste, en marche ou en veille
                    tel["telephone"] = q["telephone"][0] == "1"
            self.repondre(200, json.dumps(etat), "application/json")
            return
        self.un_seul(self.servir_post)

    def muette(self):
        return etat["muet"] or etat["ancien"]

    def servir_get(self):
        u = urlparse(self.path)
        chemin, q = u.path, parse_qs(u.query)
        if chemin == "/":
            with open(PAGE, encoding="utf-8") as f:
                self.repondre(200, f.read(), "text/html; charset=utf-8")
        elif chemin == "/status":
            cle = "absente" if not rf["cle"] else "enregistrée, acceptée par Radio France"
            # comme le faux GitHub du banc : le jeton décide de ce que « GitHub » en dit
            j = gh["jeton"]
            jeton = ("absent" if not j else "enregistré, mais refusé par GitHub" if "refus" in j
                     else "enregistré, mais sans le droit de créer un ticket" if "droit" in j else "enregistré, accepté par GitHub")
            self.repondre(200, json.dumps({
                "modem": "0.15.0", "codec": "en sommeil", "rf": cle, "gh": jeton, "depot": "patrick-reybaud/radio-reveil-dab",
                "ticket": gh["ticket"], "maj": etat["maj"], "essai": etat["essai"],
                "cle": self.headers.get("X-Update-Key") == CLE, "lien": not etat["muet"], "ssid": "Maison",
                "ip": "127.0.0.1", "quoi": "", "fait": 0, "total": 0, "msg": ""}), "application/json")
        elif chemin == "/sons":
            if self.muette():
                time.sleep(0 if etat["muet"] else 3)
                self.repondre(200, '{"ok":false}', "application/json")
                return
            self.repondre(200, json.dumps({"ok": True, "places": PLACES, "max": MAXI, "sons": [
                {"i": i, "octets": len(c), "nom": n} for i, (n, c) in sorted(sons.items())]}, ensure_ascii=False),
                "application/json")
        elif chemin in ("/etat", "/journal", "/journal/module", "/tel") and not self.de_notre_page():
            self.repondre(403, REFUS)
        elif chemin == "/etat":
            self.servir_etat()
        elif chemin == "/tel":
            self.servir_tel(u.query == "l=1")
        elif chemin == "/journal":
            self.servir_journal(q)
        elif chemin == "/journal/module":
            with verrou:
                corps, h = bytes(module), horloge()
            self.repondre(200, corps, entetes=[("X-Horloge", str(h))])
        else:
            self.repondre(404, "Rien ici.")

    def servir_synchro(self, demande):
        """Comme synchro.c du module et la radio : « ETAT », « BIPS n [poste enceinte] », « ESSAI n », « REGLE retard poste
        enceinte mesuré », « MODE m ». Volume maximal du poste : 90, soit -5 dB pour lui et -2,5 dB pour l'enceinte."""
        e = enceinte
        if demande.startswith("BILAN "):
            bilans.append(demande[6:])
            self.repondre(200, "Noté.")
            return
        if self.muette():
            time.sleep(0 if etat["muet"] else 2.5)
            self.repondre(409, "La radio n'est pas reliée au module." if etat["muet"] else
                          "Le poste ne répond pas : il faut la version 0.18.2 de la radio, et qu'elle soit allumée.")
            return
        time.sleep(0.05)
        if e["phase"] == 2 and time.time() > enceinte_fin[0]:
            e.update(phase=1, np=0, ne=0)
        b, r, m = (re.fullmatch(x, demande) for x in (r"(?:BIPS|ESSAI) (\d+)(?: (-?\d+) (-?\d+))?", r"REGLE (\d+) (-?\d+) (-?\d+) ([01])", r"MODE ([0-3])"))
        if b and int(b[1]) <= 30:
            if not e["phase"]:
                self.repondre(409, "Aucune enceinte n'est reliée au poste.")
                return
            demandes.append(demande)
            e["phase"] = 2 if int(b[1]) else 1
            e["np"], e["ne"] = (min(int(b[2] or -125), -50), min(int(b[3] or -125), -25)) if int(b[1]) else (0, 0)
            enceinte_fin[0] = time.time() + 1 + 4 * int(b[1])
        elif r and int(r[1]) <= 1000 and -250 <= int(r[2]) <= 0 and -250 <= int(r[3]) <= 0:
            e.update(retard=int(r[1]), poste=int(r[2]), enceinte=int(r[3]), mesure=r[4] == "1")
        elif m:
            e["mode"] = int(m[1])
        elif demande != "ETAT":
            self.repondre(400, "Demande incomprise.")
            return
        self.repondre(200, json.dumps(e), "application/json")

    def servir_tel(self, liste):
        """Comme tele.c du module : l'état que la radio a poussé ; avec « l=1 », les touches et les stations,
        une lecture après que le poste a dit que les siennes ont changé (le temps qu'il les renvoie)."""
        t = tel
        t["lectures"] += 1
        t["listes"] += liste
        if etat["muet"]:
            self.repondre(200, '{"etat":false,"lien":false}', "application/json")
            return
        if etat["ancien"]:
            self.repondre(200, '{"etat":false}', "application/json")
            return
        marche, dab = t["mode"] == 1, t["mode"] == 1 and t["src"] == "D"
        nom = (dict(STATIONS).get(t["sid"], "") if t["src"] == "D" else t["web"]) if marche else ""
        texte = (TEXTES.get(t["sid"], "") if t["src"] == "D" else "Un titre · Une artiste") if marche else ""
        d = {"etat": True, "age": t["age"] if t["age"] >= 0 else int((time.time() - T0) * 1000) % 10000, "mode": t["mode"], "vol": t["vol"], "max": t["max"],
             "n": len(STATIONS), "sig": "%X" % t["sig"], "sid": "%X" % (t["sid"] if dab else 0),
             "src": t["src"] if marche else "-", "nom": nom, "texte": texte}
        if t["telephone"] and t["mode"] < 2:
            d.update(sid="0", src="T", nom="Pixel 8", texte="Blue in Green · Miles Davis")
        if liste:
            if t["liste_du"] == t["sig"]:
                d["presets"] = [{"k": k, "nom": n} for k, n in t["presets"]]
                d["stations"] = [{"sid": "%X" % sid, "nom": n} for sid, n in STATIONS]
            t["liste_du"] = t["sig"]
        self.repondre(200, json.dumps(d, ensure_ascii=False, separators=(",", ":")), "application/json")

    def servir_tel_ordre(self, ordre):
        """Comme tele_order() du module, puis telctl.c de la radio"""
        t, sids = tel, [sid for sid, _ in STATIONS]
        m = re.fullmatch(r"ON|OFF|NEXT|PREV|STOP|SNOOZE|VOL\+|VOL-|VOL (\d{1,3})|P ([1-8])|SID ([0-9A-Fa-f]{1,4})", ordre)
        if not m or (m[1] and int(m[1]) > 100):
            self.repondre(400, "Ordre incompris.")
            return
        if etat["muet"]:
            self.repondre(409, "La radio n'est pas reliée au module.")
            return
        t["ordres"].append(ordre)
        sonne = t["mode"] >= 2
        if ordre in ("STOP", "SNOOZE"):
            if t["mode"] == 2 or (t["mode"] == 3 and ordre == "STOP"):
                t["mode"] = 0 if t["mode"] == 2 else 1
        elif t["mode"] == 2:
            pass                                    # un réveil sonne : rien d'autre n'est suivi, pas même le volume
        elif m[1]:
            t["vol"] = min(int(m[1]), t["max"])
        elif ordre in ("VOL+", "VOL-"):
            t["vol"] = max(0, min(t["vol"] + (2 if ordre == "VOL+" else -2), t["max"]))
        elif ordre == "ON":
            t["mode"] = 1 if t["mode"] == 0 else t["mode"]
        elif ordre == "OFF":
            t["mode"] = 0 if t["mode"] == 1 else t["mode"]
        elif ordre in ("NEXT", "PREV"):
            i = sids.index(t["sid"]) if t["sid"] in sids else -1
            t.update(sid=sids[(i + (1 if ordre == "NEXT" else -1)) % len(sids)], src="D", mode=1 if not sonne else t["mode"])
        elif m[2]:
            k, nom = t["presets"][int(m[2]) - 1]
            if k == "D":
                t.update(sid=next(sid for sid, n in STATIONS if n == nom), src="D", mode=1)
            elif k == "W":
                t.update(src="W", web=nom, mode=1)
        elif m[3] and int(m[3], 16) in sids:
            t.update(sid=int(m[3], 16), src="D", mode=1)
        self.repondre(200, "")

    def servir_etat(self):
        marche = int(time.time() - T0) + 754
        cle = "absente" if not rf["cle"] else "enregistrée, acceptée par Radio France"
        mod = {"version": "0.14.0", "marche": marche, "reset": "mise sous tension", "tas": 81234 - marche % 900,
               "tas_min": 60112, "ext": 3900000, "ssid": "Maison", "ip": "127.0.0.1", "rssi": -58 - marche % 7,
               "canal": 6, "mac": "a4:cf:12:01:02:03", "bt": not etat["maj"], "maj": etat["maj"],
               "lien": not etat["muet"], "rf": cle}
        if not etat["maj"]:
            mod["page_min"] = 15
        poste = journal = None
        if etat["ancien"]:
            time.sleep(1.5)         # la radio est reliée mais ne connaît pas la demande : le module attend en vain
        elif not etat["muet"]:
            time.sleep(0.08)
            poste = {"version": "0.15.0", "compile": "Dec 25 2026 12:00:00",
                     "heure": datetime.now().strftime("%Y-%m-%d %H:%M:%S"), "marche": str(marche + 86400 * 3),
                     "reset": "mise sous tension", "source": "DAB+", "ecoute": "FRANCE INTER", "volume": "12",
                     "tuner": "branché", "telephone": "aucun", "enceinte": "aucune", "tas": "61234",
                     "tas_min": "40210", "sons": "%d/%d" % (len(sons), PLACES),
                     "liaison": "%d paquets, 2 erreurs" % (marche * 10), "mem_ext": "présente",
                     "cle_nouvelle": "valeur que la page ne connaît pas"}
            with verrou:
                premier, dernier, rempli = blocs()
            journal = {"premier": premier, "dernier": dernier, "rempli": rempli, "bloc": CAP}
        self.repondre(200, json.dumps({"module": mod, "poste": poste, "journal": journal}, ensure_ascii=False),
                      "application/json")

    def servir_journal(self, q):
        if self.muette():
            time.sleep(0 if etat["muet"] else 1.5)
            self.repondre(503, "La radio n'est pas reliée au module." if etat["muet"] else
                          "La radio ne répond pas pour son journal : il faut sa version 0.15.0.")
            return
        try:
            bloc, de = int(q.get("bloc", ["0"])[0]), max(0, int(q.get("de", ["0"])[0]))
        except ValueError:
            self.repondre(400, "Quel bloc ?")
            return
        with verrou:
            premier, dernier, rempli = blocs()
            if bloc < premier or bloc > dernier:
                self.repondre(404, "Ce bloc n'est pas dans le journal.",
                              entetes=[("X-Journal", "0 0 0 %d %d %d" % (CAP, premier, dernier))])
                return
            long = rempli if bloc == dernier else CAP
            de = min(de, long)
            debut = (bloc - 1) * CAP - base
            corps = bytes(flux[debut + de:debut + min(long, de + MORCEAU)])
        time.sleep(0.03 + len(corps) / DEBIT)       # la radio le passe par la liaison
        self.repondre(200, corps, entetes=[("X-Journal", "%d %d %d %d %d %d" % (
            bloc, de + len(corps), long, CAP, premier, dernier))])

    def lire(self, ralenti):
        reste, morceaux = int(self.headers.get("Content-Length", "0")), []
        while reste:
            m = self.rfile.read(min(reste, 16384))
            if not m:
                break
            morceaux.append(m)
            reste -= len(m)
            if ralenti:
                time.sleep(len(m) / DEBIT)
        return b"".join(morceaux)

    def servir_post(self):
        u = urlparse(self.path)
        q = parse_qs(u.query)
        if u.path in ("/radio", "/esp32"):
            self.lire(False)
            if not etat["maj"]:
                self.repondre(403, "Lancez d'abord la mise à jour sans fil sur le poste (Réglages, onglet Infos) : "
                                   "la clé à donner s'affiche sur son écran.")
            elif self.headers.get("X-Update-Key") != CLE:
                self.repondre(403, "Clé absente ou fausse.")
            else:
                self.repondre(200, "Fichier reçu par le faux poste (rien n'est installé).")
            return
        if not self.de_notre_page():
            self.lire(False)
            self.repondre(403, REFUS)
            return
        if u.path == "/rpkey":
            k = self.lire(False).decode().strip()
            if k and not re.fullmatch(r"[A-Za-z0-9_-]{8,63}", k):
                self.repondre(400, "Ce n'est pas une clé : 8 à 63 lettres, chiffres ou tirets.")
                return
            rf["cle"] = k
            self.repondre(200, "Clé Radio France enregistrée. Vérification en cours : son état s'affiche ci-dessus."
                          if k else "Clé Radio France effacée.")
        elif u.path == "/ghjeton":
            k = self.lire(False).decode().strip()
            if k and not re.fullmatch(r"[A-Za-z0-9_]{20,255}", k):
                self.repondre(400, "Ce n'est pas un jeton GitHub : 20 à 255 lettres, chiffres ou tirets bas, comme « github_pat_… ».")
                return
            gh["jeton"] = k
            self.repondre(200, "Jeton GitHub enregistré. Vérification en cours : son état s'affiche ci-dessus."
                          if k else "Jeton GitHub effacé.")
        elif u.path == "/synchro":
            self.servir_synchro(self.lire(False).decode())
        elif u.path == "/tel":
            self.servir_tel_ordre(self.lire(False).decode())
        elif u.path == "/son":
            nom = nettoyer(q.get("nom", [""])[0])
            taille = int(self.headers.get("Content-Length", "0"))
            refus = None
            if self.muette():
                refus = "Le poste ne répond pas pour les sons : il faut la version 0.14.0 de la radio, et qu'elle soit allumée."
            elif taille > MAXI:
                refus = "Fichier trop grand : 8 Mo au plus par son."
            elif taille < 2048:
                refus = "Fichier trop petit pour être une musique."
            elif len(sons) >= PLACES:
                refus = "Tous les emplacements du poste sont pris : supprimez un son d'abord."
            elif any(n == nom for n, _ in sons.values()):
                refus = "Un son porte déjà ce nom : supprimez-le d'abord, ou renommez le fichier."
            corps = self.lire(refus is None)
            if not refus and not est_mp3(corps):
                refus = "Ce fichier n'est pas un MP3 que le poste sait lire."
            if refus:
                self.repondre(400, refus)
                return
            sons[min(i for i in range(PLACES) if i not in sons)] = (nom, corps)
            self.repondre(200, "« %s » est dans le poste : à choisir dans un réveil ou pour le minuteur." % nom)
        elif u.path == "/son/suppr":
            i = int(q.get("i", ["-1"])[0])
            sons.pop(i, None)
            self.repondre(200, "Son supprimé. Un réveil qui le faisait sonner revient à la cloche.")
        else:
            self.repondre(404, "Rien ici.")


class Serveur(ThreadingHTTPServer):
    """En clair et en HTTPS sur le même port, comme le module (https.c) : le premier octet décide."""
    daemon_threads = True
    tls = None

    def certificat(self, dossier):
        cle, cert = os.path.join(dossier, "cle.pem"), os.path.join(dossier, "cert.pem")
        subprocess.run(["openssl", "req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:prime256v1", "-nodes", "-days", "30",
                        "-subj", "/CN=Tuner 1975", "-keyout", cle, "-out", cert], check=True, capture_output=True)
        self.tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        self.tls.load_cert_chain(cert, cle)

    def finish_request(self, request, client_address):
        if self.tls and request.recv(1, socket.MSG_PEEK) == b"\x16":
            try:
                request = self.tls.wrap_socket(request, server_side=True)
            except (ssl.SSLError, OSError):
                return              # le navigateur a fermé pour afficher son avertissement
        self.RequestHandlerClass(request, client_address, self)


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8075
    remplir()
    threading.Thread(target=vivre, daemon=True).start()
    print("Faux poste : http://127.0.0.1:%d/" % port)
    with tempfile.TemporaryDirectory() as dossier, Serveur((os.environ.get("FAUX_ADRESSE", "127.0.0.1"), port), Poste) as serveur:
        try:
            serveur.certificat(dossier)
        except (OSError, subprocess.CalledProcessError):
            print("Sans openssl : pas de HTTPS")
        serveur.serve_forever()
