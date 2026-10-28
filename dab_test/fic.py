"""Décodage du FIC : ensemble, services audio, sous-canaux, labels, PTy (ETSI EN 300 401)."""
from dataclasses import dataclass
from datetime import date, datetime, timedelta, timezone

from crc import ccitt_ok

FIB_LEN = 32

# Débit (kbit/s) des 64 entrées de la table UEP (forme courte FIG 0/1)
UEP_BITRATES = (
    [32] * 5 + [48] * 5 + [56] * 4 + [64] * 5 + [80] * 5 + [96] * 5 + [112] * 4
    + [128] * 5 + [160] * 5 + [192] * 5 + [224] * 5 + [256] * 5 + [320] * 3 + [384] * 3
)
EEP_A_DIV = (12, 8, 6, 4)    # taille = débit/8 * diviseur
EEP_B_DIV = (27, 21, 18, 15)  # taille = débit/32 * diviseur

ASCTY_MP2, ASCTY_AAC = 0, 63

MJD_EPOCH = date(1858, 11, 17)  # jour 0 du jour julien modifié


@dataclass
class Service:
    sid: int
    label: str = ""
    subch: int = None
    ascty: int = None
    pty: int = 0  # genre (FIG 0/17, code international), 0 = aucun

    @property
    def kind(self):
        return {ASCTY_MP2: "DAB", ASCTY_AAC: "DAB+"}.get(self.ascty, f"ascty {self.ascty}")


# Jeu de caractères EBU Latin (ETSI TS 101 756, charset 0), octets 0x80 à 0xFF
EBU_LATIN_HIGH = (
    "áàéèíìóòúùÑÇŞß¡Ĳ"
    "âäêëîïôöûüñçşğıĳ"
    "ªα©‰Ğěňőπ€£$←↑→↓"
    "º¹²³±İńűµ¿÷°¼½¾§"
    "ÁÀÉÈÍÌÓÒÚÙŘČŠŽĐĿ"
    "ÂÄÊËÎÏÔÖÛÜřčšžđŀ"
    "ÃÅÆŒŷÝÕØÞŊŔĆŚŹŦð"
    "ãåæœŵýõøþŋŕćśźŧ "
)


def _label(charset, raw):
    if charset == 15:
        text = raw.decode("utf-8", "replace")
    elif charset == 0:
        text = "".join(chr(b) if b < 0x80 else EBU_LATIN_HIGH[b - 0x80] for b in raw)
    else:
        text = raw.decode("latin-1")
    return text.replace("\x00", "").strip()


