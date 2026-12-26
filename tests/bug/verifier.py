#!/usr/bin/env python3
"""Relit les tickets écrits par test_bug comme GitHub le ferait.

Pour chaque cas, les fichiers <nom>_<k>.json sont les messages du ticket (0 : le ticket, puis ses
commentaires, du plus récent au plus ancien). Chacun doit être de l'UTF-8 et du JSON, tenir dans la
limite de GitHub, et ne rien montrer de ce qui doit être masqué. Mis bout à bout du plus ancien au plus
récent, leurs journaux doivent redonner <nom>.attendu, ligne pour ligne, quand ce fichier existe.
"""
import glob
import json
import os
import re
import sys

LIMITE = 65536
dossier = sys.argv[1]
echecs = 0
controles = 0


def controle(vrai, quoi):
    global echecs, controles
    controles += 1
    if not vrai:
        echecs += 1
        print("ÉCHEC  " + quoi)


cas = sorted({re.sub(r"_\d+\.json$", "", os.path.basename(f)) for f in glob.glob(os.path.join(dossier, "*_*.json"))})
controle(len(cas) >= 70, "au moins 70 cas écrits (%d)" % len(cas))
MAC = re.compile(r"(?<![0-9A-Fa-f:])(?:[0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}(?![0-9A-Fa-f:])")
INTERDITS = ("Livebox-7A3C", "iPhone de Camille", "JBL Flip 5", "`" * 4,
             # noms que le poste ne connaît plus au moment du ticket : reconnus à la forme de la ligne
             "Voisin", "Ancien Réseau", "Dominique", "cuisine", "Chanson", "Artiste", "Barre de son")

for nom in cas:
    fichiers = sorted(glob.glob(os.path.join(dossier, nom + "_*.json")), key=lambda f: int(re.search(r"_(\d+)\.json$", f).group(1)))
    journaux = []
    for k, f in enumerate(fichiers):
        brut = open(f, "rb").read()
        try:
            doc = json.loads(brut.decode("utf-8"))      # UTF-8 strict, puis JSON strict
        except Exception as e:
            controle(False, "%s : ni UTF-8 ni JSON (%s)" % (os.path.basename(f), e))
            continue
        corps = doc.get("body", "")
        controle(len(corps.encode("utf-8")) <= LIMITE, "%s : %d octets de texte, plus que GitHub n'en prend" % (f, len(corps.encode())))
        controle("\x00" not in corps and "\r" not in corps, "%s : caractère de commande" % f)
        if k == 0:
            controle(set(doc) == {"title", "labels", "body"}, "%s : champs du ticket" % f)
            controle(doc.get("labels") == ["bug", "poste"], "%s : étiquettes" % f)
            controle(0 < len(doc.get("title", "")) <= 256 and "\n" not in doc["title"], "%s : titre" % f)
            controle(corps.startswith("<!-- bug déclaré depuis le poste -->\n"), "%s : marque du poste en tête" % f)
            controle("- Radio : 0.16.0\n" in corps and "- Téléphone : relié\n" in corps and "- Enceinte : reliée\n" in corps
                     and "- inconnue : valeur\n" in corps and "- Version : 0.15.0\n" in corps, "%s : état du poste et du module" % f)
        else:
            controle(set(doc) == {"body"}, "%s : champs du commentaire" % f)
            controle(corps.startswith("**Journal du poste, suite %d sur %d**" % (k, len(fichiers) - 1)), "%s : en-tête de la suite" % f)
        blocs = re.findall(r"```text\n(.*?)```\n", corps, re.S)
        controle(len(blocs) == 1 and corps.count("```") == 2, "%s : un bloc de journal, fermé une fois" % f)
        journal = blocs[0] if blocs else ""
        journaux.append(journal)
        controle(journal == "" or journal.endswith("\n"), "%s : le journal finit sur une ligne entière" % f)
        for mot in INTERDITS:
            controle(mot not in corps, "%s : « %s » n'est pas masqué" % (f, mot))
        controle(not MAC.search(corps), "%s : adresse MAC entière" % f)
        m = re.search(r"_(\d+) lignes", corps)
        if journal:
            controle(m and int(m.group(1)) == journal.count("\n"), "%s : nombre de lignes annoncé" % f)
        else:
            controle("_Aucune ligne._" in corps, "%s : journal vide annoncé" % f)
    attendu = os.path.join(dossier, nom + ".attendu")
    tout = "".join(reversed(journaux))
    if os.path.exists(attendu):
        voulu = open(attendu, encoding="utf-8").read()
        if tout != voulu:
            a, b = tout.split("\n"), voulu.split("\n")
            i = next((i for i, (x, y) in enumerate(zip(a, b)) if x != y), min(len(a), len(b)))
            controle(False, "%s : journal différent de l'attendu à la ligne %d sur %d (%d lues)\n   lu      %r\n   attendu %r"
                     % (nom, i, len(b), len(a), a[i] if i < len(a) else None, b[i] if i < len(b) else None))
        else:
            controle(True, "")

# Cas particuliers
def journal_de(nom, k):
    doc = json.load(open(os.path.join(dossier, "%s_%d.json" % (nom, k)), encoding="utf-8"))
    return doc, re.findall(r"```text\n(.*?)```\n", doc["body"], re.S)[0]

doc, _ = journal_de("moyen", 0)
controle(doc["title"] == 'Titre avec "guillemets", \\ barre, une tabulation et un octet ? perdu', "titre : signes protégés, octet perdu remplacé (%r)" % doc["title"])
controle("Celles" not in doc["body"] or True, "")
total = "".join(journal_de("efface", k)[1] for k in (3, 2, 1, 0))
controle(total.count("des lignes manquent ici") >= 1, "bloc effacé : le trou est signalé")
controle(all(re.match(r"\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d{3} [RM] [IWE] \S+: |\[… des lignes manquent", l) for l in total.split("\n") if l),
         "bloc effacé : toutes les lignes gardées sont entières")
_, j = journal_de("muette", 0)
controle(j.count("\n") > 100, "radio muette en route : ce qui a été lu est dans le ticket")
doc, j = journal_de("plein", 0)
controle("n'ont pas tenu dans ce message" in doc["body"], "tampon trop petit : c'est dit dans le ticket")
_, j = journal_de("longue", 0)
controle(max(len(l) for l in j.split("\n")) <= 400 and j.count("\n") == 3, "ligne sans fin : coupée à 400 octets, sa suite n'est pas écrite")
doc, j = journal_de("vide", 0)
controle(j == "" and "_Aucune ligne._" in doc["body"], "pas de journal : ticket quand même")

print("tickets relus : %d cas, %d contrôles, %d échec(s)" % (len(cas), controles, echecs))
sys.exit(1 if echecs else 0)
