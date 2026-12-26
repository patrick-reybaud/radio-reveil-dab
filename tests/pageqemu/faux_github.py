#!/usr/bin/env python3
"""Faux GitHub pour l'essai de la déclaration d'un bug (lancer.sh) : il répond comme l'API des tickets
et garde chaque requête reçue, pour qu'on puisse la relire.

    faux_github.py <port> <dossier>

Dans <dossier> : NNN.json (le corps reçu) et NNN.meta (méthode, chemin, en-têtes, réponse rendue), dans
l'ordre d'arrivée. Le jeton reçu décide de la réponse : « refus » dans le jeton, 401 ; « droit », 403 ;
« limite », 403 pour trop de demandes ; « erreur », 500. Sinon, comme GitHub : un ticket sans titre est
refusé (422), un ticket reçoit le numéro suivant (201), un commentaire aussi (201).
"""
import json
import os
import sys
from http.server import BaseHTTPRequestHandler, HTTPServer

port, dossier = int(sys.argv[1]), sys.argv[2]
os.makedirs(dossier, exist_ok=True)
etat = {"requetes": 0, "tickets": 0}
DEPOT = "/repos/essai/poste"


class Requete(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a):
        pass

    def rendre(self, code, objet):
        corps = json.dumps(objet, ensure_ascii=False).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(corps)))
        self.end_headers()
        self.wfile.write(corps)
        return code

    def do_POST(self):
        corps = self.rfile.read(int(self.headers.get("Content-Length", "0")))
        etat["requetes"] += 1
        n = etat["requetes"]
        open(os.path.join(dossier, "%03d.json" % n), "wb").write(corps)
        jeton = self.headers.get("Authorization", "")
        code = self.repondre(corps, jeton)
        json.dump({"methode": "POST", "chemin": self.path, "code": code, "entetes": dict(self.headers.items())},
                  open(os.path.join(dossier, "%03d.meta" % n), "w"), ensure_ascii=False, indent=1)

    def repondre(self, corps, jeton):
        if not jeton.startswith("Bearer ") or "refus" in jeton:
            return self.rendre(401, {"message": "Bad credentials", "status": "401"})
        if "droit" in jeton:
            return self.rendre(403, {"message": "Resource not accessible by personal access token", "status": "403"})
        if "limite" in jeton:
            return self.rendre(403, {"message": "You have exceeded a secondary rate limit. Please wait.", "status": "403"})
        if "erreur" in jeton:
            return self.rendre(500, {"message": "Server Error"})
        try:
            doc = json.loads(corps.decode("utf-8"))
        except Exception:
            return self.rendre(400, {"message": "Problems parsing JSON", "status": "400"})
        if self.path == DEPOT + "/issues":
            if not doc.get("title"):
                return self.rendre(422, {"message": "Invalid request.\n\n\"title\" wasn't supplied.", "status": "422"})
            if len(doc.get("body", "")) > 65536:
                return self.rendre(422, {"message": "Validation Failed", "errors": [{"code": "custom", "field": "body",
                                         "message": "body is too long (maximum is 65536 characters)"}]})
            etat["tickets"] += 1
            t = etat["tickets"]
            url = "https://api.github.com" + DEPOT + "/issues/%d" % t
            # la forme et la longueur de la vraie réponse : le numéro du ticket n'est pas au début
            return self.rendre(201, {"url": url, "repository_url": "https://api.github.com" + DEPOT, "labels_url": url + "/labels{/name}",
                                     "comments_url": url + "/comments", "events_url": url + "/events",
                                     "html_url": "https://github.com/essai/poste/issues/%d" % t, "id": 3771234500 + t,
                                     "node_id": "I_kwDOessai%d" % t, "number": t, "title": doc["title"],
                                     "user": {"login": "essai", "id": 1234567, "type": "User", "site_admin": False},
                                     "labels": [{"id": 1, "name": x, "color": "d73a4a"} for x in doc.get("labels", [])],
                                     "state": "open", "locked": False, "assignee": None, "milestone": None, "comments": 0,
                                     "created_at": "2026-12-26T12:00:00Z", "author_association": "OWNER", "body": doc.get("body", "")})
        if self.path.startswith(DEPOT + "/issues/") and self.path.endswith("/comments"):
            if not doc.get("body") or len(doc["body"]) > 65536:
                return self.rendre(422, {"message": "Validation Failed"})
            return self.rendre(201, {"id": 9000 + etat["requetes"], "body": doc["body"][:200]})
        return self.rendre(404, {"message": "Not Found", "status": "404"})


HTTPServer(("127.0.0.1", port), Requete).serve_forever()
