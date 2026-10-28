"""Vecteurs de test RS(120,110) générés avec reedsolo (même codec que dab_test/dabplus.py).

Format binaire, par vecteur : 120 octets reçus, 1 octet statut (0 = corrigé, 1 = échec),
1 octet nombre d'octets corrigés, 120 octets attendus après correction.
"""
import random
import sys

from reedsolo import ReedSolomonError, RSCodec

RS = RSCodec(10, nsize=255, fcr=0, prim=0x11D, generator=2)


def main(path, count=3000):
    rnd = random.Random(1234)
    out = bytearray()
    for i in range(count):
        msg = bytes(rnd.randrange(256) for _ in range(110))
        cw = bytearray(RS.encode(msg))
        nerr = i % 9  # 0..8 erreurs
        rx = bytearray(cw)
        for p in rnd.sample(range(120), nerr):
            rx[p] ^= rnd.randrange(1, 256)
        try:
            _, fixed, errata = RS.decode(bytearray(rx))
            out += rx + bytes([0, len(errata)]) + bytes(fixed)
        except ReedSolomonError:
            out += rx + bytes([1, 0]) + rx
    open(path, "wb").write(out)


if __name__ == "__main__":
    main(sys.argv[1])
