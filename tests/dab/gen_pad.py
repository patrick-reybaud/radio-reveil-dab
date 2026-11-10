"""AU DAB+ synthétiques transportant un PAD (DLS, DL Plus, diaporama MOT).

  gen_pad.py <aus.bin> <attendu.txt> <image.bin>

aus.bin : suite d'AU (u16 longueur + octets, sans CRC). attendu.txt : callbacks attendus.
Encodeur écrit d'après EN 300 401 §7.4, TS 102 980 et EN 301 234, indépendamment du décodeur C.
"""
import random
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "dab_test"))
from crc import _CCITT, _crc  # noqa: E402

XPAD_LEN = [4, 6, 8, 12, 16, 24, 32, 48]
APP_DGLI, APP_DLS, APP_DLS_CONT, APP_MOT, APP_MOT_CONT = 1, 2, 3, 12, 13


def with_crc(data):
    c = _crc(data, _CCITT, 0xFFFF) ^ 0xFFFF
    return bytes(data) + bytes([c >> 8, c & 0xFF])


def dls_segments(text, toggle, charset=0):
    raw = text.encode("latin-1") if charset != 15 else text.encode("utf-8")
    chunks = [raw[i:i + 16] for i in range(0, len(raw), 16)]
    dgs = []
    for n, chunk in enumerate(chunks):
        first, last = n == 0, n == len(chunks) - 1
        b0 = toggle << 7 | first << 6 | last << 5 | (len(chunk) - 1)
        b1 = charset << 4 if first else n << 4
        dgs.append(with_crc(bytes([b0, b1]) + chunk))
    return dgs


def dlplus(link, tags, running=1, item_toggle=0, toggle=None):
    """Commande DL Plus ; link = bit de bascule du label visé (octet 1, bit 7). Le bit de
    bascule propre de la commande est volontairement l'inverse, pour vérifier qu'on lit le
    bon bit."""
    toggle = 1 - link if toggle is None else toggle
    field = bytes([0 << 4 | item_toggle << 3 | running << 2 | (len(tags) - 1)])
    for ctype, start, length in tags:
        field += bytes([ctype, start, length - 1])
    return with_crc(bytes([toggle << 7 | 0x70 | 2, link << 7 | (len(field) - 1)]) + field)


def dls_clear(toggle):
    return with_crc(bytes([toggle << 7 | 0x70 | 1, 0]))


def mot_dg(dgtype, tid, segnum, last, data, continuity=0):
    b = bytes([0x40 | 0x20 | 0x10 | dgtype, continuity << 4])
    b += struct.pack(">H", last << 15 | segnum)
    b += bytes([0x10 | 2]) + struct.pack(">H", tid)
    b += struct.pack(">H", len(data)) + data
    return with_crc(b)


def mot_object(tid, body, name, seg_size):
    name_raw = bytes([0 << 4]) + name.encode("latin-1")
    params = bytes([0xC0 | 0x0C, len(name_raw)]) + name_raw     # ContentName (PLI 3)
    params += bytes([0x40 | 0x05, 0x00])                          # paramètre 1 octet ignoré
    hsize = 7 + len(params)
    core = (len(body) << 28 | hsize << 15 | 2 << 9 | 1).to_bytes(7, "big")  # image / JPEG
    dgs = [mot_dg(3, tid, 0, 1, core + params)]
    segs = [body[i:i + seg_size] for i in range(0, len(body), seg_size)]
    for n, seg in enumerate(segs):
        dgs.append(mot_dg(4, tid, n, n == len(segs) - 1, seg))
    return dgs


def au(xpad=b"", xpad_ind=0, ci=False, rnd=None):
    pad = bytes(reversed(xpad)) + bytes([xpad_ind << 4, ci << 1])
    n = len(pad)
    dse = bytes([0x80, n]) if n < 255 else bytes([0x80, 255, n - 255])
    tail = bytes(rnd.randrange(256) for _ in range(rnd.randrange(5, 40)))
    return dse + pad + tail


def length_index(n, maxlen):
    for i, ln in enumerate(XPAD_LEN):
        if ln >= n or ln == maxlen:
            return i
    return len(XPAD_LEN) - 1


