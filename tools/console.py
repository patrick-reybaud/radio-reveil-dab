#!/usr/bin/env python3
"""Console série de la carte (ST-LINK VCP).

  console.py [-t secondes] [-p port] [-s "cmd1;wait 5;cmd2"]

-s envoie des commandes séparées par « ; » ; « wait N » attend N secondes entre deux.
Tout ce que la carte écrit est affiché pendant la durée donnée (0 = sans fin).
"""
import argparse
import glob
import sys
import time

import serial

ap = argparse.ArgumentParser()
ap.add_argument("-t", "--time", type=float, default=0, help="durée de lecture (0 = sans fin)")
ap.add_argument("-p", "--port")
ap.add_argument("-s", "--send", help="commandes à envoyer, séparées par ;")
args = ap.parse_args()
port = args.port or sorted(glob.glob("/dev/cu.usbmodem*"))[0]
script = [c.strip() for c in args.send.split(";")] if args.send else []
with serial.Serial(port, 115200, timeout=0.1) as s:
    t0 = time.time()
    next_cmd = t0
    while not args.time or time.time() - t0 < args.time:
        if script and time.time() >= next_cmd:
            cmd = script.pop(0)
            if cmd.startswith("wait "):
                next_cmd = time.time() + float(cmd[5:])
            else:
                s.write(cmd.encode() + b"\r")
        try:
            data = s.read(4096)
        except serial.SerialException:
            time.sleep(0.1)
            continue
        if data:
            sys.stdout.write(data.decode("utf-8", "replace"))
            sys.stdout.flush()