class Ensemble:
    def __init__(self):
        self.eid = None
        self.label = ""
        self.services = {}  # SId -> Service
        self.bitrates = {}  # SubChId -> kbit/s
        self.utc = None     # date et heure UTC de la dernière FIG 0/10
        self.utc_long = False  # forme longue : secondes et millisecondes présentes
        self.lto = None     # décalage local de l'ensemble en minutes (FIG 0/9)
        self.fib_ok = 0
        self.fib_bad = 0

    def complete(self):
        audio = [s for s in self.services.values() if s.subch is not None]
        return bool(self.label and audio) and all(
            s.label and s.subch in self.bitrates for s in audio)

    def audio_services(self):
        return sorted((s for s in self.services.values() if s.subch is not None),
                      key=lambda s: s.label.lower())

    def feed(self, fic):
        """Analyse 384 octets de FIC. Retourne True si une information nouvelle est apparue."""
        before = self._signature()
        for i in range(0, len(fic) - FIB_LEN + 1, FIB_LEN):
            fib = fic[i:i + FIB_LEN]
            if not ccitt_ok(fib):
                self.fib_bad += 1
                continue
            self.fib_ok += 1
            p = 0
            while p < 30 and fib[p] != 0xFF:
                ftype, length = fib[p] >> 5, fib[p] & 0x1F
                body = fib[p + 1:p + 1 + length]
                p += 1 + length
                if length == 0 or p > 30:
                    break
                if ftype == 0:
                    self._fig0(body)
                elif ftype == 1:
                    self._fig1(body)
        return self._signature() != before

    def _signature(self):
        return (self.eid, self.label, len(self.bitrates),
                tuple((s.sid, s.label, s.subch) for s in self.services.values()))

    def _service(self, sid):
        return self.services.setdefault(sid, Service(sid))

    def _fig0(self, body):
        pd, ext, data = (body[0] >> 5) & 1, body[0] & 0x1F, body[1:]
        if ext == 0 and len(data) >= 2:
            self.eid = data[0] << 8 | data[1]
        elif ext == 1:
            self._fig0_1(data)
        elif ext == 2 and pd == 0:
            self._fig0_2(data)
        elif ext == 9 and data:
            lto = (data[0] & 0x1F) * 30  # par demi-heures
            self.lto = -lto if data[0] & 0x20 else lto
        elif ext == 10 and len(data) >= 4:
            self._fig0_10(data)
        elif ext == 17 and pd == 0:
            self._fig0_17(data)

    def _fig0_1(self, data):
        p = 0
        while p + 3 <= len(data):
            subch = data[p] >> 2
            if data[p + 2] & 0x80 == 0:  # forme courte : table UEP
                self.bitrates[subch] = UEP_BITRATES[data[p + 2] & 0x3F]
                p += 3
                continue
            if p + 4 > len(data):
                break
            option, level = (data[p + 2] >> 4) & 7, (data[p + 2] >> 2) & 3
            size = (data[p + 2] & 3) << 8 | data[p + 3]
            if option == 0:
                self.bitrates[subch] = size // EEP_A_DIV[level] * 8
            elif option == 1:
                self.bitrates[subch] = size // EEP_B_DIV[level] * 32
            p += 4

    def _fig0_2(self, data):
        p = 0
        while p + 3 <= len(data):
            sid = data[p] << 8 | data[p + 1]
            num = data[p + 2] & 0x0F
            p += 3
            for _ in range(num):
                if p + 2 > len(data):
                    return
                tmid, b1 = data[p] >> 6, data[p + 1]
                primary = (b1 >> 1) & 1
                if tmid == 0 and primary:
                    svc = self._service(sid)
                    svc.ascty, svc.subch = data[p] & 0x3F, b1 >> 2
                p += 2

    def _fig0_17(self, data):
        # SId(16) S/D P/S L CC rfa(4) [langue(8)] rfa(3) code international(5) [CC(8)]
        # (EN 300 401 v1.4 ; en v2 les drapeaux L et CC sont réservés à 0)
        p = 0
        while p + 4 <= len(data):
            sid = data[p] << 8 | data[p + 1]
            l_flag, cc_flag = data[p + 2] & 0x20, data[p + 2] & 0x10
            q = p + 3 + (1 if l_flag else 0)
            if q >= len(data):
                return
            self._service(sid).pty = data[q] & 0x1F
            p = q + 1 + (1 if cc_flag else 0)

    def _fig0_10(self, data):
        # rfu(1) MJD(17) LSI(1) rfu(1) UTC flag(1) heures(5) minutes(6) [secondes(6) ms(10)]
        v = int.from_bytes(data[:4], "big")
        long_form = bool(v >> 11 & 1)
        sec = ms = 0
        if long_form:
            if len(data) < 6:
                return
            sec, ms = data[4] >> 2, (data[4] & 3) << 8 | data[5]
        day = MJD_EPOCH + timedelta(days=v >> 14 & 0x1FFFF)
        try:
            self.utc = datetime(day.year, day.month, day.day, v >> 6 & 0x1F, v & 0x3F,
                                sec, ms * 1000, tzinfo=timezone.utc)
        except ValueError:
            return
        self.utc_long = long_form

    def _fig1(self, body):
        charset, ext = body[0] >> 4, body[0] & 7
        if ext == 0 and len(body) >= 19:
            self.eid = body[1] << 8 | body[2]
            self.label = _label(charset, body[3:19])
        elif ext == 1 and len(body) >= 19:
            self._service(body[1] << 8 | body[2]).label = _label(charset, body[3:19])
