"""FIC synthétiques et décodage de référence par dab_test/fic.py.

  gen_fic.py <fic.bin> <attendu.txt>

fic.bin : suite de FIC de 384 octets. attendu.txt : vidage canonique comparé à celui du test C.
"""
import random
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "dab_test"))
from crc import _CCITT, _crc  # noqa: E402
from fic import Ensemble  # noqa: E402


def fig(ftype, body):
    assert len(body) <= 29
    return bytes([ftype << 5 | len(body)]) + body


def fig0(ext, data, pd=0):
    return fig(0, bytes([pd << 5 | ext]) + data)


def label(text, charset=0, mask=None):
    raw = text.encode("latin-1") if isinstance(text, str) else text
    raw = raw.ljust(16, b" ")[:16]
    out = raw
    if mask is not None:
        out += bytes([mask >> 8, mask & 0xFF])
    return out


def fig1(ext, ident, text, charset=0, mask=0xFF00):
    return fig(1, bytes([charset << 4 | ext]) + ident.to_bytes(2, "big") + label(text, charset, mask))


def fibs(figs, rnd, corrupt=False):
    """Répartit les FIG dans des FIB de 30 octets + CRC."""
    out, cur = [], b""
    for f in figs:
        if len(cur) + len(f) > 30:
            out.append(cur)
            cur = b""
        cur += f
    out.append(cur)
    res = b""
    for data in out:
        data = data + b"\xff" + b"\x00" * (29 - len(data)) if len(data) < 30 else data
        c = _crc(data, _CCITT, 0xFFFF) ^ 0xFFFF
        fib = bytearray(data + bytes([c >> 8, c & 0xFF]))
        if corrupt and rnd.random() < 0.3:
            fib[rnd.randrange(32)] ^= 0x10
        res += fib
    return res


def to_fics(stream):
    stream += b"\x00" * (-len(stream) % 384)  # FIB nuls : CRC faux
    return [stream[i:i + 384] for i in range(0, len(stream), 384)]


def dump(ens, feeds):
    lines = [f"feed {i} {int(r)}" for i, r in enumerate(feeds)]
    lines.append(f"eid {ens.eid:04X}" if ens.eid is not None else "eid none")
    lines.append(f"label {ens.label}")
    for s in ens.services.values():
        lines.append(f"svc {s.sid:04X} subch {-1 if s.subch is None else s.subch} "
                     f"ascty {-1 if s.ascty is None else s.ascty} pty {s.pty} label {s.label}")
    for k in sorted(ens.bitrates):
        lines.append(f"br {k} {ens.bitrates[k]}")
    if ens.utc is None:
        lines.append("time none")
    else:
        lines.append(f"time {int(ens.utc.timestamp())} {ens.utc.microsecond // 1000} {int(ens.utc_long)}")
    lines.append("lto none" if ens.lto is None else f"lto {ens.lto}")
    lines.append(f"complete {int(ens.complete())}")
    lines.append("audio " + ",".join(f"{s.sid:04X}" for s in ens.audio_services()))
    lines.append(f"fib {ens.fib_ok} {ens.fib_bad}")
    return "\n".join(lines) + "\n"


def main():
    rnd = random.Random(7)
    groups = []
    # FIG 0/0, 1/0 (label d'ensemble EBU Latin avec caractères accentués)
    groups.append([fig0(0, bytes([0xF0, 0x01, 0x00, 0x00])),
                   fig1(0, 0xF001, b"MARSEILLE \x82T\x8a ", mask=0xFC00)])
    # FIG 0/2 : 3 services audio, un composant secondaire, un service de données en mode paquet
    svc = b""
    for sid, subch, ascty in ((0xFE43, 4, 63), (0xF405, 11, 63), (0xF201, 2, 0)):
        svc += sid.to_bytes(2, "big") + bytes([1, ascty, subch << 2 | 2])
    svc += (0xF999).to_bytes(2, "big") + bytes([2, 63, 7 << 2 | 0, 0xC0 | 5, 0x01])
    groups.append([fig0(2, svc)])
    # FIG 0/1 : forme courte (UEP) et longue (EEP-A niveau 3 = 88 kbit/s, EEP-B)
    sub = bytes([4 << 2, 0x00, 0x80 | (0 << 4) | (2 << 2) | (66 >> 8), 66 & 0xFF])   # 88 kbit/s : 11*6
    sub += bytes([11 << 2, 0x00, 0x80 | (0 << 4) | (2 << 2), 66])
    sub += bytes([2 << 2, 0x00, 37])                                                   # UEP 128
    sub += bytes([7 << 2, 0x00, 0x80 | (1 << 4) | (1 << 2) | (63 >> 8), 63])           # EEP-B : 3*21 → 96
    groups.append([fig0(1, sub)])
    # FIG 1/1 labels de services (dont un en UTF-8 : jeu 15)
    groups.append([fig1(1, 0xFE43, "CHANTE FRANCE", mask=0xFF00),
                   fig1(1, 0xF405, "ICI Provence".encode("utf-8").ljust(16), charset=15, mask=0xE000)])
    groups.append([fig1(1, 0xF201, "Radio \xe9t\xe9", charset=4)])
    # FIG 0/17 : PTy (forme v1 avec L et CC, et v2)
    groups.append([fig0(17, (0xFE43).to_bytes(2, "big") + bytes([0x30, 0x0F, 0x0A, 0x55])
                       + (0xF405).to_bytes(2, "big") + bytes([0x00, 0x04]))])
    # FIG 0/9 et 0/10 forme courte puis longue
    mjd = 61340  # 2026-10-27
    short = (mjd << 14) | (0 << 11) | (13 << 6) | 42
    groups.append([fig0(9, bytes([0x02, 0x00, 0x00])), fig0(10, short.to_bytes(4, "big"))])
    long_ = (mjd << 14) | (1 << 11) | (13 << 6) | 43
    groups.append([fig0(10, long_.to_bytes(4, "big") + bytes([(17 << 2) | 1, 0x2C]))])
    groups.append([fig0(10, ((mjd << 14) | (25 << 6)).to_bytes(4, "big"))])     # heure invalide
    groups.append([fig0(9, bytes([0x22]))])                                      # LTO négatif

    stream = b""
    for i, g in enumerate(groups):
        stream += fibs(g, rnd, corrupt=False)
        if i % 3 == 2:
            stream += fibs(g, rnd, corrupt=True)
    # répétitions mélangées
    allfigs = [f for g in groups[:6] for f in g]
    rnd.shuffle(allfigs)
    stream += fibs(allfigs, rnd, corrupt=True)
    fics = to_fics(stream)
    Path(sys.argv[1]).write_bytes(b"".join(fics))
    ens = Ensemble()
    feeds = [ens.feed(f) for f in fics]
    Path(sys.argv[2]).write_text(dump(ens, feeds), encoding="utf-8")


if __name__ == "__main__":
    main()
