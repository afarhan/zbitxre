#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""
stand_in_cluster.py — a pretend DX cluster on this computer, to try the
window's DX tab with, so that no real cluster is logged in on for a test.

    tests/stand_in_cluster.py [port] [seconds between spots]

It listens on the loopback address alone, port 7300 unless another is given;
in ~/.config/zbitx/cluster.ini the host is then 127.0.0.1:7300. It asks for a
callsign as AR-Cluster does, sends the spots below at once, with times a
minute apart up to now, and then one of them again every few seconds, or none
if the seconds are 0. Asked for SH/DX/100 it lists six older ones, a quarter of
an hour apart, in the form DXSpider has for it. A spot sent to it comes back as
from a cluster, but for one of N0REG,
which is refused, and of N0ANS, which is not answered. What it is sent is printed. The stations are made up.
"""

import socketserver
import sys
import threading
import time

SPOTS = [
    ("W3LPL-#", 14025.0, "JA1ABC", "CW 23 dB 25 WPM CQ"),
    ("K1XYZ", 14195.0, "ZL2XX", "up 5"),
    ("W4XYZ", 14030.5, "EA8ZZ", "CW 599 tnx"),
    ("DL1ABC", 14205.0, "PY2XX", "tnx QSO"),
    ("K9XX", 21074.0, "VK3AA", "FT8 -12 dB"),
    ("N3QQ", 7185.0, "G3ZZZ", "loud in FM18"),
    ("VE3XX", 14085.0, "9A1XX", "RTTY CQ"),
    ("W6XX", 18075.0, "VK9DX/P", "CW up 2 big pileup, listening up only"),
    ("K5XX", 28450.0, "LU1XX", "59 in TX"),
    ("N2XX", 10136.0, "TF3XX", ""),
    ("W1XX", 3795.0, "OH2XX", "SSB"),
    ("AA4XX", 14040.0, "5B4XX", "CW"),
]


def spot_line(spot, at):
    de, khz, dx, comment = spot
    # as DXSpider does, the observation is cut to its column
    return "DX de %-10s%8.1f  %-13s%-31s%sZ\r\n" % (
        de + ":", khz, dx, comment[:30], time.strftime("%H%M", time.gmtime(at)))


LISTED = [
    ("K3LR", 14010.0, "OLD1AA", "CW listed"),
    ("N5XX", 14260.0, "OLD2BB", "listed 59"),
    ("W7XX", 7025.0, "OLD3CC", ""),
    ("DL1ABC", 14240.0, "OLD4DD", "listed by DL"),
    ("W2XX", 7150.0, "OLD5EE", "tnx"),
    ("K1XX", 21300.0, "OLD6FF", "loud"),
]


def listed_line(spot, at):
    de, khz, dx, comment = spot
    when = time.strftime("%d-%b-%Y %H%MZ", time.gmtime(at))
    return "%9.1f %-11s %s %-30s<%s>\r\n" % (khz, dx, when, comment, de)


class Caller(socketserver.StreamRequestHandler):
    def handle(self):
        self.wfile.write(b"This is a pretend cluster.\r\nPlease enter your call: ")
        print("login:", self.rfile.readline().decode("ascii", "replace").strip(), flush=True)
        self.wfile.write(b"Hello.\r\n")
        now = time.time()
        for i, spot in enumerate(SPOTS):
            self.wfile.write(spot_line(spot, now - 60 * (len(SPOTS) - i)).encode())
        threading.Thread(target=self.answer, daemon=True).start()
        turn = 0
        while True:
            time.sleep(self.server.every_s or 3600)
            self.wfile.write(spot_line(SPOTS[turn % len(SPOTS)], time.time()).encode())
            turn += 1

    def answer(self):
        for line in self.rfile:
            said = line.decode("ascii", "replace").strip()
            print("asked:", said, flush=True)
            if said.upper() == "SH/DX/100":
                for i, spot in enumerate(LISTED):
                    self.wfile.write(listed_line(spot, time.time() - 900 * i - 780).encode())
            if said.upper().startswith("DX "):
                words = said.split(None, 3) + [""]
                if words[2] == "N0REG":
                    self.wfile.write(b"Sorry, your callsign is not registered here\r\n")
                elif words[2] != "N0ANS":
                    self.wfile.write(spot_line(("N0CALL", float(words[1]), words[2],
                                                words[3]), time.time()).encode())


class Cluster(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True


def main():
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 7300
    with Cluster(("127.0.0.1", port), Caller) as cluster:
        cluster.every_s = float(sys.argv[2]) if len(sys.argv) > 2 else 5
        cluster.serve_forever()


if __name__ == "__main__":
    main()
