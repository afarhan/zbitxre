#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Ashhar Farhan
"""
test_remote.py — a radio reached through the service, from end to end.

    make remote && python3 accounts/test_remote.py

Everything is the real thing but the radio: the service's TCP side
(remote.py), the accounts it shares with the website, and the radio's
daemon, the C program zbitx_remote, which must have been built. In the
radio program's place is a few lines here that speak its protocol: it tells
each client its controls as they connect, takes what clients set, answers
"log", and like a real radio is never quiet. The client is a few lines here
too, answering the challenge as PROTOCOL.md says. All of it runs on this
computer, on ports of its own, with nothing sent anywhere else.

The daemon asks the website again every quarter of a minute while its radio
has not been added there, so the tests that add one take that long each.
"""

import asyncio
import hashlib
import hmac
import math
import os
import secrets
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import accounts
import decodes
import ip_places
import remote

DAEMON = os.path.join(HERE, "..", "zbitx_remote")
# REMOTE_STATUS while the website does not know the radio
NOT_ADDED = "ADD RADIO_KEY AT MY.SBITX.NET"
PASSWORD = "correct horse battery"


class Mail:
    def __init__(self):
        self.sent = []

    def send(self, to, subject, text):
        self.sent.append(text)


class RadioProgram:
    """in place of sdr: every client is told the controls, what a client
    sets is kept and told to the others, and log is answered. Like a real
    radio it is never quiet: its meter's reading is told to every client
    five times a second, which is what first caught the service out, its
    copy of the settings waiting for a pause that a radio never makes"""

    def __init__(self):
        self.controls = {"FREQ": "7074000", "MODE": "USB", "MYCALLSIGN": "VU2ESE",
                         "MYGRID": "MK97",
                         "REMOTE": "OFF", "STREAMING": "OFF", "REMOTE_STATUS": ""}
        self.clients = []
        self.messages = []
        self.wanting_messages = []
        self.lock = threading.Lock()
        self.listener = socket.create_server(("127.0.0.1", 0))
        self.port = self.listener.getsockname()[1]
        self.is_open = True
        threading.Thread(target=self.accept, daemon=True).start()
        threading.Thread(target=self.meter, daemon=True).start()

    def meter(self):
        reading = 500
        while self.is_open:
            reading = 500 + (reading + 1) % 6
            self.set("SMETER", str(reading))
            time.sleep(0.2)

    def accept(self):
        while True:
            try:
                client, _ = self.listener.accept()
            except OSError:
                return
            with self.lock:
                self.clients.append(client)
                for name, value in self.controls.items():
                    try:
                        client.sendall(("%s %s\n" % (name, value)).encode())
                    except OSError:
                        pass
            threading.Thread(target=self.serve, args=(client,), daemon=True).start()

    def serve(self, client):
        waiting = b""
        while True:
            try:
                data = client.recv(4096)
            except OSError:
                data = b""
            if not data:
                break
            waiting += data
            while b"\n" in waiting:
                line, waiting = waiting.split(b"\n", 1)
                self.take(client, line.decode())
        with self.lock:
            if client in self.clients:
                self.clients.remove(client)
        client.close()

    def take(self, client, line):
        # a client that asks for the messages copied in FT8 is told those
        # there are, and is told each one after as it is copied
        if line == "messages on":
            with self.lock:
                self.wanting_messages.append(client)
                for message in self.messages:
                    client.sendall(("MESSAGE %s\n" % message).encode())
            return
        if line == "log":
            client.sendall(b"LOG_LIST 2 \nLOG 972|2026-04-08|04:45|7130|LSB|VU2XZ|59|59\n"
                           b"LOG 961|2026-04-02|14:10|14074|FT8|VU2ESE|-14 MK97|-09 MK81\n")
            return
        name, _, value = line.partition(" ")
        self.set(name, value, client)

    def copy(self, message):
        """a message is copied in FT8: those who asked are told"""
        with self.lock:
            self.messages.append(message)
            for client in self.wanting_messages:
                try:
                    client.sendall(("MESSAGE %s\n" % message).encode())
                except OSError:
                    pass

    def set(self, name, value, but=None):
        with self.lock:
            self.controls[name] = value
            for client in self.clients:
                if client is not but:
                    try:
                        client.sendall(("%s %s\n" % (name, value)).encode())
                    except OSError:
                        pass

    def close(self):
        self.is_open = False
        self.listener.close()


class Client:
    """the owner's client: it names its radio and answers the challenge with
    the password of that radio's account, stretched with the callsign"""

    def __init__(self, port, name, password=None):
        password = PASSWORD if password is None else password
        key = accounts.client_key_of(password, name.partition("-")[0])
        self.socket = socket.create_connection(("127.0.0.1", port), timeout=15)
        self.file = self.socket.makefile("rw", newline="\n")
        challenge = self.read().split()[1]
        nonce = secrets.token_hex(16)
        self.say("AUTH client %s %s %s" % (
            name, nonce, remote.proof(key, "client", name, challenge, nonce)))
        self.welcome = self.read()
        words = self.welcome.split()
        self.is_server_proven = (len(words) == 3 and hmac.compare_digest(
            words[2], remote.proof(key, "server", name, challenge, nonce)))

    def say(self, line):
        self.file.write(line + "\n")
        self.file.flush()

    def read(self):
        """the next line that is not the meter's, nor the gateway's word on
        one of its connections, which comes when it comes"""
        line = self.file.readline().strip()
        while line.startswith(("SMETER ", "BLUETOOTH_STATUS ", "SOUND_CARD_STATUS ",
                               "CAT_STATUS ", "VOIP_STATUS ", "RADIO_KEY ")):
            line = self.file.readline().strip()
        return line

    def read_until(self, last):
        lines = []
        while True:
            line = self.read()
            if not line:
                return lines
            lines.append(line)
            if line.startswith(last):
                return lines

    def close(self):
        self.file.close()
        self.socket.close()


# the gateway's filter runs on from one packet into the next, so the first
# of a packet's 160 bytes have some of the packet before in them; the tests
# look at the rest
SETTLING = 16


def linear_of(ulaw):
    """the 16-bit sample a byte of mu-law stands for"""
    value = ~ulaw & 0xff
    size = (((value & 0x0f) << 3) + 0x84) << ((value & 0x70) >> 4)
    return 0x84 - size if value & 0x80 else size - 0x84


class Speaker:
    """in place of the radio program's sound: RTP packets to the group on
    loopback, as rtp_audio.c sends them, 16-bit samples at 48000 a second,
    each packet a steady level that says which packet it is. The gateway
    makes the telephone's sound of it, and a steady level comes out one
    byte of mu-law over and over"""

    def __init__(self):
        self.out = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.out.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF,
                            socket.inet_aton("127.0.0.1"))
        self.out.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 0)
        self.sequence = 1000

    def play(self):
        """one packet; returns what a listener is to hear of it, the bytes
        of mu-law after the first few"""
        self.sequence += 1
        said = self.sequence % 100 + 1
        header = struct.pack(">BBHII", 0x80, 96, self.sequence & 0xffff,
                             self.sequence * 960, 0x5b17)
        self.out.sendto(header + struct.pack(">h", linear_of(said)) * 960,
                        ("239.255.73.88", 5004))
        return bytes([said]) * (160 - SETTLING)


class Browser:
    """a browser's WebSocket to the service, as nginx hands it on; nobody is
    signed in"""

    def __init__(self, port, origin, radio, address="203.0.113.7", path="/listen", cookie=""):
        self.socket = socket.create_connection(("127.0.0.1", port), timeout=5)
        self.socket.sendall((
            "GET %s?radio=%d HTTP/1.1\r\nHost: x\r\nUpgrade: websocket\r\n"
            "Connection: Upgrade\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
            "Sec-WebSocket-Version: 13\r\nOrigin: %s\r\nX-Real-IP: %s\r\n"
            "Cookie: sid=%s\r\n\r\n" % (path, radio, origin, address, cookie)).encode())
        self.waiting = b""
        answer = b""
        while b"\r\n\r\n" not in answer:
            more = self.socket.recv(1)
            if not more:
                break
            answer += more
        self.status = answer.split(b"\r\n")[0].decode()
        self.is_accepted = b"s3pPLMBiTxaQ9kYGzzhZRbK+xOo=" in answer

    def take(self, count):
        while len(self.waiting) < count:
            more = self.socket.recv(4096)
            if not more:
                raise ConnectionError("closed")
            self.waiting += more
        taken, self.waiting = self.waiting[:count], self.waiting[count:]
        return taken

    def read(self, with_the_count=False):
        """the next message: a text as str, sound as bytes. How many are
        listening, which is said whenever it changes, is passed over
        unless it is asked for"""
        while True:
            head = self.take(2)
            length = head[1]
            if length == 126:
                length = struct.unpack(">H", self.take(2))[0]
            body = self.take(length)
            if head[0] & 0x0f != 1:
                return body[SETTLING:]
            if with_the_count or not body.startswith(b"listening "):
                return body.decode()

    def speak(self, sound):
        """a binary message of under 65536 bytes, masked as a browser's
        must be"""
        self.socket.sendall(bytes([0x82, 0x80 | 126]) + struct.pack(">H", len(sound))
                            + bytes([1, 2, 3, 4])
                            + bytes(byte ^ (1, 2, 3, 4)[at % 4] for at, byte in enumerate(sound)))

    def say(self, text):
        """a text message, masked as a browser's must be"""
        body = text.encode()
        self.socket.sendall(bytes([0x81, 0x80 | len(body), 1, 2, 3, 4])
                            + bytes(byte ^ (1, 2, 3, 4)[at % 4] for at, byte in enumerate(body)))

    def lines(self, seconds=2):
        """the lines the radio's side sends in a while, the meter's left out"""
        self.socket.settimeout(0.3)
        got = []
        ends = time.time() + seconds
        while time.time() < ends:
            try:
                message = self.read()
            except socket.timeout:
                continue
            except ConnectionError:
                break
            if isinstance(message, str):
                got += [line for line in message.split("\n") if not line.startswith("SMETER ")]
        return got

    def close(self):
        self.socket.sendall(bytes([0x88, 0x80, 0, 0, 0, 0]))
        self.socket.close()


def free_port(kind):
    with socket.socket(socket.AF_INET, kind) as spare:
        spare.bind(("127.0.0.1", 0))
        return spare.getsockname()[1]


def whole_packet(sequence, level):
    """RTP of the whole sound, as rtp_voip.c sends the owner's speech: 960
    samples at one steady level"""
    return struct.pack(">BBHII", 0x80, 96, sequence, sequence * 960, 0x766f6970) \
        + struct.pack(">h", level) * 960


