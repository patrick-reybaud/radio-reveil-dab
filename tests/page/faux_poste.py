#!/usr/bin/env python3
"""Faux poste pour essayer la page de configuration (esp32/main/page.html) dans un navigateur.

    python3 tests/page/faux_poste.py [port]         # puis ouvrir http://127.0.0.1:8075/

Il sert la vraie page et répond comme le module (esp32/main/update.c) : état, liste des sons, dépôt
d'un MP3, suppression, clé Radio France, refus des micrologiciels hors mode mise à jour. Les mêmes
contrôles : en-tête « X-Tuner », adresse demandée en chiffres, taille, nom déjà pris, emplacements,
trois trames MP3 de suite. Les fichiers ne sont gardés qu'en mémoire. Un dépôt est ralenti au débit
de la liaison entre le module et la radio (FAUX_DEBIT, en kilo-octets par seconde, 250 d'origine).

Variables : FAUX_MAJ=1 (mode mise à jour lancé, clé 1234567890), FAUX_ANCIEN=1 (radio d'avant la
version 0.14.0 : elle ne répond pas pour les sons).
"""
import json
import os
import re
import sys
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

PAGE = os.path.join(os.path.dirname(__file__), "..", "..", "esp32", "main", "page.html")
PLACES, MAXI = 8, 8 * 1024 * 1024
DEBIT = int(os.environ.get("FAUX_DEBIT", "250")) * 1000
MAJ = bool(os.environ.get("FAUX_MAJ"))
ANCIEN = bool(os.environ.get("FAUX_ANCIEN"))
CLE = "1234567890"
sons = {}           # emplacement -> (nom, contenu)
rf = {"cle": ""}
journal = []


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


class Poste(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        journal.append(fmt % args)
        sys.stderr.write("  %s\n" % (fmt % args))

    def repondre(self, code, texte, genre="text/plain; charset=utf-8"):
        corps = texte.encode()
        self.send_response(code)
        self.send_header("Content-Type", genre)
        self.send_header("Content-Length", str(len(corps)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(corps)

    def de_notre_page(self):
        hote = self.headers.get("Host", "")
        return self.headers.get("X-Tuner") is not None and re.fullmatch(r"\d+\.\d+\.\d+\.\d+(:\d+)?", hote)

    def do_GET(self):
        chemin = urlparse(self.path).path
        if chemin == "/":
            with open(PAGE, encoding="utf-8") as f:
                self.repondre(200, f.read(), "text/html; charset=utf-8")
        elif chemin == "/status":
            etat = "absente" if not rf["cle"] else "enregistrée, acceptée par Radio France"
            self.repondre(200, json.dumps({
                "modem": "0.13.0", "codec": "", "rf": etat, "maj": MAJ, "essai": False,
                "cle": self.headers.get("X-Update-Key") == CLE, "lien": True, "ssid": "Maison",
                "ip": "127.0.0.1", "quoi": "", "fait": 0, "total": 0, "msg": ""}), "application/json")
        elif chemin == "/sons":
            if ANCIEN:
                time.sleep(3)
                self.repondre(200, '{"ok":false}', "application/json")
                return
            self.repondre(200, json.dumps({"ok": True, "places": PLACES, "max": MAXI, "sons": [
                {"i": i, "octets": len(c), "nom": n} for i, (n, c) in sorted(sons.items())]}, ensure_ascii=False),
                "application/json")
        else:
            self.repondre(404, "Rien ici.")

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

    def do_POST(self):
        u = urlparse(self.path)
        q = parse_qs(u.query)
        if u.path in ("/radio", "/esp32"):
            self.lire(False)
            if not MAJ:
                self.repondre(403, "Lancez d'abord la mise à jour sans fil sur le poste (Réglages, onglet Infos) : "
                                   "la clé à donner s'affiche sur son écran.")
            elif self.headers.get("X-Update-Key") != CLE:
                self.repondre(403, "Clé absente ou fausse.")
            else:
                self.repondre(200, "Fichier reçu par le faux poste (rien n'est installé).")
            return
        if not self.de_notre_page():
            self.lire(False)
            self.repondre(403, "Requête refusée : ouvrez la page par l'adresse affichée sur le poste.")
            return
        if u.path == "/rpkey":
            k = self.lire(False).decode().strip()
            if k and not re.fullmatch(r"[A-Za-z0-9_-]{8,63}", k):
                self.repondre(400, "Ce n'est pas une clé : 8 à 63 lettres, chiffres ou tirets.")
                return
            rf["cle"] = k
            self.repondre(200, "Clé Radio France enregistrée. Vérification en cours : voir l'état en haut de la page."
                          if k else "Clé Radio France effacée.")
        elif u.path == "/son":
            nom = nettoyer(q.get("nom", [""])[0])
            taille = int(self.headers.get("Content-Length", "0"))
            refus = None
            if ANCIEN:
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


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8075
    print("Faux poste : http://127.0.0.1:%d/" % port)
    ThreadingHTTPServer(("127.0.0.1", port), Poste).serve_forever()
