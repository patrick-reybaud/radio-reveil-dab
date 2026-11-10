#!/usr/bin/env python3
"""Application de test du dongle DAB/DAB+ wRadio C100.

  dabtest.py info                      identité et firmware du dongle
  dabtest.py scan [-c 5B,8A] [--reset] balaye la bande III, complète stations.json
  dabtest.py list                      affiche les stations enregistrées
  dabtest.py play NOM|SID [-o f.aac]   écoute une station (ffplay) et/ou l'enregistre
  dabtest.py time [-c 5B,8A] [-p]      heure diffusée par chaque multiplex (FIG 0/10)
"""
import argparse
import json
import shutil
import statistics
import subprocess
import sys
import time
from datetime import datetime, timezone
from pathlib import Path
from zoneinfo import ZoneInfo

from c100 import C100, CHANNELS, FIC_LEN, C100Error
from dabplus import SuperframeDecoder
from fic import Ensemble

STATIONS = Path(__file__).with_name("stations.json")
PARIS = ZoneInfo("Europe/Paris")


def open_dongle():
    dev = C100()
    dev.init()
    return dev


def collect_fic(dev, timeout=5.0, settle=1.0):
    """Lit le FIC jusqu'à avoir un ensemble complet et stable."""
    ens, signals = Ensemble(), []
    t0 = last_change = time.time()
    while time.time() - t0 < timeout:
        _, fic, _, signal = dev.status()
        signals.append(signal)
        if fic >= FIC_LEN:
            if ens.feed(dev.read_fic()):
                last_change = time.time()
            if ens.complete() and time.time() - last_change > settle:
                break
        else:
            time.sleep(0.02)
    return ens, int(statistics.median(signals)) if signals else None


def cmd_info(_):
    dev = open_dongle()
    print(f"Fabricant : {dev.manufacturer}")
    print(f"Firmware  : {dev.fw}")
    print(f"Identité  : {dev.ident.decode('latin-1')} ({'double antenne' if dev.dual else 'simple'})")
    msc, fic, pkt, signal = dev.status()
    print(f"Statut    : MSC={msc} FIC={fic} paquets={pkt} signal={signal}")
    dev.close()


def cmd_scan(args):
    names = args.channels.upper().split(",") if args.channels else list(CHANNELS)
    dev = open_dongle()
    ensembles = {}  # EId -> (canal, kHz, Ensemble, signal)
    try:
        for name in names:
            khz = CHANNELS[name]
            print(f"{name:>4} {khz / 1000:8.3f} MHz ", end="", flush=True)
            if not dev.tune(khz, attempts=args.attempts):
                print("-")
                continue
            ens, signal = collect_fic(dev)
            ratio = ens.fib_ok / max(ens.fib_ok + ens.fib_bad, 1)
            print(f"verrouillé  {ens.label or '?':16}  EId={ens.eid or 0:04X}  "
                  f"{len(ens.audio_services())} services  FIB ok {ratio:.0%}  signal={signal}")
            if ens.eid is None:
                continue
            # Un même multiplex peut verrouiller sur les canaux voisins : on garde le meilleur
            prev = ensembles.get(ens.eid)
            score = (ratio, -(signal or 0))
            if prev is None or score > prev[4]:
                ensembles[ens.eid] = (name, khz, ens, signal, score)
    finally:
        dev.stop()
        dev.close()

    # Fusion avec le scan précédent : un multiplex non capté cette fois est conservé
    found = {f"{eid:04X}" for eid in ensembles}
    stations = [] if args.reset or not STATIONS.exists() else \
        [s for s in load_stations() if s.get("eid") not in found]
    for name, khz, ens, signal, _ in ensembles.values():
        for svc in ens.audio_services():
            stations.append({
                "label": svc.label or f"{svc.sid:04X}", "sid": f"{svc.sid:04X}",
                "type": svc.kind, "subch": svc.subch, "bitrate": ens.bitrates.get(svc.subch),
                "channel": name, "khz": khz, "eid": f"{ens.eid:04X}", "ensemble": ens.label,
                "signal": signal,
            })
    stations.sort(key=lambda s: (s["khz"], s["label"].lower()))
    STATIONS.write_text(json.dumps(stations, indent=2, ensure_ascii=False))
    print(f"\n{len(stations)} stations enregistrées dans {STATIONS.name}\n")
    print_stations(stations)