@unittest.skipUnless(os.path.exists(DAEMON), "zbitx_remote is not built: make remote")
class Talkie:
    """in place of a wifitalkie: a radio's connection, made by hand, that
    allows voip and text, and takes what it is told"""

    def __init__(self, port, callsign, cookie):
        self.connection = socket.create_connection(("127.0.0.1", port), timeout=5)
        self.file = self.connection.makefile("rw", newline="\n")
        challenge = self.read().split()[1]
        nonce = secrets.token_hex(16)
        key = accounts.stretch(cookie, callsign)
        self.say("AUTH radio %s %s %s" % (callsign, nonce,
                                           remote.proof(key, "radio", callsign, challenge, nonce)))
        assert self.read().startswith("WELCOME"), "not welcomed"
        self.say("radio")
        assert self.read() == "OK"
        self.key = key
        self.passed = []

    def say(self, line):
        self.file.write(line + "\n")
        self.file.flush()

    def read(self):
        return self.file.readline().rstrip("\n")

    def read_until(self, starting, seconds=5):
        """the first line that starts so, of those passed over before or
        of those to come, passing over the rest"""
        for line in self.passed:
            if line.startswith(starting):
                self.passed.remove(line)
                return line
        self.connection.settimeout(seconds)
        while True:
            line = self.read()
            if line == "":
                raise AssertionError("closed before " + starting)
            if line.startswith(starting):
                return line
            self.passed.append(line)

    def close(self):
        self.file.close()
        self.connection.close()


