#!/usr/bin/env python3
"""Prépare et publie une mise à jour que les radios iront chercher d'elles-mêmes sur GitHub.

    scripts/publier_maj.py --note "Ce qui change, en une ligne"              prépare et contrôle
    scripts/publier_maj.py --note "…" --publier [--texte docs/MISE_A_JOUR_X.md]    puis publie

Les fichiers publiés sont ceux de firmware/build et de esp32/build, ou ceux donnés par --radio et
--module. Ils sont rangés dans outputs/maj-<version>/ avec la fiche signée (maj.txt) que lit le module
(format : esp32/main/majfiche.h).

La clé de signature est dans ~/.radio-reveil/signature_maj.pem (ou $RADIO_REVEIL_CLE). Elle n'est ni
dans le dépôt ni sur GitHub, et ne doit jamais y être : avec elle, on fait installer ce qu'on veut aux
radios. Perdue, plus aucune mise à jour automatique n'est acceptée ; il faut alors changer
esp32/main/maj_cle.pem et installer une dernière version par la page web.

Publier demande que tout soit commité et poussé : le décodeur FAAD2 est sous GPL, les sources doivent
accompagner les fichiers.
"""
import argparse
import hashlib
import os
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
KEY = Path(os.environ.get("RADIO_REVEIL_CLE", Path.home() / ".radio-reveil/signature_maj.pem"))
PUB = ROOT / "esp32/main/maj_cle.pem"
RADIO_MAX, MODULE_MAX = 1664 * 1024, 0x1E0000


def stop(text):
    sys.exit(f"ARRÊT : {text}")


def run(*cmd, **kw):
    return subprocess.run(cmd, cwd=ROOT, check=True, capture_output=True, text=True, **kw).stdout.strip()


def cstr(b):
    return b.split(b"\0")[0].decode("ascii")


def radio_version(b):
    """Carte d'identité de la radio (firmware/App/bt/fw_stage.h), à 0x400"""
    if len(b) % 4 or not 0x1000 < len(b) <= RADIO_MAX or b[0x400:0x404] != b"RRFW":
        stop("le fichier de la radio n'en est pas un")
    return cstr(b[0x404:0x418])


def module_version(b):
    """Description de l'application ESP-IDF (esp_app_desc_t), après les en-têtes de l'image"""
    if not 0x8000 < len(b) <= MODULE_MAX or b[0] != 0xE9 or struct.unpack_from("<I", b, 32)[0] != 0xABCD5432:
        stop("le fichier du module n'en est pas un")
    if cstr(b[80:112]) != "bt_modem":
        stop("le fichier du module est celui d'un autre projet")
    return cstr(b[48:80])


def source_versions():
    r = re.search(r'#define FW_VERSION "([^"]+)"', (ROOT / "firmware/CM7/Core/Inc/main.h").read_text())
    m = re.search(r'set\(PROJECT_VER "([^"]+)"\)', (ROOT / "esp32/CMakeLists.txt").read_text())
    return r[1], m[1]