def load_stations():
    if not STATIONS.exists():
        sys.exit("Aucune station : lancez d'abord « dabtest.py scan »")
    return json.loads(STATIONS.read_text())


def print_stations(stations):
    for i, st in enumerate(stations, 1):
        print(f"{i:3}. {st['label']:16}  {st['type']:5} {st['bitrate'] or '?':>3} kbit/s  "
              f"SId {st['sid']}  {st['channel']:>3} ({st['ensemble']})")


def cmd_list(_):
    print_stations(load_stations())


def read_time(dev, precise, timeout):
    """Lit le FIC jusqu'à recevoir l'heure. Retourne (ensemble, écart DAB - Mac en s ou None).

    En forme courte (à la minute), l'écart n'est mesurable qu'au changement de minute :
    avec precise=True on l'attend (jusqu'à une minute)."""
    ens = Ensemble()
    t0 = time.time()
    while time.time() - t0 < timeout:
        _, fic, _, _ = dev.status()
        if fic < FIC_LEN:
            time.sleep(0.02)
            continue
        prev = ens.utc
        ens.feed(dev.read_fic())
        now = datetime.now(timezone.utc)
        if ens.utc is None or ens.utc == prev or not ens.label:
            continue
        if ens.utc_long or (prev is not None and ens.utc.minute != prev.minute):
            return ens, (ens.utc - now).total_seconds()
        if not precise:
            return ens, None
    return ens, None


def cmd_time(args):
    if args.channels:
        names = args.channels.upper().split(",")
    else:
        names = sorted({s["channel"] for s in load_stations()}, key=list(CHANNELS).index)
    timeout = args.timeout or (70 if args.precise else 10)
    dev = open_dongle()
    try:
        for name in names:
            print(f"{name:>4} ", end="", flush=True)
            if not dev.tune(CHANNELS[name], attempts=args.attempts):
                print("pas de verrouillage")
                continue
            ens, offset = read_time(dev, args.precise, timeout)
            print(f"{ens.label or '?':16} ", end="")
            if ens.utc is None:
                print(f"pas d'heure reçue en {timeout:.0f} s")
                continue
            local = ens.utc.astimezone(PARIS)
            fmt = "%Y-%m-%d %H:%M:%S.%f" if ens.utc_long else "%Y-%m-%d %H:%M"
            line = f"UTC {ens.utc.strftime(fmt)[:23 if ens.utc_long else None]}  " \
                   f"({'longue' if ens.utc_long else 'courte'})  Paris {local:%H:%M}"
            if ens.lto is None:
                line += "  LTO absent"
            else:
                sign = "-" if ens.lto < 0 else "+"
                line += f"  LTO {sign}{abs(ens.lto) // 60:02}:{abs(ens.lto) % 60:02}"
                if ens.lto * 60 != local.utcoffset().total_seconds():
                    line += " (≠ Europe/Paris)"
            if offset is not None:
                line += f"  écart DAB−Mac {offset:+.2f} s"
            else:
                drift = (datetime.now(timezone.utc) - ens.utc).total_seconds()
                line += "  minute cohérente avec le Mac" if -2 < drift < 62 else \
                    f"  écart ≈ {-drift / 60:+.0f} min"
            print(line)
    finally:
        dev.stop()
        dev.close()


def find_station(query):
    stations = load_stations()
    if query.isdigit() and 1 <= int(query) <= len(stations):
        return stations[int(query) - 1]
    q = query.lower()
    matches = [s for s in stations if s["sid"].lower() == q] or \
              [s for s in stations if q in s["label"].lower()]
    if not matches:
        sys.exit(f"Station « {query} » introuvable (voir « dabtest.py list »)")
    return matches[0]


def start_player(kind):
    if not shutil.which("ffplay"):
        sys.exit("ffplay introuvable (brew install ffmpeg), ou utilisez --no-play -o fichier")
    fmt = "aac" if kind == "DAB+" else "mp3"  # le démultiplexeur mp3 de ffmpeg lit aussi le MP2
    return subprocess.Popen(
        ["ffplay", "-nodisp", "-loglevel", "error", "-fflags", "nobuffer", "-f", fmt, "-i", "-"],
        stdin=subprocess.PIPE)


