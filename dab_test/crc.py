"""CRC-16 utilisés par le DAB (ETSI EN 300 401 / TS 102 563)."""


def _table(poly):
    table = []
    for i in range(256):
        c = i << 8
        for _ in range(8):
            c = (c << 1) ^ poly if c & 0x8000 else c << 1
        table.append(c & 0xFFFF)
    return table


_CCITT = _table(0x1021)
_FIRE = _table(0x782F)


def _crc(data, table, crc):
    for b in data:
        crc = ((crc << 8) & 0xFFFF) ^ table[(crc >> 8) ^ b]
    return crc


def ccitt_ok(block):
    """FIB et AU DAB+ : CRC-16 CCITT (init 0xFFFF, inversé) sur les 2 derniers octets."""
    return _crc(block[:-2], _CCITT, 0xFFFF) ^ 0xFFFF == (block[-2] << 8 | block[-1])


def firecode_ok(sf):
    """Superframe DAB+ : fire code des octets 2..10 comparé aux octets 0..1."""
    return _crc(sf[2:11], _FIRE, 0) == (sf[0] << 8 | sf[1])
