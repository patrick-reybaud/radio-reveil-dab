"""Superframes DAB+ synthétiques → flux MSC avec erreurs, et résultat attendu de dabplus.py.

  gen_sf.py <débit> <graine> <flux.bin> <attendu.bin>

attendu.bin : u32 nombre d'AU, puis pour chaque AU u16 longueur + octets (sans CRC),
puis 6 u32 (superframes, rs_fixed, rs_failed, au_ok, au_bad, sync_lost) et le format sur 32 octets.
"""
import random
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "dab_test"))
from crc import _CCITT, _FIRE, _crc  # noqa: E402
from dabplus import _LAYOUT, _RS, SuperframeDecoder  # noqa: E402


def crc_ccitt(data):
    return _crc(data, _CCITT, 0xFFFF) ^ 0xFFFF


def build_superframe(rnd, s, dac, sbr, stereo, ps):
    num, first, _ = _LAYOUT[(dac, sbr)]
    total = 110 * s
    # Tailles d'AU aléatoires (au moins 8 octets)
    cuts = sorted(rnd.sample(range(first + 8, total - 8), num - 1))
    # écart minimal entre débuts
    starts = [first] + cuts + [total]
    if any(b - a < 8 for a, b in zip(starts, starts[1:])):
        return build_superframe(rnd, s, dac, sbr, stereo, ps)
    sf = bytearray(total)
    sf[2] = (dac << 6) | (sbr << 5) | (stereo << 4) | (ps << 3)
    p = 3
    for i in range(1, num):
        v = starts[i]
        if i % 2:
            sf[p] = v >> 4
            sf[p + 1] = (v & 0x0F) << 4
        else:
            sf[p + 1] |= v >> 8
            sf[p + 2] = v & 0xFF
            p += 3
    for a, b in zip(starts, starts[1:]):
        payload = bytes(rnd.randrange(256) for _ in range(b - a - 2))
        c = crc_ccitt(payload)
        sf[a:b] = payload + bytes([c >> 8, c & 0xFF])
    fire = _crc(sf[2:11], _FIRE, 0)  # couvre aussi le début de la 1re AU
    sf[0], sf[1] = fire >> 8, fire & 0xFF
    out = bytearray(120 * s)
    for j in range(s):
        col = bytes(sf[j::s])
        out[j::s] = _RS.encode(col)
    return out


def main():
    bitrate, seed, stream_path, expect_path = int(sys.argv[1]), int(sys.argv[2]), sys.argv[3], sys.argv[4]
    rnd = random.Random(seed)
    s = bitrate // 8
    stream = bytearray(rnd.randrange(256) for _ in range(rnd.randrange(0, 500)))  # démarrage au milieu
    for i in range(60):
        dac, sbr = rnd.randrange(2), rnd.randrange(2)
        stereo = rnd.randrange(2)
        ps = 0 if stereo else rnd.randrange(2)
        sf = build_superframe(rnd, s, dac, sbr, stereo, ps)
        kind = i % 10
        if kind in (1, 2, 3):          # quelques erreurs corrigeables
            for _ in range(rnd.randrange(1, 2 * s)):
                sf[rnd.randrange(len(sf))] ^= rnd.randrange(1, 256)
        elif kind == 4:                # rafale : mots RS non corrigeables, AU en erreur
            p = rnd.randrange(len(sf) - 40 * s)
            for k in range(p, p + 30 * s):
                sf[k] ^= rnd.randrange(1, 256)
        elif kind == 5:                # octets en trop : perte de synchro
            stream += bytes(rnd.randrange(256) for _ in range(rnd.randrange(1, 300)))
        elif kind == 6:                # superframe tronquée
            sf = sf[:rnd.randrange(len(sf))]
        stream += sf
    Path(stream_path).write_bytes(stream)

    dec = SuperframeDecoder(bitrate)
    frames = []
    cif = bitrate * 3
    for i in range(0, len(stream), cif):
        frames += dec.feed(bytes(stream[i:i + cif]))
    st = dec.stats
    out = bytearray(struct.pack("<I", len(frames)))
    for f in frames:
        au = f[7:]
        out += struct.pack("<H", len(au)) + au
    out += struct.pack("<6I", st.superframes, st.rs_fixed, st.rs_failed, st.au_ok, st.au_bad, st.sync_lost)
    out += st.format.encode("utf-8").ljust(32, b"\0")
    Path(expect_path).write_bytes(out)
    print(f"  {bitrate} kbit/s : SF={st.superframes} AU ok={st.au_ok} err={st.au_bad} "
          f"RS corr={st.rs_fixed} échec={st.rs_failed} resync={st.sync_lost}")


if __name__ == "__main__":
    main()