def cmd_play(args):
    st = find_station(args.station)
    if not st["bitrate"]:
        sys.exit("Débit du sous-canal inconnu, relancez un scan")
    kind = st["type"]
    if kind not in ("DAB+", "DAB"):
        sys.exit(f"Type de service non audio : {kind}")
    print(f"{st['label']} — {kind} {st['bitrate']} kbit/s, sous-canal {st['subch']}, "
          f"canal {st['channel']} ({st['khz'] / 1000:.3f} MHz)")

    dev = open_dongle()
    if not dev.tune(st["khz"], attempts=10):
        dev.close()
        sys.exit("Pas de verrouillage sur ce canal")
    dev.start_audio(st["khz"], st["bitrate"], st["subch"])

    cif = st["bitrate"] * 3  # octets par CIF de 24 ms
    decoder = SuperframeDecoder(st["bitrate"]) if kind == "DAB+" else None
    player = None if args.no_play else start_player(kind)
    outfile = open(args.output, "wb") if args.output else None
    t0 = last_report = time.time()
    msc_bytes = 0
    signal = 0
    try:
        while not args.duration or time.time() - t0 < args.duration:
            msc, fic, _, signal = dev.status()
            if fic >= FIC_LEN:
                dev.read_fic()  # on vide la FIFO FIC
            if msc < cif:
                time.sleep(0.01)
            for _ in range(min(msc // cif, 8)):
                data = dev.read_msc(cif)
                msc_bytes += len(data)
                chunks = decoder.feed(data) if decoder else [data]
                for chunk in chunks:
                    if player:
                        player.stdin.write(chunk)
                    if outfile:
                        outfile.write(chunk)
            if player:
                if player.poll() is not None:
                    break
                player.stdin.flush()
            if time.time() - last_report >= 1:
                last_report = time.time()
                line = f"\r{time.time() - t0:6.0f}s  signal={signal:<5} MSC={msc_bytes // 1024} Kio"
                if decoder:
                    s = decoder.stats
                    line += (f"  SF={s.superframes} AU ok={s.au_ok} err={s.au_bad} "
                             f"RS corr={s.rs_fixed} échec={s.rs_failed} resync={s.sync_lost}  {s.format}")
                print(line, end="  ", file=sys.stderr, flush=True)
    except (KeyboardInterrupt, BrokenPipeError):
        pass
    finally:
        print(file=sys.stderr)
        dev.stop()
        dev.close()
        if outfile:
            outfile.close()
        if player:
            try:
                player.stdin.close()
            except BrokenPipeError:
                pass
            player.terminate()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("info").set_defaults(func=cmd_info)
    p = sub.add_parser("scan")
    p.add_argument("-c", "--channels", help="liste de canaux, ex. 5B,8A (défaut : toute la bande III)")
    p.add_argument("-a", "--attempts", type=int, default=5, help="tentatives de tune par canal (défaut 5)")
    p.add_argument("--reset", action="store_true", help="oublie les stations des scans précédents")
    p.set_defaults(func=cmd_scan)
    sub.add_parser("list").set_defaults(func=cmd_list)
    p = sub.add_parser("play")
    p.add_argument("station", help="numéro (cf. list), SId hexadécimal ou partie du nom")
    p.add_argument("-o", "--output", help="enregistre le flux (.aac pour DAB+, .mp2 pour DAB)")
    p.add_argument("-d", "--duration", type=float, help="durée en secondes")
    p.add_argument("--no-play", action="store_true", help="ne lance pas ffplay")
    p.set_defaults(func=cmd_play)
    p = sub.add_parser("time")
    p.add_argument("-c", "--channels", help="liste de canaux (défaut : ceux de stations.json)")
    p.add_argument("-a", "--attempts", type=int, default=5, help="tentatives de tune par canal (défaut 5)")
    p.add_argument("-p", "--precise", action="store_true",
                   help="attend le changement de minute pour mesurer l'écart à la seconde près")
    p.add_argument("-t", "--timeout", type=float, help="attente max par canal en s (défaut 10, 70 avec -p)")
    p.set_defaults(func=cmd_time)
    args = ap.parse_args()
    try:
        args.func(args)
    except C100Error as e:
        sys.exit(f"Erreur dongle : {e}")


if __name__ == "__main__":
    main()
