"""Pilote USB du récepteur DAB/DAB+ wRadio C100 (VID:PID 16c0:05dc, "DAB USB Dongle").

Protocole « high-level » (firmware >= 5) : le MCU du dongle pilote seul le
démodulateur ; l'hôte récupère le FIC (12 FIB de 32 octets) et le MSC brut
d'un sous-canal, puis décode lui-même.

Trame : une écriture sur EP 0x02, puis une lecture de longueur fixe sur EP 0x82.
Octet 0 de la réponse = commande | 0x80. Champs multi-octets en little-endian.
Réf. : github.com/jvspier/dabplayplus docs/protocol-c100-highlevel.md
"""
import struct
import time

import usb.backend.libusb1
import usb.core
import usb.util

VID, PID = 0x16C0, 0x05DC
EP_OUT, EP_IN = 0x02, 0x82
LIBUSB_PATHS = ("/opt/homebrew/lib/libusb-1.0.dylib", "/usr/local/lib/libusb-1.0.dylib")

CMD_ECHO, CMD_VERSION, CMD_IDENTIFY = 0x00, 0x01, 0x02
CMD_POWER, CMD_DUAL_INIT = 0x10, 0x59
CMD_MSC_READ, CMD_MSC_SIZE, CMD_STREAM = 0x40, 0x41, 0x43
CMD_FIC_READ, CMD_STATUS = 0x44, 0x46
CMD_TUNE, CMD_START_AUDIO, CMD_STOP = 0x48, 0x49, 0x58

FIC_LEN = 384

# Bande III (kHz)
CHANNELS = {
    "5A": 174928, "5B": 176640, "5C": 178352, "5D": 180064,
    "6A": 181936, "6B": 183648, "6C": 185360, "6D": 187072,
    "7A": 188928, "7B": 190640, "7C": 192352, "7D": 194064,
    "8A": 195936, "8B": 197648, "8C": 199360, "8D": 201072,
    "9A": 202928, "9B": 204640, "9C": 206352, "9D": 208064,
    "10A": 209936, "10N": 210096, "10B": 211648, "10C": 213360, "10D": 215072,
    "11A": 216928, "11N": 217088, "11B": 218640, "11C": 220352, "11D": 222064,
    "12A": 223936, "12N": 224096, "12B": 225648, "12C": 227360, "12D": 229072,
    "13A": 230784, "13B": 232496, "13C": 234208, "13D": 235776, "13E": 237488,
    "13F": 239200,
}


class C100Error(Exception):
    pass


def _backend():
    backend = usb.backend.libusb1.get_backend()
    if backend:
        return backend
    for path in LIBUSB_PATHS:
        backend = usb.backend.libusb1.get_backend(find_library=lambda _, p=path: p)
        if backend:
            return backend
    raise C100Error("libusb-1.0 introuvable (brew install libusb)")


class C100:
    def __init__(self):
        dev = usb.core.find(idVendor=VID, idProduct=PID, backend=_backend())
        if dev is None:
            raise C100Error("Dongle 16c0:05dc non trouvé")
        # 16c0:05dc est un ID partagé : on vérifie que c'est bien le dongle DAB
        if dev.product != "DAB USB Dongle":
            raise C100Error(f"Périphérique 16c0:05dc inattendu : {dev.product!r}")
        dev.set_configuration()
        usb.util.claim_interface(dev, 0)
        self.dev = dev
        self.manufacturer = dev.manufacturer
        self.fw = 0
        self.ident = b""

    @property
    def dual(self):
        return self.ident == b"C2D"

    def close(self):
        usb.util.release_interface(self.dev, 0)
        usb.util.dispose_resources(self.dev)

    def _xfer(self, cmd, reply_len=4, timeout=2000):
        self.dev.write(EP_OUT, bytes(cmd), 2000)
        size = max(64, (reply_len + 63) // 64 * 64)
        try:
            reply = bytes(self.dev.read(EP_IN, size, timeout))
        except usb.core.USBTimeoutError:
            raise C100Error(f"Pas de réponse à la commande 0x{cmd[0]:02x}") from None
        if not reply or reply[0] != cmd[0] | 0x80:
            raise C100Error(f"Réponse invalide à 0x{cmd[0]:02x} : {reply[:8].hex(' ')}")
        return reply

    def init(self):
        if self._xfer([CMD_ECHO, 0, 0, 0], timeout=8000)[1:4] != b"DAB":
            raise C100Error("Echo inattendu")
        self.fw = self._xfer([CMD_VERSION, 0, 0, 0], timeout=10000)[3]
        self.ident = self._xfer([CMD_IDENTIFY, 0, 0, 0], 5, timeout=10000)[1:4]
        if self.dual:
            self._xfer([CMD_POWER, 0, 0, 1], timeout=8000)
            self._xfer([CMD_DUAL_INIT, 0, 0, 0], 2, timeout=8000)

    def stream(self, on):
        if not on and self.fw <= 4:
            self._xfer([CMD_MSC_SIZE, 0, 0, 0])
        else:
            self._xfer([CMD_STREAM, 0, 0, int(on), 0])

    def tune(self, khz, attempts=1):
        """Retourne True si le multiplex est verrouillé."""
        self.stream(False)
        for i in range(attempts):
            reply = self._xfer(bytes([CMD_TUNE, 0]) + struct.pack("<I", khz), 5, timeout=5000)
            if reply[1] == 1:
                return True
            time.sleep(0.02)
        return False

    def status(self):
        """(octets MSC en attente, octets FIC en attente, octets paquets, signal [0 = parfait])"""
        reply = self._xfer([CMD_STATUS, 0, 0, 0], 14 if self.dual else 12)
        return struct.unpack_from("<HHHH", reply, 2)

    def read_fic(self):
        reply = self._xfer([CMD_FIC_READ, 0, FIC_LEN & 0xFF, FIC_LEN >> 8], FIC_LEN + 4)
        return reply[4:4 + FIC_LEN]

    def read_msc(self, n):
        reply = self._xfer(bytes([CMD_MSC_READ, 0]) + struct.pack("<H", n), n + 4)
        m = struct.unpack_from("<H", reply, 2)[0]
        return reply[4:4 + m]

    def start_audio(self, khz, bitrate, subch):
        self.stream(False)
        self._xfer(bytes([CMD_START_AUDIO, 0]) + struct.pack("<IHBB", khz, bitrate, subch, 1), 5)
        if self.dual:
            self._xfer(bytes([CMD_MSC_SIZE, 0]) + struct.pack("<H", bitrate * 3))
        self.stream(True)

    def stop(self):
        self.stream(False)
        self._xfer([CMD_STOP, 0, 0, 0], 2, timeout=8000)