class Stream:
    def __init__(self, start_app, cont_app, maxlen):
        self.start_app, self.cont_app, self.maxlen = start_app, cont_app, maxlen
        self.queue, self.cur, self.pos = [], None, 0

    def pending(self):
        return self.cur is not None or bool(self.queue)

    def subfield(self):
        """(type d'application, données du sous-champ) pour le prochain X-PAD."""
        if self.cur is None:
            self.cur, self.pos = self.queue.pop(0), 0
        start = self.pos == 0
        rest = len(self.cur) - self.pos
        li = length_index(rest, self.maxlen)
        n = XPAD_LEN[li]
        data = self.cur[self.pos:self.pos + n].ljust(n, b"\0")
        self.pos += n
        if self.pos >= len(self.cur):
            self.cur = None
        return (self.start_app if start else self.cont_app), li, data, start


def ci_xpad(fields):
    """X-PAD variable avec liste de CI : fields = [(app, li, data)]"""
    cis = bytes(li << 5 | app for app, li, _ in fields)
    if len(fields) < 4:
        cis += b"\0"
    return cis + b"".join(d for _, _, d in fields)


def main():
    rnd = random.Random(3)
    aus, expect = [], []

    def emit(text, artist="", title=""):
        expect.append(f"dls {text}|{artist}|{title}")

    # 1. DLS seul, X-PAD variable : début avec CI, suite sans CI (longueur exacte)
    label1 = "Miles Davis - So What sur FIP"
    for rep in range(2):    # répété : un seul callback
        for dg in dls_segments(label1, 0):
            aus.append(au(ci_xpad([(APP_DLS, 4, dg[:16])]), 2, True, rnd))
            if len(dg) > 16:
                aus.append(au(dg[16:], 2, False, rnd))
        if rep == 0:
            emit(label1)
    dg = dlplus(0, [(4, 0, 11), (1, 14, 7)])
    aus.append(au(ci_xpad([(APP_DLS, length_index(len(dg), 16), dg.ljust(16, b"\0")[:16])]), 2, True, rnd))
    if len(dg) > 16:
        aus.append(au(dg[16:], 2, False, rnd))
    emit(label1, "Miles Davis", "So What")
    aus.append(au(rnd=rnd))                         # AU avec PAD sans X-PAD
    aus.append(bytes([0x21, 0x10, 0x00]))           # AU sans DSE

    # data group DLS au CRC faux : ignoré
    bad = bytearray(dls_segments("PERDU", 1)[0])
    bad[3] ^= 1
    aus.append(au(ci_xpad([(APP_DLS, 4, bytes(bad).ljust(16, b"\0"))]), 2, True, rnd))

    # 2. Image MOT (en-tête + corps segmenté) entrelacée avec un nouveau label et son DL Plus
    image = bytes([0xFF, 0xD8]) + bytes(rnd.randrange(256) for _ in range(696)) + bytes([0xFF, 0xD9])
    Path(sys.argv[3]).write_bytes(image)
    mot = Stream(APP_MOT, APP_MOT_CONT, 48)
    for _ in range(2):      # carrousel : objet envoyé deux fois, un seul callback
        mot.queue += mot_object(0x1234, image, "cover.jpg", 256)
    dls = Stream(APP_DLS, APP_DLS_CONT, 16)
    label2 = "Now: Daft Punk - One More Time"
    dls.queue += dls_segments(label2, 1) + [dlplus(1, [(4, 5, 9), (1, 17, 13)])]
    while mot.pending() or dls.pending():
        fields = []
        if dls.pending():
            app, li, data, _ = dls.subfield()
            fields.append((app, li, data))
        if mot.pending():
            if mot.cur is None:     # longueur du prochain data group MOT : DGLI juste avant
                fields.append((APP_DGLI, 0, with_crc(struct.pack(">H", len(mot.queue[0])))))
            app, li, data, _ = mot.subfield()
            fields.append((app, li, data))
        aus.append(au(ci_xpad(fields[:4]), 2, True, rnd))
    emit(label2)
    emit(label2, "Daft Punk", "One More Time")
    expect.append(f"slide 1 {len(image)} cover.jpg")
    # 3. X-PAD court : CI + 3 octets, puis suites de 4 octets sans CI
    label3 = "Short X-PAD OK"
    for dg in dls_segments(label3, 0):
        aus.append(au(bytes([APP_DLS]) + dg[:3], 1, True, rnd))
        for i in range(3, len(dg), 4):
            aus.append(au(dg[i:i + 4].ljust(4, b"\0"), 1, False, rnd))
    emit(label3)            # DL Plus de bascule 1 : ne s'applique plus
    # 4. Effacement
    aus.append(au(ci_xpad([(APP_DLS, 0, dls_clear(1))]), 2, True, rnd))
    emit("")

    out = b"".join(struct.pack("<H", len(a)) + a for a in aus)
    Path(sys.argv[1]).write_bytes(out)
    Path(sys.argv[2]).write_text("\n".join(expect) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