def check_private(name, b):
    """Rien de ce Mac ni de la maison dans un fichier public"""
    if b"/Users/" in b:
        stop(f"{name} contient des chemins de ce Mac")
    for p in (ROOT / ".radiofrance_local", ROOT / "esp32/.wifi_local"):
        if p.exists():
            for word in re.split(r"[\s=\"':,]+", p.read_text(errors="ignore")):
                if len(word) >= 6 and word.encode() in b:
                    stop(f"{name} contient un identifiant de {p.name}")


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("--note", required=True, help="ce qui change, une ligne affichée par la radio (120 octets)")
    a.add_argument("--radio", type=Path, default=ROOT / "firmware/build/radio_reveil.bin")
    a.add_argument("--module", type=Path, default=ROOT / "esp32/build/bt_modem.bin")
    a.add_argument("--texte", type=Path, help="description de la version sur GitHub (Markdown)")
    a.add_argument("--publier", action="store_true", help="crée la version sur GitHub : les radios la trouveront")
    a.add_argument("--essai", action="store_true", help="avec --publier : version d'essai, que les radios ne voient pas")
    o = a.parse_args()

    if not KEY.exists():
        stop(f"pas de clé de signature dans {KEY}")
    if "\n" in o.note or len(o.note.encode()) > 120:
        stop("la note doit tenir en une ligne de 120 octets")
    if run("openssl", "ec", "-in", str(KEY), "-pubout") != PUB.read_text().strip():
        stop("la clé de signature ne correspond pas à esp32/main/maj_cle.pem")

    radio, module = o.radio.read_bytes(), o.module.read_bytes()
    rv, mv = radio_version(radio), module_version(module)
    if (rv, mv) != source_versions():
        stop(f"fichiers en versions {rv} et {mv}, sources en {source_versions()} : reconstruire")
    for v in (rv, mv):
        if not re.fullmatch(r"\d{1,3}\.\d{1,3}\.\d{1,3}", v):
            stop(f"version « {v} » : trois nombres attendus")
    if PUB.read_bytes().strip() not in module:
        stop("le module ne porte pas la clé publique du dépôt : il refuserait les versions suivantes")
    check_private("le fichier de la radio", radio)
    check_private("le fichier du module", module)

    tag = f"v{rv}"
    tags = run("git", "tag", "--list").split()
    if tag in tags:                      # la radio n'a pas changé : version du module seul
        tag += f"-module-{mv}"

    out = ROOT / "outputs" / f"maj-{rv}"
    out.mkdir(parents=True, exist_ok=True)
    for src, name in ((o.radio, "radio_reveil.bin"), (o.module, "bt_modem.bin")):
        if src.resolve() != (out / name).resolve():
            shutil.copyfile(src, out / name)
    sha = {n: hashlib.sha256((out / n).read_bytes()).hexdigest() for n in ("radio_reveil.bin", "bt_modem.bin")}
    body = (f"RRMAJ1\ntag {tag}\nradio {rv} {len(radio)} {sha['radio_reveil.bin']}\n"
            f"module {mv} {len(module)} {sha['bt_modem.bin']}\nnote {o.note}\n").encode()
    sig = subprocess.run(["openssl", "dgst", "-sha256", "-sign", str(KEY)], input=body, capture_output=True, check=True).stdout
    (out / "maj.txt").write_bytes(body + b"sig " + sig.hex().encode() + b"\n")
    (out / "SHA256.txt").write_text("".join(f"{h}  {n}\n" for n, h in sha.items()))

    # relue comme le fera le module : la signature couvre tout ce qui la précède
    text = (out / "maj.txt").read_bytes()
    at = text.rindex(b"sig ")
    tmp = out / ".sig"
    tmp.write_bytes(bytes.fromhex(text[at + 4:].decode()))
    ok = subprocess.run(["openssl", "dgst", "-sha256", "-verify", str(PUB), "-signature", str(tmp)], input=text[:at],
                        capture_output=True).returncode == 0
    tmp.unlink()
    if not ok:
        stop("la fiche écrite ne se vérifie pas")
    print(f"{tag} : radio {rv} ({len(radio)} octets), module {mv} ({len(module)} octets), fiche signée et relue")
    print(f"  dans {out.relative_to(ROOT)}/")
    if not o.publier:
        print("  rien n'est publié (--publier)")
        return

    if run("git", "status", "--porcelain"):
        stop("des fichiers ne sont pas commités : les sources doivent accompagner ce qu'on publie")
    run("git", "fetch", "-q", "origin")
    head, branch = run("git", "rev-parse", "HEAD"), run("git", "rev-parse", "--abbrev-ref", "HEAD")
    if run("git", "rev-parse", f"origin/{branch}") != head:
        stop("le dernier commit n'est pas sur GitHub : git push")
    cmd = ["gh", "release", "create", tag, "--target", head, "--title", f"Radio {rv}, module {mv}"]
    cmd += ["--notes-file", str(o.texte)] if o.texte else ["--notes", o.note]
    # « latest » est ce que lisent les radios : dit explicitement, GitHub sinon en décide par le numéro
    cmd.append("--prerelease" if o.essai else "--latest")
    cmd += [str(out / n) for n in ("maj.txt", "radio_reveil.bin", "bt_modem.bin", "SHA256.txt")] + [str(ROOT / "LICENCES.md")]
    print(run(*cmd))
    run("git", "fetch", "-q", "--tags", "origin")
    print("publiée" + (" comme version d'essai : les radios ne la voient pas" if o.essai else " : les radios la trouveront"))


if __name__ == "__main__":
    main()
