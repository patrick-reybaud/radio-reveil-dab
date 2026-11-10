"""Superframes DAB+ (ETSI TS 102 563) -> trames AAC ADTS.

Une superframe = 5 CIF de 24 ms = 120 * s octets (s = débit / 8), protégée par
s mots RS(120,110) entrelacés. Elle contient 2, 3, 4 ou 6 access units (AU) HE-AAC,
chacune terminée par un CRC-16.
"""
from dataclasses import dataclass

from reedsolo import ReedSolomonError, RSCodec

from crc import ccitt_ok, firecode_ok

# RS(255,245) raccourci à (120,110), GF(2^8) poly 0x11D, fcr 0
_RS = RSCodec(10, nsize=255, fcr=0, prim=0x11D, generator=2)

# (dac_rate, sbr_flag) -> (nombre d'AU, début de la 1re AU, index fréquence ADTS du cœur AAC)
_LAYOUT = {
    (0, 1): (2, 5, 8),   # 16 kHz cœur / 32 kHz SBR
    (0, 0): (4, 8, 5),   # 32 kHz
    (1, 1): (3, 6, 6),   # 24 kHz cœur / 48 kHz SBR
    (1, 0): (6, 11, 3),  # 48 kHz
}


@dataclass
class Stats:
    superframes: int = 0
    rs_fixed: int = 0       # octets corrigés par Reed-Solomon
    rs_failed: int = 0      # mots RS non corrigeables
    au_ok: int = 0
    au_bad: int = 0
    sync_lost: int = 0
    format: str = ""


def _adts(payload, freq_index, channels):
    n = len(payload) + 7
    return bytes((
        0xFF, 0xF1,
        (1 << 6) | (freq_index << 2) | (channels >> 2),  # profil AAC LC (SBR/PS implicites)
        ((channels & 3) << 6) | (n >> 11),
        (n >> 3) & 0xFF,
        ((n & 7) << 5) | 0x1F,
        0xFC,
    )) + payload


class SuperframeDecoder:
    def __init__(self, bitrate):
        self.s = bitrate // 8
        self.sf_len = 120 * self.s
        self.buf = bytearray()
        self.synced = False
        self.stats = Stats()

    def feed(self, data):
        """Ajoute des octets MSC et retourne la liste des trames ADTS décodées."""
        self.buf += data
        out = []
        while True:
            if not self.synced and not self._resync():
                break
            if len(self.buf) < self.sf_len:
                break
            sf = self._correct(bytes(self.buf[:self.sf_len]))
            if not (firecode_ok(sf) and self._au_starts(sf)):
                self.synced = False
                self.stats.sync_lost += 1
                del self.buf[:1]
                continue
            out += self._extract(sf)
            del self.buf[:self.sf_len]
        return out

    def _resync(self):
        last = len(self.buf) - self.sf_len
        for off in range(max(last + 1, 0)):
            sf = self.buf[off:off + self.sf_len]
            if firecode_ok(sf) and self._au_starts(sf):
                del self.buf[:off]
                self.synced = True
                return True
        if last > 0:
            del self.buf[:last]
        return False

    def _correct(self, sf):
        out = bytearray(sf)
        for j in range(self.s):
            try:
                _, codeword, errata = _RS.decode(bytearray(sf[j::self.s]))
            except ReedSolomonError:
                self.stats.rs_failed += 1
                continue
            if errata:
                self.stats.rs_fixed += len(errata)
                out[j::self.s] = codeword
        return bytes(out)

    def _au_starts(self, sf):
        dac, sbr = (sf[2] >> 6) & 1, (sf[2] >> 5) & 1
        num, first, _ = _LAYOUT[(dac, sbr)]
        starts, p = [first], 3
        for i in range(1, num):
            if i % 2:
                starts.append(sf[p] << 4 | sf[p + 1] >> 4)
            else:
                starts.append((sf[p + 1] & 0x0F) << 8 | sf[p + 2])
                p += 3
        starts.append(110 * self.s)
        if any(b - a < 3 for a, b in zip(starts, starts[1:])):
            return None
        return starts

    def _extract(self, sf):
        st = self.stats
        st.superframes += 1
        dac, sbr = (sf[2] >> 6) & 1, (sf[2] >> 5) & 1
        stereo, ps = (sf[2] >> 4) & 1, (sf[2] >> 3) & 1
        freq_index = _LAYOUT[(dac, sbr)][2]
        channels = 2 if stereo else 1
        codec = ("HE-AACv2" if ps else "HE-AAC") if sbr else "AAC-LC"
        st.format = f"{codec} {48 if dac else 32} kHz {'stéréo' if stereo or ps else 'mono'}"
        frames = []
        starts = self._au_starts(sf)
        for a, b in zip(starts, starts[1:]):
            au = sf[a:b]
            if ccitt_ok(au):
                st.au_ok += 1
                frames.append(_adts(au[:-2], freq_index, channels))
            else:
                st.au_bad += 1
        return frames