class RemoteTest(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.mkdtemp()
        settings = accounts.Settings()
        settings.database = os.path.join(self.folder, "accounts.db")
        settings.decodes = os.path.join(self.folder, "decodes.db")
        # where the listeners' made-up addresses are said to be
        settings.ip_places = os.path.join(self.folder, "places.bin")
        with open(settings.ip_places, "wb") as out:
            ip_places.build(["203.0.113.0,203.0.113.255,AS,IN,Telangana,Hyderabad,17.385,78.4867"],
                            out)
        settings.registration = "open"
        settings.pow_bits = 0
        self.mail = Mail()

        self.loop = asyncio.new_event_loop()
        self.remote = remote.Remote(settings)
        self.service = self.remote.service
        self.service.mailer = self.mail
        self.remote.say = lambda text: None
        started = threading.Event()

        def run():
            asyncio.set_event_loop(self.loop)
            self.tcp = self.loop.run_until_complete(self.remote.serve("127.0.0.1", 0))
            started.set()
            self.loop.run_forever()

        threading.Thread(target=run, daemon=True).start()
        started.wait(5)
        self.port = self.tcp.sockets[0].getsockname()[1]

        self.radio = RadioProgram()
        self.key_file = os.path.join(self.folder, "remote.key")
        # in place of setup/bluetooth_audio.sh: it notes the word it was run
        # with, and says what the real one says when it plays
        self.bluetooth_script = os.path.join(self.folder, "bluetooth.sh")
        self.bluetooth_run = os.path.join(self.folder, "bluetooth.run")
        self.write_bluetooth_script("PLAYING")
        # in place of setup/sound_card.py, which the gateway always runs: it
        # says the names of its devices, and makes none
        self.sound_card_script = os.path.join(self.folder, "sound_card.sh")
        with open(self.sound_card_script, "w") as file:
            file.write("#!/bin/sh\necho 'STATUS zBitx_receive zBitx_transmit'\n")
        os.chmod(self.sound_card_script, 0o755)
        # in place of the radio program's port for speech to transmit
        self.microphone = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.microphone.bind(("127.0.0.1", 0))
        # a port for programs that set the radio through Hamlib, free now,
        # and one where the radio program would send the owner's VoIP speech
        self.cat_port = free_port(socket.SOCK_STREAM)
        self.voip_port = free_port(socket.SOCK_DGRAM)
        self.daemon = subprocess.Popen(
            [DAEMON, "--server", "127.0.0.1", "--port", str(self.port),
             "--radio-port", str(self.radio.port), "--key", self.key_file,
             "--microphone-port", str(self.microphone.getsockname()[1]),
             "--bluetooth-script", self.bluetooth_script,
             "--sound-card-script", self.sound_card_script,
             "--cat-port", str(self.cat_port), "--voip-port", str(self.voip_port)],
            stdout=subprocess.DEVNULL)
        self.others = []
        self.account = self.make_account("VU2ESE", "farhan@example.org")

    def tearDown(self):
        for daemon, radio, microphone in self.others:
            daemon.kill()
            daemon.wait()
            radio.close()
            microphone.close()
        self.daemon.kill()
        self.daemon.wait()
        self.microphone.close()
        self.radio.close()
        self.loop.call_soon_threadsafe(self.loop.stop)
        shutil.rmtree(self.folder, ignore_errors=True)

    def make_account(self, callsign, email, password=PASSWORD):
        self.service.register(callsign, email, "", "127.0.0.1")
        link = self.mail.sent[-1].split("/password?t=")[1].split()[0]
        self.service.set_password(link, password, password)
        with self.service.store.open() as db:
            return db.execute("select * from accounts where callsign = ?",
                              (callsign,)).fetchone()

    def change_password(self, callsign, password):
        """as the owner does it: a link mailed, and a new password chosen"""
        self.service.forgot(callsign, "127.0.0.1")
        link = self.mail.sent[-1].split("/password?t=")[1].split()[0]
        self.service.set_password(link, password, password)
        with self.service.store.open() as db:
            return db.execute("select * from accounts where callsign = ?",
                              (callsign,)).fetchone()

    def status(self):
        return self.radio.controls["REMOTE_STATUS"]

    def wait_for(self, what, said, seconds=30):
        ends = time.time() + seconds
        while time.time() < ends:
            if what():
                return
            time.sleep(0.05)
        self.fail("%s; the radio's status was %r" % (said, self.status()))

    def write_bluetooth_script(self, says):
        with open(self.bluetooth_script, "w") as file:
            file.write("#!/bin/sh\necho \"$1\" >> %s\necho 'STATUS %s'\n" % (
                self.bluetooth_run, says))
        os.chmod(self.bluetooth_script, 0o755)

    def bluetooth_words(self):
        if not os.path.exists(self.bluetooth_run):
            return []
        return open(self.bluetooth_run).read().split()

    def switch_on(self):
        """REMOTE is turned on, and the radio says the website does not know
        it; its key, RADIO_KEY, is returned as it was shown"""
        self.radio.set("STREAMING", "ON")
        self.radio.set("REMOTE", "ON")
        self.wait_for(lambda: self.status() == NOT_ADDED, "it did not say it was not added")
        return self.radio.controls["RADIO_KEY"]

    def switch_on_and_add(self):
        ok, told = self.service.radio_add(self.account, "home", self.switch_on())
        self.assertTrue(ok, told)
        self.wait_for(lambda: self.status() == "ONLINE vu2ese-home",
                      "the radio did not come on line")
        return self.service.radio_called("vu2ese-home")

    def test_off_until_the_owner_turns_it_on_but_its_key_is_shown(self):
        """the key is made and shown in RADIO_KEY as soon as the gateway is
        up, so the owner can add the radio first; nothing is connected to"""
        self.wait_for(lambda: self.radio.controls.get("RADIO_KEY"), "no key was shown")
        self.assertIn(self.status(), ("", "OFF"))
        self.assertNotIn("-", self.status())

    def test_turned_on_it_makes_a_cookie_and_shows_it(self):
        shown = self.switch_on()
        self.assertRegex(shown, r"^[a-hjkmnp-z]{4}-[a-hjkmnp-z]{4}-[a-hjkmnp-z]{4}$")
        self.assertEqual(os.stat(self.key_file).st_mode & 0o777, 0o600)
        with open(self.key_file) as file:
            self.assertEqual(file.read().strip(), shown.replace("-", ""))

    def test_added_on_the_website_it_comes_on_line_and_hides_the_cookie(self):
        radio = self.switch_on_and_add()
        self.assertNotIn(radio["cookie"][:4], self.status())
        self.assertEqual(self.service.radio_called("vu2ese-home")["online"], 1)

    def test_the_grid_set_on_the_radio_reaches_the_service_and_follows_it(self):
        self.switch_on_and_add()
        grid = lambda: self.service.radio_called("vu2ese-home")["grid"]
        self.wait_for(lambda: grid() == "MK97", "the grid did not arrive")
        self.radio.set("MYGRID", "mk97FK")
        self.wait_for(lambda: grid() == "MK97fk", "the new grid did not arrive")
        self.radio.set("MYGRID", "nowhere")
        time.sleep(1.5)
        self.assertEqual(grid(), "MK97fk")
        self.radio.set("MYGRID", "")
        self.wait_for(lambda: grid() == "", "the grid was not cleared")

    def test_with_no_callsign_it_asks_for_one_and_makes_no_connection(self):
        self.radio.set("MYCALLSIGN", "")
        self.radio.set("STREAMING", "ON")
        self.radio.set("REMOTE", "ON")
        self.wait_for(lambda: self.status() == "SET MYCALLSIGN FIRST", "it did not ask")
        self.radio.set("MYCALLSIGN", "VU2ESE")
        self.wait_for(lambda: self.status() == NOT_ADDED, "it did not say it was not added")

    def test_the_settings_and_the_logbook_are_copied_once_on_line(self):
        radio = self.switch_on_and_add()["id"]
        self.wait_for(lambda: self.service.snapshot(self.account, radio) is not None,
                      "no copy was kept")
        kept = self.service.snapshot(self.account, radio)
        self.assertIn("FREQ 7074000", kept["controls"].splitlines())
        self.assertIn("MYCALLSIGN VU2ESE", kept["controls"].splitlines())
        self.assertEqual(len(kept["log"].splitlines()), 2)
        self.assertIn("VU2XZ", kept["log"])
        self.assertNotIn(self.service.radio_called("vu2ese-home")["cookie"][:8],
                         kept["controls"].replace("-", ""))

    def test_a_client_reaches_its_radio_and_they_talk(self):
        radio = self.switch_on_and_add()
        client = Client(self.port, "VU2ESE-Home")
        self.assertTrue(client.welcome.startswith("WELCOME vu2ese-home "))
        self.assertTrue(client.is_server_proven)
        self.assertEqual(client.read(), "CONNECTED vu2ese-home")
        told = client.read_until("REMOTE_STATUS")
        self.assertIn("FREQ 7074000", told)
        client.say("FREQ 14074000")
        self.wait_for(lambda: self.radio.controls["FREQ"] == "14074000",
                      "what the client set did not reach the radio")
        self.radio.set("MODE", "CW")
        self.assertEqual(client.read(), "MODE CW")
        client.close()

    def test_turned_off_the_radio_goes_off_line_and_a_client_is_cut_off(self):
        radio = self.switch_on_and_add()
        client = Client(self.port, "vu2ese-home")
        self.assertEqual(client.read(), "CONNECTED vu2ese-home")
        self.radio.set("STREAMING", "OFF")
        self.radio.set("REMOTE", "OFF")
        self.wait_for(lambda: self.status() == "OFF", "the daemon did not say OFF")
        self.wait_for(lambda: self.service.radio_called("vu2ese-home")["online"] == 0,
                      "the radio stayed on line")
        client.socket.settimeout(5)
        while client.read():
            pass
        client.close()
        again = Client(self.port, "vu2ese-home")
        self.assertEqual(again.read(), "ERROR connect that radio is not on line")
        again.close()

    def test_turned_on_again_it_is_the_same_radio(self):
        self.switch_on_and_add()
        self.radio.set("STREAMING", "OFF")
        self.radio.set("REMOTE", "OFF")
        self.wait_for(lambda: self.status() == "OFF", "the daemon did not say OFF")
        self.radio.set("STREAMING", "ON")
        self.radio.set("REMOTE", "ON")
        self.wait_for(lambda: self.status() == "ONLINE vu2ese-home",
                      "it did not come back on line")

    def test_the_wrong_password_and_another_radios_are_refused(self):
        radio = self.switch_on_and_add()
        wrong = Client(self.port, "vu2ese-home", radio["cookie"])
        self.assertTrue(wrong.welcome.startswith("ERROR AUTH"), wrong.welcome)
        wrong.close()
        other = self.make_account("VU2XYZ", "xyz@example.org", "their own password")
        self.service.radio_add(other, "home", "abcd-efgh-jkmn")
        stranger = Client(self.port, "vu2ese-home", "their own password")
        self.assertTrue(stranger.welcome.startswith("ERROR AUTH"), stranger.welcome)
        stranger.close()
        nobody = Client(self.port, "vu2ese-attic")
        self.assertTrue(nobody.welcome.startswith("ERROR AUTH"), nobody.welcome)
        nobody.close()

    def test_a_new_account_password_shuts_out_the_old(self):
        self.switch_on_and_add()
        self.change_password("VU2ESE", "a newer long password")
        old = Client(self.port, "vu2ese-home")
        self.assertTrue(old.welcome.startswith("ERROR AUTH"), old.welcome)
        old.close()
        new = Client(self.port, "vu2ese-home", "a newer long password")
        self.assertEqual(new.read(), "CONNECTED vu2ese-home")
        new.close()
        self.assertEqual(self.status(), "ONLINE vu2ese-home")

    def test_an_account_from_before_signs_in_at_the_website_first(self):
        self.switch_on_and_add()
        with self.service.store.open() as db:
            db.execute("update accounts set client_key = ''")
        early = Client(self.port, "vu2ese-home")
        self.assertIn("sign in once at the website", early.welcome)
        early.close()
        secret, _ = self.service.sign_in("VU2ESE", PASSWORD, "127.0.0.1")
        self.assertIsNotNone(secret)
        late = Client(self.port, "vu2ese-home")
        self.assertEqual(late.read(), "CONNECTED vu2ese-home")
        late.close()

    def is_let_go(self, client):
        """whether the service closes a client's connection, what the radio
        had sent it before then read past"""
        client.socket.settimeout(3)
        try:
            while client.read():
                pass
        except socket.timeout:
            return False
        return True

    def test_a_second_client_takes_the_radio_from_the_first(self):
        radio = self.switch_on_and_add()
        first = Client(self.port, "vu2ese-home")
        self.assertEqual(first.read(), "CONNECTED vu2ese-home")
        second = Client(self.port, "vu2ese-home")
        self.assertEqual(second.read(), "CONNECTED vu2ese-home")
        self.assertTrue(self.is_let_go(first), "the first client was not let go")
        self.assertEqual(self.remote.sessions.get(radio["id"]), 1)
        second.close()
        first.close()
        self.wait_for(lambda: self.remote.sessions.get(radio["id"]) == 0,
                      "the second client did not leave")
        third = Client(self.port, "vu2ese-home")
        self.assertEqual(third.read(), "CONNECTED vu2ese-home")
        third.close()

    def listener(self, radio, address="203.0.113.7"):
        port = self.remote.web.sockets[0].getsockname()[1]
        return Browser(port, self.service.settings.base_url, radio, address)

    def hear(self, speaker, browser):
        """sound is played until the browser has one packet of it; the
        packet after that is played, and what the browser then has is
        returned with what was played"""
        browser.socket.settimeout(0.3)
        ends = time.time() + 15
        while time.time() < ends:
            speaker.play()
            try:
                if isinstance(browser.read(), bytes):
                    break
            except socket.timeout:
                pass
        else:
            self.fail("no sound reached the browser")
        browser.socket.settimeout(5)
        time.sleep(0.3)
        browser.socket.setblocking(False)
        try:
            browser.socket.recv(65536)
        except BlockingIOError:
            pass
        browser.waiting = b""
        browser.socket.settimeout(5)
        played = speaker.play()
        return played, browser.read()

    def test_the_radios_sound_reaches_every_browser_listening_and_only_while_one_is(self):
        radio = self.switch_on_and_add()
        speaker = Speaker()
        for _ in range(10):
            speaker.play()
        time.sleep(0.5)
        self.assertEqual(self.remote.heard, 0, "sound was sent with nobody listening")

        first = self.listener(radio["id"])
        self.assertTrue(first.is_accepted, first.status)
        self.assertEqual(first.read(), "online")
        played, heard = self.hear(speaker, first)
        self.assertEqual(heard, played)

        second = self.listener(radio["id"])
        self.assertEqual(second.read(), "online")
        played, heard = self.hear(speaker, second)
        self.assertEqual(heard, played)
        # the first listener has had every packet the second was played;
        # the last it has is the last that was played
        first.socket.settimeout(0.5)
        last = None
        try:
            while True:
                last = first.read()
        except socket.timeout:
            pass
        self.assertEqual(last, played)

        # a packet nobody tagged, to the stream that is open, goes nowhere
        stream = list(self.remote.streams)[0]
        forged = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        before = self.remote.heard
        forged.sendto(stream + struct.pack(">BBHII", 0x80, 0, 60000, 0, 0) + bytes(160)
                      + bytes(8), ("127.0.0.1", self.port))
        time.sleep(0.3)
        self.assertEqual(self.remote.heard, before)

        first.close()
        second.close()
        self.wait_for(lambda: not self.remote.streams, "the stream was not ended")
        time.sleep(0.5)
        before = self.remote.heard
        for _ in range(10):
            speaker.play()
        time.sleep(0.5)
        self.assertEqual(self.remote.heard, before, "sound went on with nobody listening")

    def test_how_many_are_listening_is_told_and_kept_for_the_globe(self):
        radio = self.switch_on_and_add()

        def kept():
            with self.service.store.open() as db:
                return db.execute("select listeners from radios where id = ?",
                                  (radio["id"],)).fetchone()[0]

        def told(browser):
            # the next count it is told, whatever else is said meanwhile
            while True:
                said = browser.read(with_the_count=True)
                if isinstance(said, str) and said.startswith("listening "):
                    return said
        first = self.listener(radio["id"])
        self.assertEqual(told(first), "listening 1")
        self.assertEqual(kept(), 1)
        second = self.listener(radio["id"], address="203.0.113.8")
        self.assertEqual(told(first), "listening 2")
        self.assertEqual(kept(), 2)
        # and roughly where they are: both addresses are in the one square
        with self.service.store.open() as db:
            self.assertEqual(db.execute("select listener_places from radios where id = ?",
                                        (radio["id"],)).fetchone()[0], "MK97:2")
        second.close()
        self.assertEqual(told(first), "listening 1")
        first.close()
        self.wait_for(lambda: kept() == 0, "the count was not put back to nothing")

    def test_bluetooth_is_switched_among_the_connections_with_nothing_else_on(self):
        def said():
            return self.radio.controls.get("BLUETOOTH_STATUS", "")
        self.wait_for(lambda: said() == "OFF", "nothing was said of bluetooth")
        self.radio.set("BLUETOOTH", "ON")
        self.wait_for(lambda: said() == "PLAYING", "it was not said to be playing")
        self.assertEqual(self.bluetooth_words()[0], "start")
        self.assertEqual(self.status(), "OFF", "REMOTE and STREAMING are off")
        self.radio.set("BLUETOOTH", "OFF")
        self.wait_for(lambda: said() == "OFF", "it was not said to be off")
        self.assertEqual(self.bluetooth_words()[-1], "stop")
        # with no earphone there, the script says so, and so does the radio
        self.write_bluetooth_script("NO EARPHONE CONNECTED")
        self.radio.set("BLUETOOTH", "ON")
        self.wait_for(lambda: said() == "NO EARPHONE CONNECTED", "the want of an earphone was not said")

    def test_cat_answers_hamlib_while_its_switch_is_on(self):
        def said():
            return self.radio.controls.get("CAT_STATUS", "")

        def ask(program, line, lines=1):
            program.write(line + "\n")
            program.flush()
            return [program.readline().strip() for _ in range(lines)]
        self.wait_for(lambda: said() == "OFF", "nothing was said of CAT")
        with self.assertRaises(OSError):
            socket.create_connection(("127.0.0.1", self.cat_port), timeout=2)
        self.radio.set("CAT", "ON")
        # where a program is to connect is shown: an address and the port
        self.wait_for(lambda: said().endswith(":%d" % self.cat_port), "the port was not shown")
        self.assertRegex(said(), r"^\d+\.\d+\.\d+\.\d+:\d+$")
        self.assertEqual(self.status(), "OFF", "REMOTE and STREAMING are off")
        connection = socket.create_connection(("127.0.0.1", self.cat_port), timeout=5)
        program = connection.makefile("rw")
        self.assertEqual(ask(program, "f"), ["7074000"])
        self.assertEqual(ask(program, "m", 2), ["USB", "3000"])
        # what the program sets, the radio is set to
        self.assertEqual(ask(program, "F 14074000"), ["RPRT 0"])
        self.wait_for(lambda: self.radio.controls["FREQ"] == "14074000", "the radio was not tuned")
        self.assertEqual(ask(program, "M CW 500"), ["RPRT 0"])
        self.wait_for(lambda: self.radio.controls["MODE"] == "CW", "the mode was not set")
        # and what is changed at the radio, the program is told when it asks
        self.radio.set("FREQ", "7030000")
        self.wait_for(lambda: ask(program, "f") == ["7030000"], "the program was not told the dial")
        # a program that keys the radio and goes has it let go for it
        self.assertEqual(ask(program, "T 1"), ["RPRT 0"])
        self.wait_for(lambda: self.radio.controls.get("TX") == "ON", "the radio was not keyed")
        self.assertEqual(ask(program, "t"), ["1"])
        program.close()
        connection.close()
        self.wait_for(lambda: self.radio.controls.get("TX") == "OFF", "the radio was left keyed")
        # with the switch off there is no port
        connection = socket.create_connection(("127.0.0.1", self.cat_port), timeout=5)
        connection.sendall(b"t\n")
        self.assertEqual(connection.recv(100), b"0\n")
        self.radio.set("CAT", "OFF")
        self.wait_for(lambda: said() == "OFF", "it was not said to be off")
        connection.settimeout(5)
        self.assertEqual(connection.recv(100), b"", "the program was not let go")
        with self.assertRaises(OSError):
            socket.create_connection(("127.0.0.1", self.cat_port), timeout=2)

    def test_the_owners_two_switches_are_what_the_service_allows(self):
        radio = self.switch_on_and_add()
        speaker = Speaker()

        def streaming_kept():
            with self.service.store.open() as db:
                return db.execute("select streaming from radios where id = ?",
                                  (radio["id"],)).fetchone()[0]
        self.wait_for(lambda: self.remote.allowed.get(radio["id"]) == {"remote", "streaming"},
                      "the service was not told what is allowed")
        self.assertEqual(streaming_kept(), 1)
        stranger = self.listener(radio["id"])
        self.assertEqual(stranger.read(), "online")
        self.hear(speaker, stranger)

        # streaming is switched off: the stranger is let go, another is not
        # let in, and the radio stays on line, grey on the globe
        self.radio.set("STREAMING", "OFF")
        self.wait_for(lambda: streaming_kept() == 0, "streaming was not known to be off")
        stranger.socket.settimeout(5)
        said = stranger.read()
        while said != "closed":
            said = stranger.read()
        self.assertEqual(self.listener(radio["id"]).read(), "closed")
        self.assertEqual(self.status(), "ONLINE vu2ese-home")
        self.radio.copy("043015|-12|1797|CQ VU2ESE MK97")
        # its owner, signed in, still hears it, and still works it
        with self.service.store.open() as db:
            cookie = self.service.new_session(db, self.account["id"])
        port = self.remote.web.sockets[0].getsockname()[1]
        owner = Browser(port, self.service.settings.base_url, radio["id"], cookie=cookie)
        self.assertEqual(owner.read(), "online")
        self.hear(speaker, owner)
        page = self.owners_page(self.account, radio["id"])
        self.assertTrue(page.read().startswith("! connected"))
        time.sleep(2.5)
        self.assertEqual(decodes.Decodes(self.service.settings.decodes).recent(radio["id"]), [],
                         "what it copied was kept with streaming off")

        # remote is switched off and streaming on: anyone hears it, nobody
        # works it, and whoever was working it is let go
        self.radio.set("STREAMING", "ON")
        self.radio.set("REMOTE", "OFF")
        self.wait_for(lambda: self.remote.allowed.get(radio["id"]) == {"streaming"},
                      "remote was not known to be off")
        page.socket.settimeout(10)
        with self.assertRaises((ConnectionError, socket.timeout, struct.error)):
            while True:
                page.read()
        self.assertEqual(self.owners_page(self.account, radio["id"]).read(), "! closed")
        client = Client(self.port, "vu2ese-home")
        self.assertIn("switched off", client.read())
        self.assertEqual(self.listener(radio["id"], address="203.0.113.9").read(), "online")
        self.assertEqual(streaming_kept(), 1)

        # both off: nothing is connected to anything
        self.radio.set("STREAMING", "OFF")
        self.wait_for(lambda: self.status() == "OFF", "it stayed on line with both off")

    def test_a_password_changed_lets_go_of_whoever_is_in(self):
        remote.REVOKED_LOOK_S = 1
        radio = self.switch_on_and_add()
        page = self.owners_page(self.account, radio["id"])
        self.assertTrue(page.read().startswith("! connected"))
        # the owner's password is set anew, which signs every browser out
        with self.service.store.open() as db:
            db.execute("delete from sessions where account = ?", (self.account["id"],))
        page.socket.settimeout(10)
        with self.assertRaises((ConnectionError, socket.timeout, struct.error)):
            while True:
                page.read()
        # a client that is in is let go when the owner's password is changed
        client = Client(self.port, "vu2ese-home")
        self.assertEqual(client.read(), "CONNECTED vu2ese-home")
        self.change_password("VU2ESE", "a newer long password")
        client.socket.settimeout(10)
        with self.assertRaises((ConnectionError, socket.timeout, OSError)):
            while True:
                if client.file.readline() == "":
                    raise ConnectionError("closed")

    def test_what_a_radio_copies_in_ft8_is_kept_once_each(self):
        # copied before the radio was on line: it is not sent
        self.radio.copy("042945|-07|1210|CQ W1AW FN31")
        radio = self.switch_on_and_add()
        self.radio.set("FREQ", "14074000")
        time.sleep(0.5)
        self.radio.copy("043015|-12|1797|CQ VU2ESE MK97")
        self.radio.copy("043015|TX|1500|W1AW VU2ESE MK97")
        self.radio.copy("not a message at all")
        self.radio.copy("043015|-12|1797|CQ VU2ESE MK97")

        def kept():
            return decodes.Decodes(self.service.settings.decodes).recent(radio["id"])
        self.wait_for(lambda: len(kept()) >= 2, "what the radio copied was not kept")
        time.sleep(2.5)
        rows = kept()
        self.assertEqual([row["text"] for row in rows], ["CQ VU2ESE MK97", "W1AW VU2ESE MK97"],
                         "each once, and not the one from before it was on line")
        self.assertEqual((rows[0]["hz"], rows[0]["sent"], rows[0]["strength"], rows[0]["pitch"]),
                         (14074000, "043015", -12, 1797))
        self.assertIsNone(rows[1]["strength"])
        self.assertEqual(self.status(), "ONLINE vu2ese-home",
                         "what was not a message put the radio off line")

    def test_a_listener_is_told_how_many_packets_did_not_come(self):
        radio = self.switch_on_and_add()
        speaker = Speaker()
        listener = self.listener(radio["id"])
        self.assertEqual(listener.read(), "online")
        self.hear(speaker, listener)
        listener.socket.settimeout(0.5)
        try:
            while True:
                listener.read()
        except socket.timeout:
            pass
        listener.socket.settimeout(5)
        speaker.sequence += 2  # two packets that the network kept
        sound = speaker.play()
        self.assertEqual(listener.read(), "lost 2")
        self.assertEqual(listener.read(), sound)
        sound = speaker.play()
        self.assertEqual(listener.read(), sound, "told of a loss when there was none")
        listener.close()

    def owners_page(self, account, radio):
        with self.service.store.open() as db:
            cookie = self.service.new_session(db, account["id"])
        port = self.remote.web.sockets[0].getsockname()[1]
        return Browser(port, self.service.settings.base_url, radio, path="/work", cookie=cookie)

    def test_the_owners_browser_works_the_radio_and_leaving_stops_it_sending(self):
        radio = self.switch_on_and_add()
        page = self.owners_page(self.account, radio["id"])
        self.assertTrue(page.is_accepted, page.status)
        told = page.lines()
        self.assertEqual(told[0], "! connected vu2ese-home")
        self.assertIn("FREQ 7074000", told)
        page.say("FREQ 14074000")
        self.wait_for(lambda: self.radio.controls["FREQ"] == "14074000",
                      "what the page set did not reach the radio")
        self.radio.set("MODE", "CW")
        self.assertIn("MODE CW", page.lines())
        page.say(".")
        time.sleep(0.5)
        self.assertNotIn(".", self.radio.controls)

        page.say("TX ON")
        self.wait_for(lambda: self.radio.controls.get("TX") == "ON", "TX ON did not arrive")
        page.close()
        self.wait_for(lambda: self.radio.controls.get("TX") == "OFF",
                      "the radio was left transmitting when the page went")

    def test_the_newest_browser_or_window_takes_the_radio(self):
        radio = self.switch_on_and_add()
        home = self.owners_page(self.account, radio["id"])
        self.assertEqual(home.lines(1)[0], "! connected vu2ese-home")
        home.say("TX ON")
        self.wait_for(lambda: self.radio.controls.get("TX") == "ON", "TX ON did not arrive")

        # the phone, later, takes it from the laptop left on at home, which
        # is told and stops sending
        phone = self.owners_page(self.account, radio["id"])
        self.assertEqual(phone.lines(1)[0], "! connected vu2ese-home")
        self.assertIn("! taken", home.lines())
        self.assertEqual(self.radio.controls.get("TX"), "OFF",
                         "the radio was left transmitting when the laptop was let go")
        phone.say("FREQ 14074000")
        self.wait_for(lambda: self.radio.controls["FREQ"] == "14074000",
                      "what the phone set did not reach the radio")

        # the window takes it from the phone, one at a time all the same
        window = Client(self.port, "vu2ese-home")
        self.assertEqual(window.read(), "CONNECTED vu2ese-home")
        self.assertIn("! taken", phone.lines())
        self.assertEqual(self.remote.sessions.get(radio["id"]), 1)

        # and a browser from the window
        again = self.owners_page(self.account, radio["id"])
        self.assertEqual(again.lines(1)[0], "! connected vu2ese-home")
        self.assertTrue(self.is_let_go(window), "the window was not let go")
        again.close()
        window.close()
        phone.close()
        home.close()
        self.wait_for(lambda: self.remote.sessions.get(radio["id"]) == 0,
                      "the radio was left with a session open")

    def test_what_the_owner_says_reaches_the_radio_to_be_transmitted(self):
        radio = self.switch_on_and_add()
        page = self.owners_page(self.account, radio["id"])
        self.assertTrue(page.is_accepted, page.status)
        self.microphone.settimeout(0.5)

        # with nobody listening there is no way back to the radio, and
        # what is said goes nowhere
        page.speak(bytes([0x55]) * 160)
        with self.assertRaises(socket.timeout):
            self.microphone.recv(2000)

        # the page listens, as it always does, and the sound begins to come
        speaker = Speaker()
        listener = self.listener(radio["id"])
        self.assertEqual(listener.read(), "online")
        self.hear(speaker, listener)

        said = [bytes([number]) * 160 for number in (0x11, 0x22, 0x33)]
        for sound in said:
            page.speak(sound)
        self.microphone.settimeout(5)
        got = [self.microphone.recv(4000) for _ in said]
        for packet, sound in zip(got, said):
            # under a label of what it is and whose, the whole sound: RTP of
            # 960 16-bit samples, the level the page sent once the filter
            # has taken it up
            self.assertEqual(len(packet), 11 + 12 + 1920)
            self.assertEqual(packet[0], 1, "not labelled as speech to transmit")
            self.assertEqual(packet[1:11].rstrip(b"\0"), b"VU2ESE")
            self.assertEqual(packet[11:13], bytes([0x80, 96]), "not RTP of the whole sound")
            level = linear_of(sound[0])
            for sample in struct.unpack(">480h", packet[-960:]):
                self.assertLess(abs(sample - level), 3)
        numbers = [struct.unpack(">H", packet[13:15])[0] for packet in got]
        self.assertEqual([(number - numbers[0]) % 65536 for number in numbers], [0, 1, 2])

        # what is not twenty milliseconds of mu-law is not sent on
        page.speak(bytes(159))
        page.speak(bytes(400))
        # a packet of the radio's own sound, sent back at the daemon as
        # speech, has the sound's tag and not the speech's, and is dropped;
        # so is a true packet of speech sent a second time
        stream_id = list(self.remote.streams)[0]
        stream = self.remote.streams[stream_id]
        body = stream_id + struct.pack(">BBHII", 0x80, 0, (numbers[2] + 1) % 65536, 0, 0) \
            + bytes([0x66]) * 160
        wrong = hmac.new(stream.key, body, hashlib.sha256).digest()[:8]
        self.loop.call_soon_threadsafe(
            self.remote.sound_port.sendto, body + wrong, stream.address)
        again = stream_id + struct.pack(">BBHII", 0x80, 0, numbers[1], 320,
                                        remote.SPEECH_SOURCE) + said[1]
        self.loop.call_soon_threadsafe(
            self.remote.sound_port.sendto,
            again + hmac.new(stream.speech_key, again, hashlib.sha256).digest()[:8],
            stream.address)
        self.microphone.settimeout(0.7)
        with self.assertRaises(socket.timeout):
            self.microphone.recv(2000)

        # and the page is still working the radio
        page.say("AUDIO 31")
        self.wait_for(lambda: self.radio.controls.get("AUDIO") == "31",
                      "a line after the speech did not reach the radio")
        page.close()
        listener.close()

    def test_only_the_owner_signed_in_works_a_radio_from_a_browser(self):
        radio = self.switch_on_and_add()
        other = self.make_account("VU2XYZ", "xyz@example.org")
        self.assertIn("403", self.owners_page(other, radio["id"]).status)
        port = self.remote.web.sockets[0].getsockname()[1]
        nobody = Browser(port, self.service.settings.base_url, radio["id"], path="/work")
        self.assertIn("403", nobody.status)
        with self.service.store.open() as db:
            cookie = self.service.new_session(db, self.account["id"])
        elsewhere = Browser(port, "https://elsewhere.example", radio["id"], path="/work",
                            cookie=cookie)
        self.assertIn("403", elsewhere.status)
        self.assertEqual(self.remote.sessions.get(radio["id"], 0), 0)

    def words_heard(self, browser, seconds=4):
        """the words, not the sound, that a browser is sent in a while"""
        browser.socket.settimeout(0.3)
        said = []
        ends = time.time() + seconds
        while time.time() < ends:
            try:
                message = browser.read()
            except socket.timeout:
                continue
            if isinstance(message, str):
                said.append(message)
        return said

    def test_a_listener_is_told_where_the_radio_is_tuned_and_when_it_moves(self):
        radio = self.switch_on_and_add()
        first = self.listener(radio["id"])
        self.assertEqual(self.words_heard(first), ["online", "tuned 7074000 USB"])
        self.radio.set("FREQ", "14074000")
        self.radio.set("MODE", "CW")
        self.assertEqual(self.words_heard(first)[-1], "tuned 14074000 CW")
        second = self.listener(radio["id"])
        self.assertEqual(self.words_heard(second, 1), ["online", "tuned 14074000 CW"])
        first.close()
        second.close()

    def test_anyone_may_listen_from_the_websites_own_page_and_not_too_many(self):
        radio = self.switch_on_and_add()
        port = self.remote.web.sockets[0].getsockname()[1]
        elsewhere = Browser(port, "https://elsewhere.example", radio["id"])
        self.assertIn("403", elsewhere.status)
        no_such = self.listener(radio["id"] + 50)
        self.assertIn("403", no_such.status)
        self.assertFalse(self.remote.streams)

        six = [self.listener(radio["id"]) for _ in range(6)]
        for one in six:
            self.assertEqual(one.read(), "online")
        seventh = self.listener(radio["id"])
        self.assertEqual(seventh.read(), "full")
        from_another_house = self.listener(radio["id"], "198.51.100.9")
        self.assertEqual(from_another_house.read(), "online")
        for one in six + [from_another_house]:
            one.close()
        self.wait_for(lambda: not self.remote.streams, "the stream was not ended")

    def test_a_suspended_owners_radio_is_not_listened_to(self):
        radio = self.switch_on_and_add()
        with self.service.store.open() as db:
            db.execute("update accounts set status = 'suspended'")
        self.assertIn("403", self.listener(radio["id"]).status)

    def test_a_radio_removed_on_the_website_shows_its_cookie_again(self):
        radio = self.switch_on_and_add()
        self.service.radio_remove(self.account, radio["id"])
        self.radio.set("STREAMING", "OFF")
        self.radio.set("REMOTE", "OFF")
        self.wait_for(lambda: self.status() == "OFF", "the daemon did not say OFF")
        self.radio.set("STREAMING", "ON")
        self.radio.set("REMOTE", "ON")
        self.wait_for(lambda: self.status() == NOT_ADDED, "it did not say it was not added")
        self.assertEqual(self.radio.controls["RADIO_KEY"], accounts.show_secret(radio["cookie"]))

    # VoIP: the repeater, through two radios' gateways

    def another_radio(self, callsign, email):
        """a second radio, its own account, stand-in and gateway, with only
        VOIP online, added on the website; returns its stand-in and the
        socket its speech to be heard comes to"""
        account = self.make_account(callsign, email)
        radio = RadioProgram()
        radio.controls["MYCALLSIGN"] = callsign
        microphone = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        microphone.bind(("127.0.0.1", 0))
        daemon = subprocess.Popen(
            [DAEMON, "--server", "127.0.0.1", "--port", str(self.port),
             "--radio-port", str(radio.port),
             "--key", os.path.join(self.folder, callsign + ".key"),
             "--microphone-port", str(microphone.getsockname()[1]),
             "--bluetooth-script", self.bluetooth_script,
             "--sound-card-script", self.sound_card_script,
             "--cat-port", str(free_port(socket.SOCK_STREAM)),
             "--voip-port", str(free_port(socket.SOCK_DGRAM))],
            stdout=subprocess.DEVNULL)
        self.others.append((daemon, radio, microphone))
        radio.set("VOIP", "ONLINE")
        self.wait_for(lambda: radio.controls.get("REMOTE_STATUS", "") == NOT_ADDED,
                      "the second radio did not say it was not added")
        ok, told = self.service.radio_add(account, "home", radio.controls["RADIO_KEY"])
        self.assertTrue(ok, told)
        return radio, microphone

    def test_two_radios_on_voip_hear_each_other_and_the_second_breaks_in(self):
        self.switch_on_and_add()
        self.radio.set("VOIP", "ONLINE")
        self.wait_for(lambda: self.radio.controls.get("VOIP_STATUS") == "7074 KHZ, 1 HERE",
                      "the first radio was not put in its channel")
        other, heard = self.another_radio("VU3XYZ", "xyz@example.org")
        self.wait_for(lambda: other.controls.get("VOIP_STATUS") == "7074 KHZ, 2 HERE"
                      and self.radio.controls.get("VOIP_STATUS") == "7074 KHZ, 2 HERE",
                      "the two radios were not both told of the channel")
        # the owner of the first speaks: the radio program's packets to the
        # gateway, a steady level, twenty milliseconds apart
        speaking = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        heard.settimeout(5)
        got = []
        for number in range(40):
            speaking.sendto(whole_packet(number, 3000), ("127.0.0.1", self.voip_port))
            time.sleep(0.02)
        while len(got) < 30:
            got.append(heard.recv(4000))
        for packet in got:
            # to be heard, not transmitted, and whose: the account's callsign
            self.assertEqual(len(packet), 11 + 12 + 1920)
            self.assertEqual(packet[0], 3, "not labelled as speech to be heard")
            self.assertEqual(packet[1:11].rstrip(b"\0"), b"VU2ESE")
        for sample in struct.unpack(">480h", got[-1][-960:]):
            self.assertLess(abs(sample - 3000), 3000 * 0.06)
        # the second begins to speak while the first speaks: it breaks in,
        # the first is told who has it, and the second's speech reaches it
        self.microphone.settimeout(5)
        other_port = None
        for daemon, radio, microphone in self.others:
            other_port = int(daemon.args[daemon.args.index("--voip-port") + 1])
        for number in range(40, 60):
            speaking.sendto(whole_packet(number, 3000), ("127.0.0.1", self.voip_port))
            speaking.sendto(whole_packet(number, 5000), ("127.0.0.1", other_port))
            time.sleep(0.02)
        self.wait_for(lambda: self.radio.controls.get("VOIP_STATUS") == "BUSY VU3XYZ",
                      "the first was not told the second broke in")
        self.assertTrue(self.microphone.recv(4000), "the second's speech did not reach the first")
        speaking.close()
        # the second tunes away, to another channel
        other.set("FREQ", "7076000")
        self.wait_for(lambda: self.radio.controls.get("VOIP_STATUS") == "7074 KHZ, 1 HERE",
                      "the first was not told the second had gone")
        # VOIP offline: the first leaves the service's channels
        self.radio.set("VOIP", "OFFLINE")
        self.wait_for(lambda: self.radio.controls.get("VOIP_STATUS") == "OFFLINE",
                      "VOIP_STATUS did not say OFFLINE")
        self.wait_for(lambda: len(self.remote.voip.streams) == 1,
                      "the service kept the first radio's stream")

    @unittest.skipUnless(remote.voip.gsm.is_had(), "no libgsm")
    def test_a_talkie_speaking_gsm_is_heard_by_an_sbitx_as_ever(self):
        self.switch_on_and_add()
        self.radio.set("VOIP", "ONLINE")
        self.wait_for(lambda: self.radio.controls.get("VOIP_STATUS") == "7074 KHZ, 1 HERE",
                      "the sBitx was not put in its channel")
        other = self.make_account("VU3XYZ", "xyz@example.org")
        talkie = self.talkie(other, "talkie", "pqrs-tuvw-xyza")
        talkie.say("ALLOWS voip text gsm")
        words = talkie.read_until("VOIP STREAM").split()
        stream, nonce = bytes.fromhex(words[2]), words[3]
        up = remote.voip.key_for("zbitx-voip-up-1", talkie.key, nonce)
        sending = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        sending.sendto(remote.voip.packet(stream, up, remote.voip.KIND_TUNED, "", 7074000, 1),
                       ("127.0.0.1", self.port))
        self.wait_for(lambda: self.radio.controls.get("VOIP_STATUS") == "7074 KHZ, 2 HERE",
                      "the talkie did not come into the room")
        # two seconds of a steady 1 kHz, as GSM, ten frames to a packet
        coder = remote.voip.gsm.Encoder()
        tone = [int(8000 * math.sin(2 * math.pi * 1000 * i / 8000)) for i in range(1600)]
        sound = b"".join(coder.frame(tone[i:i + 160]) for i in range(0, 1600, 160))
        self.microphone.settimeout(5)
        for number in range(2, 12):
            sending.sendto(remote.voip.packet(stream, up, remote.voip.KIND_SPEECH, "", 7074000,
                                              number, sound, remote.voip.CODEC_GSM),
                           ("127.0.0.1", self.port))
            time.sleep(0.2)
        got = [self.microphone.recv(4000) for _ in range(40)]
        for packet in got:
            self.assertEqual(len(packet), 11 + 12 + 1920)
            self.assertEqual(packet[0], 3, "not labelled as speech to be heard")
            self.assertEqual(packet[1:11].rstrip(b"\0"), b"VU3XYZ")
        peak = max(abs(sample) for sample in struct.unpack(">960h", got[-1][-1920:]))
        self.assertTrue(4000 < peak < 12000, "the tone came at %d" % peak)
        sending.close()
        talkie.close()

    def talkie(self, account, suffix, cookie):
        ok, told = self.service.radio_add(account, suffix, cookie)
        self.assertTrue(ok, told)
        stored = self.service.radio_called("%s-%s" % (account["callsign"].lower(), suffix))
        return Talkie(self.port, account["callsign"], stored["cookie"])

    def test_text_goes_a_word_at_a_time_to_a_callsign_or_a_room(self):
        other = self.make_account("VU3XYZ", "xyz@example.org")
        a = self.talkie(self.account, "talkie", "abcd-efgh-jkmn")
        b = self.talkie(other, "talkie", "pqrs-tuvw-xyza")
        before = int(time.time())
        a.say("ALLOWS voip text")
        told = int(a.read_until("TIME").split()[1])
        self.assertTrue(before - 1 <= told <= int(time.time()) + 1, "the time told is not now")
        b.say("ALLOWS voip text")
        b.read_until("TIME")
        # to a callsign: it reaches the one, the sender told one had it
        a.say("TEXT VU3XYZ 12 HELLO")
        self.assertEqual(b.read_until("TEXT"), "TEXT VU2ESE VU3XYZ 12 HELLO")
        self.assertEqual(a.read_until("TEXT"), "TEXT SENT 1")
        # to a callsign not on line: nobody had it
        a.say("TEXT W1AW 12 CQ")
        self.assertEqual(a.read_until("TEXT"), "TEXT SENT 0")
        # to a room: those in it, by their packets, as on VoIP
        streams = {}
        for talkie in (a, b):
            words = talkie.read_until("VOIP STREAM").split()
            streams[talkie] = (bytes.fromhex(words[2]), words[3])
        sending = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        for talkie, callsign in ((a, "VU2ESE"), (b, "VU3XYZ")):
            stream, nonce = streams[talkie]
            up = remote.voip.key_for("zbitx-voip-up-1", talkie.key, nonce)
            sending.sendto(remote.voip.packet(stream, up, remote.voip.KIND_TUNED, callsign,
                                              7074000, 1), ("127.0.0.1", self.port))
        self.wait_for(lambda: len(self.remote.voip.channels.get(7074, ())) == 2,
                      "the two talkies did not come into the room")
        b.say("TEXT 7074 20 73")
        self.assertEqual(a.read_until("TEXT"), "TEXT VU3XYZ 7074 20 73")
        self.assertEqual(b.read_until("TEXT"), "TEXT SENT 1")
        # a room listened to, its frequency in a packet of kind 0: its text
        # is had as well
        for talkie, callsign, hz, listening in ((a, "VU2ESE", 7074000, 7150000),
                                                (b, "VU3XYZ", 7150000, 0)):
            stream, nonce = streams[talkie]
            up = remote.voip.key_for("zbitx-voip-up-1", talkie.key, nonce)
            sound = remote.voip.struct.pack(">I", listening) + bytes(remote.voip.SOUND_BYTES - 4)
            sending.sendto(remote.voip.packet(stream, up, remote.voip.KIND_TUNED, callsign,
                                              hz, 2, sound), ("127.0.0.1", self.port))
        self.wait_for(lambda: len(self.remote.voip.channels.get(7150, ())) == 2,
                      "the talkie listening did not come into the room")
        b.say("TEXT 7150 20 QRZ")
        self.assertEqual(a.read_until("TEXT"), "TEXT VU3XYZ 7150 20 QRZ")
        self.assertEqual(b.read_until("TEXT"), "TEXT SENT 1")
        # what is not a word, and too many words, are refused
        a.say("TEXT VU3XYZ 99 HELLO")
        self.assertTrue(a.read_until("ERROR TEXT").startswith("ERROR TEXT expected"))
        for _ in range(remote.TEXT_BURST + 5):
            a.say("TEXT W1AW 12 CQ")
        self.assertEqual(a.read_until("ERROR TEXT"), "ERROR TEXT too fast")
        sending.close()
        a.close()
        b.close()
        self.wait_for(lambda: not self.remote.lines, "the talkies were not let go")

    def test_a_new_cookie_made_at_the_radio_and_typed_on_the_website(self):
        before = self.switch_on_and_add()
        self.radio.set("NEW_COOKIE", "MAKING")
        self.wait_for(lambda: self.radio.controls.get("RADIO_KEY")
                      != accounts.show_secret(before["cookie"])
                      and self.radio.controls.get("NEW_COOKIE") == "-",
                      "no new key was shown")
        shown = self.radio.controls["RADIO_KEY"]
        self.assertNotEqual(shown, accounts.show_secret(before["cookie"]))
        with open(self.key_file) as file:
            self.assertEqual(accounts.show_secret(file.read().strip()), shown)
        ok, told = self.service.radio_new_cookie(self.account, before["id"], shown)
        self.assertTrue(ok, told)
        self.wait_for(lambda: self.status() == "ONLINE vu2ese-home",
                      "the radio did not come back on line with its new cookie")
        after = self.service.radio_called("vu2ese-home")
        self.assertEqual(after["client_key"], before["client_key"])


class Guest:
    """in place of a wBitx with no account: signs in as a guest, by its
    device id, giving its key when asked, and the callsign it claims"""

    def __init__(self, port, cookie, claim="-", given_key=None, proof_key=None):
        self.key = accounts.guest_key(accounts.tidy_secret(cookie))
        self.device = accounts.device_of(self.key)
        self.connection = socket.create_connection(("127.0.0.1", port), timeout=5)
        self.file = self.connection.makefile("rw", newline="\n")
        challenge = self.read().split()[1]
        nonce = secrets.token_hex(16)
        self.say("AUTH guest %s %s %s %s" % (self.device, claim, nonce, remote.proof(
            proof_key or self.key, "guest", self.device, challenge, nonce)))
        self.welcome = self.read()
        self.is_asked = self.welcome == "KEY?"
        if self.is_asked:
            self.say("KEY %s" % (given_key or self.key))
            self.welcome = self.read()
        words = self.welcome.split()
        self.name = words[1] if words[:1] == ["WELCOME"] else None
        if self.name is not None:
            assert hmac.compare_digest(words[2], remote.proof(
                self.key, "server", self.device, challenge, nonce)), "the service's proof"
            self.say("radio")
            assert self.read() == "OK"
        self.passed = []

    say = Talkie.say
    read = Talkie.read
    read_until = Talkie.read_until
    close = Talkie.close


class GuestTest(unittest.TestCase):
    """a wBitx as a guest of the service, with no radio's daemon"""

    def setUp(self):
        self.folder = tempfile.mkdtemp()
        settings = accounts.Settings()
        settings.database = os.path.join(self.folder, "accounts.db")
        settings.decodes = os.path.join(self.folder, "decodes.db")
        settings.registration = "open"
        settings.pow_bits = 0
        # where the talkies on this computer are said to be, by town
        settings.ip_places = os.path.join(self.folder, "places.bin")
        with open(settings.ip_places, "wb") as out, \
                open(ip_places.towns_path(settings.ip_places), "wb") as towns:
            ip_places.build(["127.0.0.0,127.255.255.255,AS,IN,Telangana,Hyderabad,17.385,78.4867"],
                            out, towns)
        self.mail = Mail()
        self.loop = asyncio.new_event_loop()
        self.remote = remote.Remote(settings)
        self.service = self.remote.service
        self.service.mailer = self.mail
        self.remote.say = lambda text: None
        started = threading.Event()

        def run():
            asyncio.set_event_loop(self.loop)
            self.tcp = self.loop.run_until_complete(self.remote.serve("127.0.0.1", 0))
            started.set()
            self.loop.run_forever()

        threading.Thread(target=run, daemon=True).start()
        started.wait(5)
        self.port = self.tcp.sockets[0].getsockname()[1]
        self.guests = []
        self.udp = []
        self.streams = {}

    def tearDown(self):
        for guest in self.guests:
            guest.close()
        for udp in self.udp:
            udp.close()

        async def stop():
            self.tcp.close()
            for task in asyncio.all_tasks():
                if task is not asyncio.current_task():
                    task.cancel()

        asyncio.run_coroutine_threadsafe(stop(), self.loop).result(5)
        time.sleep(0.1)
        self.loop.call_soon_threadsafe(self.loop.stop)
        remote.REVOKED_LOOK_S = 20
        shutil.rmtree(self.folder, ignore_errors=True)

    def guest(self, cookie, claim="-", **more):
        guest = Guest(self.port, cookie, claim, **more)
        self.guests.append(guest)
        return guest

    def make_account(self, callsign, email):
        self.service.register(callsign, email, "", "127.0.0.1")
        link = self.mail.sent[-1].split("/password?t=")[1].split()[0]
        self.service.set_password(link, PASSWORD, PASSWORD)
        with self.service.store.open() as db:
            return db.execute("select * from accounts where callsign = ?",
                              (callsign,)).fetchone()

    def wait_for(self, what, said, seconds=5):
        ends = time.time() + seconds
        while time.time() < ends:
            if what():
                return
            time.sleep(0.05)
        self.fail(said)

    def test_a_new_guest_is_asked_for_its_key_once_and_is_anon(self):
        first = self.guest("abcd-efgh-jkmn")
        self.assertTrue(first.is_asked)
        self.assertEqual(first.name, "ANON-" + first.device[:4].upper())
        kept = self.service.guest(first.device)
        self.assertEqual(kept["key"], first.key)
        first.close()
        again = self.guest("abcd-efgh-jkmn")
        self.assertFalse(again.is_asked)
        self.assertEqual(again.name, first.name)
        again.say("PING")
        self.assertEqual(again.read(), "PONG")
        self.assertIn(-kept["id"], self.remote.lines)

    def test_a_key_not_the_devices_and_a_wrong_proof_are_wrong_tries(self):
        wrong = accounts.guest_key("pqrstuvwxyza")
        guest = self.guest("abcd-efgh-jkmn", given_key=wrong, proof_key=wrong)
        self.assertTrue(guest.is_asked)
        self.assertTrue(guest.welcome.startswith("ERROR AUTH"), guest.welcome)
        self.assertIsNone(self.service.guest(guest.device))
        # known now, its proof made with another key is refused
        self.guest("abcd-efgh-jkmn").close()
        guest = self.guest("abcd-efgh-jkmn", proof_key=wrong)
        self.assertFalse(guest.is_asked)
        self.assertEqual(guest.welcome, "ERROR AUTH wrong proof for that device")
        self.assertEqual(len(self.remote.wrong["127.0.0.1"]), 2)
        # nor is a device that is not one
        connection = socket.create_connection(("127.0.0.1", self.port), timeout=5)
        file = connection.makefile("rw", newline="\n")
        file.readline()
        file.write("AUTH guest 7F3A VU2ESE %s %s\n" % ("0" * 32, "0" * 64))
        file.flush()
        self.assertTrue(file.readline().startswith("ERROR AUTH expected"))
        connection.close()

    def test_a_claim_is_taken_unless_it_is_an_accounts_or_another_wbitxs(self):
        first = self.guest("abcd-efgh-jkmn", "vu2ese")
        self.assertEqual(first.name, "VU2ESE?")
        # another wBitx claiming it, while the first is on line and after
        self.assertTrue(self.guest("pqrs-tuvw-xyza", "VU2ESE").name.startswith("ANON-"))
        first.close()
        self.assertTrue(self.guest("bcde-fghj-kmnp", "VU2ESE").name.startswith("ANON-"))
        # an account's; and a word that is no wBitx's callsign
        self.make_account("VU3XYZ", "xyz@example.org")
        self.assertTrue(self.guest("cdef-ghjk-mnpq", "VU3XYZ").name.startswith("ANON-"))
        self.assertTrue(self.guest("defg-hjkm-npqr", "VU2ESE77").name.startswith("ANON-"))
        # any word of four to six with a letter
        self.assertEqual(self.guest("efgh-jkmn-pqrs", "ravi").name, "RAVI?")

    def test_a_barred_guest_is_refused_and_let_go(self):
        remote.REVOKED_LOOK_S = 0.2
        guest = self.guest("abcd-efgh-jkmn")
        with self.service.store.open() as db:
            db.execute("update guests set banned = 1")
        self.wait_for(lambda: guest.read() == "", "the barred guest was not let go")
        self.assertEqual(self.guest("abcd-efgh-jkmn").welcome,
                         "ERROR AUTH this wBitx is barred from the service")

    def test_ten_guests_an_address(self):
        letters = accounts.SECRET_LETTERS
        for number in range(remote.GUESTS_AN_ADDRESS):
            self.assertIsNotNone(self.guest(letters[number] * 12).name)
        self.assertEqual(self.guest("z" * 12).welcome,
                         "ERROR AUTH too many wBitx guests on line from here")
        # one of them coming again is let in, in place of itself
        self.assertIsNotNone(self.guest(letters[0] * 12).name)

    def register(self, cookie, callsign):
        ok, told = self.service.wbitx_register(cookie, "farhan@example.org", callsign,
                                               "127.0.0.1")
        self.assertTrue(ok, told)
        link = self.mail.sent[-1].split("/password?t=")[1].split()[0]
        self.assertIsNotNone(self.service.set_password(link, PASSWORD, PASSWORD)[0])

    def test_a_guest_registered_is_told_and_let_go(self):
        remote.REVOKED_LOOK_S = 0.2
        guest = self.guest("abcd-efgh-jkmn", "VU2ESE")
        self.register("abcd-efgh-jkmn", "")
        self.assertEqual(guest.read_until("REGISTERED"), "REGISTERED VU2ESE")
        self.assertEqual(guest.read(), "")
        # coming again as a guest, it is told at once
        again = self.guest("abcd-efgh-jkmn", "VU2ESE")
        self.assertEqual(again.read_until("REGISTERED", 1), "REGISTERED VU2ESE")
        # and signs in as a radio
        talkie = Talkie(self.port, "VU2ESE", "abcdefghjkmn")
        talkie.close()

    def test_a_guests_claim_registered_by_another_lets_it_go(self):
        remote.REVOKED_LOOK_S = 0.2
        guest = self.guest("abcd-efgh-jkmn", "VU2ESE")
        with self.service.store.open() as db:
            db.execute("update guests set callsign = ''")
        self.make_account("VU2ESE", "other@example.org")
        self.wait_for(lambda: guest.read() == "", "the guest kept a callsign now an account's")
        self.assertTrue(self.guest("abcd-efgh-jkmn", "VU2ESE").name.startswith("ANON-"))

    def test_a_guest_is_a_radio_on_the_line_by_its_names(self):
        account = self.make_account("VU3XYZ", "xyz@example.org")
        ok, told = self.service.radio_add(account, "talkie", "pqrs-tuvw-xyza")
        self.assertTrue(ok, told)
        radio = Talkie(self.port, "VU3XYZ", "pqrstuvwxyza")
        self.guests.append(radio)
        named = self.guest("abcd-efgh-jkmn", "vu2ese")
        anon = self.guest("bcde-fghj-kmnp")
        number = -self.service.guest(named.device)["id"]
        for each in (radio, named, anon):
            each.say("ALLOWS remote streaming voip text gsm")
            each.read_until("TIME")
        # nothing of a guest is streamed, nor its grid kept
        self.assertNotIn("streaming", self.remote.allowed[number])
        named.say("GRID MK97fk")
        named.say("DECODE 14074000 043015|-12|1797|CQ VU2ESE MK97")
        # text: sent by its name, to it by its callsign; ANON by its name
        radio.say("TEXT VU2ESE 12 HELLO")
        self.assertEqual(named.read_until("TEXT"), "TEXT VU3XYZ VU2ESE 12 HELLO")
        self.assertEqual(radio.read_until("TEXT"), "TEXT SENT 1")
        named.say("TEXT VU3XYZ 12 73")
        self.assertEqual(radio.read_until("TEXT"), "TEXT VU2ESE? VU3XYZ 12 73")
        anon.say("TEXT VU3XYZ 12 QRZ")
        self.assertEqual(radio.read_until("TEXT"), "TEXT %s VU3XYZ 12 QRZ" % anon.name)
        # VoIP, its keys made with its guest key: its speech is named
        streams = {}
        for each, key in ((radio, radio.key), (named, named.key)):
            words = each.read_until("VOIP STREAM").split()
            udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            udp.bind(("127.0.0.1", 0))
            udp.settimeout(2)
            streams[each] = (udp, bytes.fromhex(words[2]),
                             remote.voip.key_for("zbitx-voip-up-1", key, words[3]))
        for at, each in enumerate((radio, named, named)):
            udp, stream, up = streams[each]
            kind = remote.voip.KIND_SPEECH if at == 2 else remote.voip.KIND_TUNED
            udp.sendto(remote.voip.packet(stream, up, kind, "", 7074000, at + 1),
                       ("127.0.0.1", self.port))
            time.sleep(0.1)
        heard = streams[radio][0].recv(1024)
        self.assertEqual(heard[10:18], b"VU2ESE?\0")
        for udp, _, _ in streams.values():
            udp.close()
        # and when it goes, it is remembered as seen
        with self.service.store.open() as db:
            db.execute("update guests set seen = 0")
        named.close()
        self.wait_for(lambda: number not in self.remote.lines, "the guest was not let go")
        self.wait_for(lambda: self.service.guest(named.device)["seen"] > 0,
                      "the guest was not seen as it went")

    # seen, and who is there

    def radio_of(self, callsign, cookie):
        """an account's talkie, signed in as a radio"""
        account = self.make_account(callsign, callsign.lower() + "@example.org")
        ok, told = self.service.radio_add(account, "talkie", cookie)
        self.assertTrue(ok, told)
        talkie = Talkie(self.port, callsign, accounts.tidy_secret(cookie))
        self.guests.append(talkie)
        return talkie

    def allows(self, talkie, words):
        """what it allows, and a PING after it: once PONG is back, the
        service has done all ALLOWS does"""
        talkie.say("ALLOWS " + words)
        talkie.say("PING")
        talkie.read_until("PONG")

    def into_room(self, talkie, hz=27185000, listening=0):
        """into a room by VoIP's packet of kind 0, as the talkie does, and
        listening to another if it is given"""
        if talkie not in self.streams:
            words = talkie.read_until("VOIP STREAM").split()
            udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            self.udp.append(udp)
            self.streams[talkie] = [udp, bytes.fromhex(words[2]), remote.voip.key_for(
                "zbitx-voip-up-1", talkie.key, words[3]), 0]
        kept = self.streams[talkie]
        kept[3] += 1
        sound = struct.pack(">I", listening) + bytes(remote.voip.SOUND_BYTES - 4)
        kept[0].sendto(remote.voip.packet(kept[1], kept[2], remote.voip.KIND_TUNED, "", hz,
                                          kept[3], sound), ("127.0.0.1", self.port))

    def presents(self, talkie, seconds):
        """the PRESENT lines a talkie is sent in a while: after it, a PING,
        and what came before its PONG"""
        time.sleep(seconds)
        talkie.say("PING")
        got = [line for line in talkie.passed if line.startswith("PRESENT")]
        talkie.passed = [line for line in talkie.passed if not line.startswith("PRESENT")]
        while True:
            line = talkie.read()
            if line == "PONG" or line == "":
                return got
            if line.startswith("PRESENT"):
                got.append(line)
            else:
                talkie.passed.append(line)

    def test_visible_is_what_the_last_allows_said(self):
        guest = self.guest("abcd-efgh-jkmn", "VU2ESE")
        number = -self.service.guest(guest.device)["id"]
        old = self.radio_of("VU3XYZ", "pqrs-tuvw-xyza")
        self.allows(old, "voip text")
        # one of protocol 1 never says, and is seen, but is no wBitx of now
        # for the globe
        self.assertEqual(len(self.remote.visible), 2)
        self.allows(guest, "voip text visible proto=2")
        self.assertIn(number, self.remote.visible)
        self.assertEqual(self.service.globe_places()["total"], 1)
        self.allows(guest, "voip text proto=2")
        self.assertNotIn(number, self.remote.visible)
        self.assertEqual(self.service.globe_places(), {"total": 0, "places": []})
        self.allows(guest, "voip text visible proto=2")
        self.assertEqual(self.service.globe_places()["total"], 1)
        guest.close()
        self.wait_for(lambda: self.service.globe_places()["total"] == 0,
                      "a guest gone was left on the globe")
        self.assertNotIn(number, self.remote.visible)

    def test_present_is_sent_for_each_room_as_it_changes(self):
        named = self.guest("abcd-efgh-jkmn", "VU2ESE")
        anon = self.guest("bcde-fghj-kmnp")
        hidden = self.guest("cdef-ghjk-mnpq", "RAVI")
        radio = self.radio_of("VU3XYZ", "pqrs-tuvw-xyza")
        self.allows(named, "voip text visible proto=2")
        self.into_room(named)
        # coming into the room, it is told who is there: itself
        self.assertEqual(self.presents(named, 0.5), ["PRESENT 27185 VU2ESE?"])
        for each, words in ((anon, "voip text visible proto=2"), (hidden, "voip text proto=2"),
                            (radio, "voip text visible")):
            self.allows(each, words)
            self.into_room(each)
        self.wait_for(lambda: len(self.remote.voip.channels.get(27185, ())) == 4,
                      "the four did not come into the room")
        # three coming within the second are told once, after it, as it is then
        whole = "PRESENT 27185 %s VU2ESE? VU3XYZ +1" % anon.name
        got = self.presents(named, remote.PRESENT_EVERY_S + 0.5)
        self.assertEqual(got[-1], whole)
        self.assertLessEqual(len(got), 2)
        self.assertEqual(self.presents(anon, 1.5)[-1], whole)
        # one turning visible is a change; a radio of protocol 1 is told nothing
        self.allows(hidden, "voip text visible proto=2")
        self.assertEqual(self.presents(named, remote.PRESENT_EVERY_S + 0.5)[-1],
                         "PRESENT 27185 %s RAVI? VU2ESE? VU3XYZ" % anon.name)
        self.assertEqual(self.presents(radio, 0.3), [])
        self.assertFalse([line for line in radio.passed if line.startswith("PRESENT")])
        # one listening to another room is told of both
        self.into_room(anon, 7074000, 27185000)
        latest = {line.split()[1]: line
                  for line in self.presents(anon, remote.PRESENT_EVERY_S + 0.5)}
        self.assertEqual(latest, {
            "7074": "PRESENT 7074 %s" % anon.name,
            "27185": "PRESENT 27185 %s RAVI? VU2ESE? VU3XYZ" % anon.name})
        # one that leaves a room is told no more of it
        self.into_room(named, 14200000)
        self.presents(named, remote.PRESENT_EVERY_S + 0.5)
        hidden.close()
        got = self.presents(named, remote.PRESENT_EVERY_S + 0.5)
        self.assertFalse([line for line in got if line.startswith("PRESENT 27185")], got)
        # and asked, it is told
        named.say("PRESENT 27185")
        self.assertEqual(self.presents(named, remote.PRESENT_EVERY_S + 0.5)[-1:],
                         ["PRESENT 27185 %s VU3XYZ" % anon.name])
        named.say("PRESENT 0")
        self.assertEqual(named.read_until("ERROR PRESENT"),
                         "ERROR PRESENT expected: PRESENT <kHz>")

    def test_watched_callsigns_are_told_on_line_and_off(self):
        watcher = self.guest("abcd-efgh-jkmn")
        self.allows(watcher, "voip text proto=2")
        watcher.say("WATCH vu2ese? VU3XYZ VU2ESE")
        self.assertEqual(watcher.read_until("ONLINE"), "ONLINE VU2ESE 0")
        self.assertEqual(watcher.read_until("ONLINE"), "ONLINE VU3XYZ 0")
        # a guest of that callsign is seen as it comes, protocol 1 saying
        # nothing; then as its ALLOWS says
        watched = self.guest("bcde-fghj-kmnp", "VU2ESE")
        self.assertEqual(watcher.read_until("ONLINE"), "ONLINE VU2ESE 1")
        self.allows(watched, "voip text proto=2")
        self.assertEqual(watcher.read_until("ONLINE"), "ONLINE VU2ESE 0")
        self.allows(watched, "voip text visible proto=2")
        self.assertEqual(watcher.read_until("ONLINE"), "ONLINE VU2ESE 1")
        watched.close()
        self.assertEqual(watcher.read_until("ONLINE"), "ONLINE VU2ESE 0")
        # an account's radio, visible, as it comes
        radio = self.radio_of("VU3XYZ", "pqrs-tuvw-xyza")
        self.allows(radio, "voip text visible")
        self.assertEqual(watcher.read_until("ONLINE"), "ONLINE VU3XYZ 1")
        # asked again, the answer is now; WATCH alone watches none
        watcher.say("WATCH VU3XYZ")
        self.assertEqual(watcher.read_until("ONLINE"), "ONLINE VU3XYZ 1")
        watcher.say("WATCH")
        radio.close()
        self.wait_for(lambda: not self.remote.is_online("VU3XYZ"), "the radio did not go")
        watcher.say("PING")
        self.assertEqual(watcher.read_until("PONG"), "PONG")
        self.assertFalse([line for line in watcher.passed if line.startswith("ONLINE")])
        watcher.say("WATCH " + " ".join("CALL%d" % n for n in range(21)))
        self.assertTrue(watcher.read_until("ERROR WATCH").startswith("ERROR WATCH expected"))
        # what is watched is forgotten as the line goes
        number = -self.service.guest(watcher.device)["id"]
        watcher.close()
        self.wait_for(lambda: number not in self.remote.watching, "the list was kept")

    def test_the_globe_has_the_visible_by_town_or_grid_and_no_others(self):
        for cookie in ("abcd-efgh-jkmn", "bcde-fghj-kmnp"):
            self.allows(self.guest(cookie), "voip text visible")
        gridded = self.guest("cdef-ghjk-mnpq", "RAVI")
        gridded.say("GRID FN31pr")
        self.allows(gridded, "voip text visible")
        self.allows(self.guest("defg-hjkm-npqr"), "voip text proto=2")
        self.allows(self.radio_of("VU3XYZ", "pqrs-tuvw-xyza"), "voip text")
        found = self.service.globe_places()
        self.assertEqual(found, {"total": 3, "places": [
            {"lat": 17.4, "lon": 78.5, "place": "Hyderabad, IN", "count": 2},
            {"lat": 41.5, "lon": -73.0, "place": "FN31", "count": 1}]})
        # a guest's grid is not written down
        with self.service.store.open() as db:
            self.assertEqual(db.execute("select count(*) from radios where grid != ''")
                             .fetchone()[0], 0)
            self.assertNotIn("127.0.0.1", repr(db.execute("select * from globe").fetchall()))
        # nor is the globe kept across a start
        remote.Remote(self.service.settings)
        self.assertEqual(self.service.globe_places()["total"], 0)

    def test_an_unknown_line_is_answered_and_the_line_kept(self):
        guest = self.guest("abcd-efgh-jkmn")
        radio = self.radio_of("VU3XYZ", "pqrs-tuvw-xyza")
        for each in (guest, radio):
            each.say("FROB 1 2")
            self.assertEqual(each.read_until("ERROR UNKNOWN"), "ERROR UNKNOWN FROB")
            # no more than one answer a second, however many come
            for _ in range(20):
                each.say("FROB")
            each.say("PING")
            self.assertEqual(each.read_until("PONG"), "PONG")
            self.assertFalse([line for line in each.passed if line.startswith("ERROR")])
            time.sleep(remote.UNKNOWN_EVERY_S + 0.1)
            each.say("NEWWORD")
            self.assertEqual(each.read_until("ERROR UNKNOWN"), "ERROR UNKNOWN NEWWORD")
            each.say("PING")
            self.assertEqual(each.read_until("PONG"), "PONG")

    # the protocol's number

    def test_the_challenge_carries_the_protocols_number(self):
        connection = socket.create_connection(("127.0.0.1", self.port), timeout=5)
        words = connection.makefile("r").readline().split()
        connection.close()
        self.assertEqual(words[0], "CHALLENGE")
        self.assertRegex(words[1], r"^[0-9a-f]{32}$")
        self.assertEqual(words[2:], [str(remote.PROTOCOL_VERSION)])
        self.assertEqual(remote.PROTOCOL_VERSION, 2)

    def test_a_window_that_signs_the_whole_line_is_let_in(self):
        account = self.make_account("VU3XYZ", "xyz@example.org")
        ok, told = self.service.radio_add(account, "home", "pqrs-tuvw-xyza")
        self.assertTrue(ok, told)
        key = accounts.client_key_of(PASSWORD, "VU3XYZ")
        for signs_all in (False, True):
            connection = socket.create_connection(("127.0.0.1", self.port), timeout=5)
            file = connection.makefile("rw", newline="\n")
            line = file.readline().strip()
            # the window of before took all after the word for the challenge
            challenge = line.partition(" ")[2] if signs_all else line.split()[1]
            nonce = secrets.token_hex(16)
            file.write("AUTH client vu3xyz-home %s %s\n" % (nonce, remote.proof(
                key, "client", "vu3xyz-home", challenge, nonce)))
            file.flush()
            words = file.readline().split()
            self.assertEqual(words[:2], ["WELCOME", "vu3xyz-home"])
            self.assertEqual(words[2], remote.proof(key, "server", "vu3xyz-home", challenge,
                                                    nonce))
            connection.close()

    def test_the_protocol_and_firmware_a_radio_says(self):
        said = []
        self.remote.say = said.append
        guest = self.guest("abcd-efgh-jkmn")
        number = -self.service.guest(guest.device)["id"]
        self.assertEqual(self.remote.proto_of[number], 1)
        self.allows(guest, "voip text visible proto=2 fw=1796236975")
        self.assertEqual(self.remote.proto_of[number], 2)
        self.assertEqual(self.remote.allowed[number], {"voip", "text", "visible"})
        self.allows(guest, "voip text visible proto=2 fw=1796236975")
        self.assertEqual([line for line in said if "firmware" in line],
                         ["%s firmware 1796236975, protocol 2" % guest.name])
        # a radio that does not say is of protocol 1
        radio = self.radio_of("VU3XYZ", "pqrs-tuvw-xyza")
        self.allows(radio, "remote streaming voip")
        self.assertIn("VU3XYZ firmware -, protocol 1", said)

    def test_a_radio_of_protocol_1_is_answered_and_sent_nothing_unasked(self):
        watcher = self.radio_of("VU3XYZ", "pqrs-tuvw-xyza")
        self.allows(watcher, "voip text")
        watcher.say("WATCH VU2ESE")
        self.assertEqual(watcher.read_until("ONLINE"), "ONLINE VU2ESE 0")
        watched = self.guest("abcd-efgh-jkmn", "VU2ESE")
        self.allows(watched, "voip text visible proto=2")
        self.assertTrue(self.remote.is_online("VU2ESE"))
        watcher.say("PING")
        self.assertEqual(watcher.read_until("PONG"), "PONG")
        self.assertFalse([line for line in watcher.passed if line.startswith("ONLINE")])
        watcher.say("WATCH VU2ESE")
        self.assertEqual(watcher.read_until("ONLINE"), "ONLINE VU2ESE 1")


if __name__ == "__main__":
    unittest.main(verbosity=1, warnings="ignore")
