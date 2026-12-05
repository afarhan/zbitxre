#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Ashhar Farhan
"""
remote.py — the part of my.sbitx.net that is reached over plain TCP: where
an owner's radio and the owner's client meet.

    remote.py [--settings settings.ini]

PROTOCOL.md, at the top of the repository, is the account of what is said
on these connections and why. This is the service's end of it. It shares
its database and its settings with accounts.py, which is the website, and
like it needs nothing but Python's standard library.

WHO CONNECTS

A radio at home cannot be connected to from outside, so its daemon,
clients/remote/zbitx_remote.c, connects out to here and stays. A client, the
window on another computer, connects to here as well. Both are met with a
challenge. Nothing here is inside TLS: the author's ruling, since these are
amateur radio communications and all that is wanted is to be sure who is
on the line; so no secret is ever sent, only proofs made with one.

    CHALLENGE <32 hex digits> 2                    from here, first; 2 is the
                                                   protocol's number
    AUTH radio <callsign> <nonce> <proof>          from a radio's daemon, or
    AUTH client <radio's name> <nonce> <proof>     from a client
    WELCOME <radio's name> <proof>                 from here

A radio answers with its cookie, the twelve letters it made for itself and
its owner typed into the website when adding it. It says only whose it is,
by the callsign set on it; which of the owner's radios it is, this end
finds by trying the cookie of each, five at most. A client answers with
the password of the account whose radio it names, vu2ese-home: the owner's
own, which signs in to the website too. Each radio had a client password of
its own for this until 2026-10-16; the author found it confusing beside the
cookie, and it was taken out.

The proof is HMAC-SHA256 of "zbitx-auth-1 <radio or client> <the name as
sent> <challenge> <nonce>", in hex, and its key is not the secret itself
but what PBKDF2 makes of it, so that someone who overhears an answer
cannot find the secret by trying: accounts.stretch() is that, with the
callsign as the salt, for a cookie and for the account's password alike.
The service keeps the password's stretch, accounts.client_key_of(), and
not the password; an account from before has none until its owner next
signs in at the website. The proof sent back is of the same text with
"server" first, and shows that this end has the secret too.

A wrong proof is answered "ERROR AUTH" and the connection closed. A radio
that has not been added on the website yet is refused in just this way,
every quarter of a minute, while it shows its cookie and waits; so an
address is turned away only after a hundred wrong proofs in a quarter of an
hour, which no radio waiting to be added comes near and which makes
guessing at twelve letters over the network hopeless.

A WBITX AS A GUEST

The author's design of 5 December 2026: a new wBitx is on the air as soon
as it is on WiFi, with no account. It signs in as a guest, by its device
id, eight hex digits, and the callsign its owner set on it, or "-":

    AUTH guest 7f3a09c2 VU2ESE <nonce> <proof>
    KEY?                         from here, to a device never seen before
    KEY <its guest key>          and the key is kept, the first time
    WELCOME VU2ESE? <proof>

accounts.guest_key() and device_of() say what the two are; the proof is
made as a radio's, with the guest key in place of the stretched cookie, and
"guest" and the device id in its words. The key is taken on trust the
first time, once its hash is the device id and the proof is right: a
guest has nothing to lose but its name. It has the callsign it claims
unless that is an account's, or another wBitx's that was seen with it in
the last thirty days, and is then named VU2ESE?; with none it is ANON and
the first of its device id, ANON-7F3A. A wrong proof, a key that is not
the device's, or a device barred by customer service, is a wrong try, as
a radio's is. At most GUESTS_AN_ADDRESS are on line from one address.

A guest is then a radio on the line like any other, by a number of its
own: the negative of its row in the guests table, so that what is kept
here by a radio's number works for it, and what is written to the
database by a radio's number touches nothing. It is heard and called and
sent text as its callsign, VU2ESE, and named in what it says by its name,
VU2ESE? or ANON-7F3A; an ANON is not called. Nothing of a guest is
streamed or kept: not its sound, its settings or its FT8, and no client
joins it; its grid is held here while it is on line, for the globe, and
not written down. Once its talkie has been added to an account at
wbitx.net/manage, which the device id kept with every radio tells, it is
told so, "REGISTERED VU2ESE", and let go, within REVOKED_LOOK_S, and signs
in as a radio from then on.

SEEN, AND WHO IS THERE

The author's design of 5 December 2026, for the wBitx. A radio is
visible unless it has said otherwise (the author's, later on 5 December
2026: everybody is seen, unless they turn it off). A radio of protocol 2
says it in each ALLOWS, "visible" among its words or not; the sBitx, the
zBitx and the wBitxs of before, of protocol 1, never say, and are visible.
The globe is of wBitxs alone: guests, and radios of protocol 2. Being visible is what
the two lines below tell of, and what puts it on the globe at
wbitx.net/globe/:

    PRESENT 27185 ANON-7F3A VU2ESE VU2ESE? +2
                                 from here, unasked, the author's of the
                                 same day: who is in each room a radio is
                                 in, its dial's and those it listens to,
                                 the visible ones by the names they are
                                 shown by, sorted, thirty at most, and how
                                 many more are there, unnamed; when it comes
                                 into the room, and whenever who is there
                                 changes, once a second at most
    WATCH VU2ESE VU3XYZ          these callsigns, twenty at most, are
                                 watched, in place of those before; WATCH
                                 alone watches none. Each is answered at
                                 once, and again whenever it changes,
    ONLINE VU2ESE 1              1 while a radio or a guest of that
                                 callsign is on line and visible, 0 when
                                 not

Both are sent to radios of protocol 2 alone, below; a radio that sends
PRESENT <kHz> is sent the room's as a change is, once a second at most.
What is watched is forgotten when the line closes. The globe is the table globe of the database, a row for each
visible radio on line, written here and read by accounts.py: where it is,
by the grid it sends, which for a guest is kept here and nowhere else, or
else by the town ip_places.py has for its address, and never the address.

A line on the kept connection that this end does not know is answered
"ERROR UNKNOWN <its first word>", once a second at most, and the line is
kept: until 5 December 2026 it closed the line, and the talkies sending
WATCH to a service that did not know it were let go every few seconds.

WHAT A RADIO'S DAEMON SAYS NEXT

    radio                 this is the connection the daemon keeps while the
                          owner has remote access on. Nothing is sent down
                          it but PING from the daemon each minute and PONG
                          back; the grid locator set on the radio, when the
                          connection is made and whenever it is changed,
        GRID MK97fk
                          which is kept with the radio, the author having
                          asked for the grid to reach the service along
                          with the callsign; and from here, when somebody
                          wants the radio:
        SESSION <token>
    session <token>       this is a connection the daemon made because it
                          was sent that token. Its other end, on the radio,
                          is a connection to the radio program, and from
                          here on every byte is passed between that and
                          whoever asked.

WHAT HAPPENS NEXT FOR A CLIENT

It has named its radio already. The radio's daemon is told, and when its
session connection arrives the client is sent

    CONNECTED vu2ese-home

and is from then on talking to its radio, in the radio's own protocol. If
the radio is not on line, or does not answer, it is sent "ERROR connect"
and the reason.

ONE CLIENT WORKS A RADIO, AND MANY MAY LISTEN

The author's rule. A radio has one client at a time through here, a
browser or the window: the newest to come takes it, and the one that had it
is let go. A page let go is told "! taken" and does not try again, or the
two would take it from each other in turn. Before 2026-10-25 the newcomer
was turned away instead; the author, his laptop at home left on the radio,
could not work it from his phone. Its sound is another matter and may go
to as many as want it.

THE RADIO'S SOUND

The radio program sends what its speaker plays out on the radio as RTP, and
its daemon hears that; rtp_audio.c and zbitx_remote.c say how. While
somebody is listening, and only then, this service tells the daemon, on the
connection it keeps,

    AUDIO ON <16 hex digits, the stream's id> <32 hex digits, a nonce>

and the daemon sends each RTP packet here by UDP, to the same port number,
as it hears it:

    8 bytes     the stream's id
    172 bytes   the RTP packet: 12 of header, 160 of mu-law, 20 ms of sound
    8 bytes     a tag

UDP has no connection to have answered a challenge on, so each packet
carries its proof. The tag is the first 8 bytes of HMAC-SHA256 of the id
and the RTP packet, with a key made for this stream alone and never sent:
HMAC-SHA256 of "zbitx-audio-1 <nonce>" with the radio's stretched cookie as
its key, in hex. A packet with a tag that is wrong, or an id that is not a
stream's, or an RTP sequence number at or behind one already taken, is
dropped. When the last listener goes the daemon is told "AUDIO OFF". The
stream's key and its listeners are kept in this program's memory and
nowhere else; the author asked that nothing be looked up in the database
for each packet, and nothing is.

Each packet's 160 bytes of sound are passed to everyone listening to that
radio. Listeners today are web browsers, which cannot take UDP: a browser
opens a WebSocket here, through nginx, at /listen?radio=<number>, from the
website's globe, and is sent each packet's sound as a binary message, and
the words "online" and "offline" as the radio comes and goes, and
"listening 5", how many are listening to that radio, whenever that changes;
the number is kept with the radio too, for the globe to show beside its
callsign to those who are not listening, and with it the grid squares the
listeners' addresses are in, for the globe's dots; ip_places.py has that. When packets
did not come, which the RTP sequence numbers show, the listeners are told
how many before the next that did, "lost 2": UDP loses some, and a player
that knows where can fill the gap, where one that does not joins two
pieces of sound that do not belong together and clicks.

With the sound, the daemon says where the radio is tuned and in what mode,
"TUNED 7074000 USB", when the sound begins and when either changes, and
each listener is sent it, "tuned 7074000 USB", for the player to show: the
author asked for the frequency and the mode there. It is what the radio is
doing on the air, and as public as the sound.

Anyone may listen, signed in or not: the author's ruling, a radio's
transmissions and receptions being public anyway. What is asked is that
the page be the website's own, so that another site cannot use this one's
radios as its own; that the radio be one that is shown on the globe; and
that there be not too many: a hundred listeners to a radio, and six from
one address, beyond which a browser is sent the word "full" and no sound. A listener that falls behind is not queued for: it misses
packets and stays up to date. Clients that take UDP, the window among
them, are to come.

SPEECH TO TRANSMIT

The owner working a radio from a browser speaks into the browser's
microphone, and the radio is to send it. The author's design: the path of
the radio's sound, in reverse. The page sends twenty milliseconds of
mu-law at a time, 160 bytes, as binary messages on the WebSocket it works
the radio by, which only the owner has. Each is sent on by UDP to the
address the radio's sound is coming from, the one way back in through a
home's router, in a packet made as the daemon's are:

    8 bytes     the stream's id
    172 bytes   an RTP packet: 12 of header, 160 of mu-law
    8 bytes     a tag

The tag's key is made as the sound's is, of other words: HMAC-SHA256 of
"zbitx-speech-1 <nonce>" with the stretched cookie as its key, in hex. So
a packet of the radio's sound, which anyone on its way can copy, cannot be
sent to the radio as speech. The packets are numbered one after another
for as long as the stream lasts, and the daemon drops one that is not
ahead of the last, so that one copied on the way cannot be sent again.
There is a stream only while somebody listens; the owner's page always
does, and speech with no stream to go by is dropped. Nothing here says
when the radio is to send: that is TX, a line like any other.

WHAT THE OWNER ALLOWS

The radio's owner has two switches, at the radio, among its CONNECTIONS:
REMOTE, whether the radio may be worked from afar through here, and
STREAMING, whether anyone may listen to it. With either on, the radio's
daemon is on line, and says which on the connection it keeps, when it
comes and whenever one is changed:

    ALLOWS remote streaming
    ALLOWS streaming
    ALLOWS remote

A radio that does not allow remote is worked by nobody: its owner's page
is told "! closed", and a client "ERROR connect". One that does not allow
streaming is listened to by its owner alone, signed in, who must hear it
to work it; anyone else is told "closed". It stays on the globe, grey,
and what it copies in FT8 is not kept. A daemon from before there were
two switches says nothing of this and is taken to allow both.

WHAT THE RADIOS COPY IN FT8

A radio's daemon, while it is on line, sends each message its radio copies
in FT8 on the connection it keeps:

    DECODE 14074000 043015|-12|1797|CQ VU2ESE MK97

the dial's frequency, and then the radio's own words for the message: the
time it was sent, its strength in dB or TX for one the radio sent itself,
its pitch and its text. The author asked that all of them be kept, apart
from everything else, and be public. They are put in decodes.py's file,
every two seconds what has come since; decodes.py says what is kept of
each. A message a radio has said already is not kept twice. The globe asks
the website for them, /decodes.json.

HOW MUCH IT IS USED

The author asked for this when he made the globe's address public and his
own sound stopped, to know whether the service had given way under those
who came. It had not: three or four were listening, and his telephone's
browser had been put behind another program. But nothing here said so.

Now each listener's coming and going is said, with the address it came
from, how long it stayed and how many are listening; so is one turned away
for want of room. And every five minutes in which anything happened, one
line:

    remote: usage, last 5 min: radios on line 1, listening now 4, most at
    once 6, came 9, turned away 0, packets from radios 15000, to listeners
    52000, kept from slow listeners 12, speech packets 0, working a radio
    now 1

It goes where everything this program says goes, the system's journal:

    journalctl -u sbitx-remote | grep usage

On the droplet, a 2 GB machine with one processor, ninety listeners to one
radio took an eighth of the processor, and every one of them was sent
every packet (2026-10-13). The limit of a hundred to a radio is this
program's own, LISTENERS_A_RADIO, not the machine's.

WORKING A RADIO FROM A BROWSER

The website has a client of its own, a page that works the radio as the
window does; accounts/static/operate.js is it. A browser cannot make the
plain connection the window makes, so the page opens a WebSocket here,
through nginx, at /work?radio=<number>, and this service is the go-between.
It is for the radio's owner, signed in to the website: the browser's
session says who it is, and no password is asked for. It is then a
client like the window: the one client the radio may have, with a session
of its own to the radio program by way of the daemon. Each text message
from the page is lines of the radio's protocol, passed to the radio as
they are, and what the radio says goes back as text messages of whole
lines. The page hears the radio as any listener does, at /listen.

A page that works a radio can put it on the air, and a phone goes out of
reach of its network without saying so. So the page sends a full stop
every few seconds, which is not passed on, and if nothing has come from it
for twenty seconds, or its connection closes, the radio is told "TX OFF"
before the session is let go.

THE REPEATER

A radio whose owner has VOIP online says "voip" among what it allows, and
is given a stream for it, "VOIP STREAM <id> <nonce>", which takes the
repeater's packets on the same UDP port; they are 196 bytes where the
sound's are 188, and that is how the two are told apart. voip.py does the
deciding: who is in which channel, who holds it, and the throttling the
author asked for, a repeater being a traffic amplifier. This file gives it
the packets and the times, sends what it says to send, and tells the
radios what it says to tell them. A radio removed on the website, given a
new cookie there, or whose owner is suspended, is let go within
REVOKED_LOOK_S, its stream with it.

A radio that says "gsm" among what it allows may speak GSM 06.10, ten
frames to a packet of 366 bytes, and is sent it so; one that says
"private" is sent private speech, encrypted by the talkies, which none
other is (voip.py). The packets' lengths tell them from the rest.

TEXT, A WORD AT A TIME

The author's design of 14 November 2026, for the wifitalkie: text keyed in
Morse, or typed, goes a word at a time, live, to a callsign or a room, as
CW does on the air, and is heard at the far end as Morse. A radio that
takes it says "text" among what it allows, and is told the time, the
service's clock in seconds since 1970, that it may know the time without a
clock of its own:

    TIME 1763112000

It sends each word on the connection it keeps,

    TEXT VU2XZ 12 HELLO          to a callsign, at 12 words a minute
    TEXT 7074 12 HELLO           to everyone in the 7074 kHz room

and each radio that takes text and is that callsign, or is in that room,
but the one that sent it, is sent the word with whose it is:

    TEXT VU2ESE VU2XZ 12 HELLO

The one that sent it is told how many it went to, "TEXT SENT 1", and 0
means nobody had it. Nothing is kept: one who is not on line misses it, as
on the air. A radio may send TEXT_A_SECOND words a second, with a burst of
TEXT_BURST; more are refused, "ERROR TEXT too fast".

NOTHING IS SENT THAT NOBODY ASKED FOR

The author's rule. A radio that is on line and not in use costs a line a
minute each way. The radio's spectrum, its controls and its log pass
through here only inside a session that a client asked for.

THE SETTINGS AND THE LOGBOOK KEPT FOR THE OWNER

When a radio comes on line, this service asks its daemon for a session of
its own, and in it does what any client may: it is sent every control's
value as it connects, which is the copy of the owner's settings, and it
asks for the log, which is the copy of the logbook. It keeps both in the
database, in place of the copy before, for the website to show, and closes
the session. The radio's protocol gives the newest hundred entries of the
log and no more, so that is what is kept for now. keep_a_copy() says how
the end of the values is found in what a radio, which is never quiet, goes
on to say.

HOW IT IS SERVED

By asyncio, in one thread: a connection is a coroutine, and a radio that
is on line and idle costs a few kilobytes. The database is small and near,
and is read and written as it comes, without a thread of its own.
"""

import argparse
import asyncio
import base64
import collections
import hmac
import hashlib
import os
import re
import struct
import secrets
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import accounts
import decodes
import ip_places
import voip

HELLO_WAIT_S = 10
SESSION_WAIT_S = 10
RADIO_QUIET_S = 150
CLIENT_QUIET_S = 600
FIRST_LINE_WAIT_S = 10
VALUES_S = 2
COPY_MOST_S = 30
LOG_WAIT_S = 5
LINE_LONGEST = 512
SESSIONS_A_RADIO = 4
CLIENTS_A_RADIO = 1
TAKE_OVER_WAIT_S = 5
STREAM_ID_BYTES = 8
RTP_BYTES = 172
RTP_HEADER_BYTES = 12
TAG_BYTES = 8
PACKET_BYTES = STREAM_ID_BYTES + RTP_BYTES + TAG_BYTES
SEQUENCE_AHEAD_MOST = 3000
SPEECH_SOURCE = 0x7a627478
LISTENER_WAITING_MOST = 4096
LISTENERS_A_RADIO = 100
LISTENERS_AN_ADDRESS = 6
REQUEST_LONGEST = 8192
PAGE_QUIET_S = 20
USAGE_EVERY_S = 300
ALLOWED_OF_OLD = frozenset(("remote", "streaming"))
ALLOWED_WORDS = frozenset(("remote", "streaming", "voip", "text", "gsm", "private",
                           "visible"))
# a word of text: to a callsign or a room's kHz, at a speed, one word
TEXT_LINE = re.compile(r"^TEXT ([A-Z0-9/]{3,10}|[0-9]{1,6}) ([0-9]{1,2}) ([!-~]{1,40})$")
TEXT_WPM_LEAST = 5
TEXT_WPM_MOST = 60
# words a radio may send, as a bucket: so many a second, and a burst
TEXT_A_SECOND = 5
TEXT_BURST = 20
VOIP_SWEEP_S = 1
# who is in a room, PRESENT, and the callsigns watched, WATCH
PRESENT_LINE = re.compile(r"^PRESENT ([0-9]{1,6})$")
PRESENT_NAMED_MOST = 30
# a room's PRESENT is sent to each radio in it no oftener than this
PRESENT_EVERY_S = 1.0
# an unknown line is answered no oftener than this
UNKNOWN_EVERY_S = 1.0
WATCH_LINE = re.compile(r"^WATCH((?: [A-Za-z0-9]{1,10}\??){0,20})$")
REVOKED_LOOK_S = 20
# the protocol's number, said after the challenge: 1 is all that came before
# 5 December 2026, 2 adds the guest, visible, PRESENT, WATCH and ONLINE, and
# unknown lines answered and not closed. A radio says its own in ALLOWS,
# proto=2, and each end uses the lower of the two
PROTOCOL_VERSION = 2
ALLOWS_PROTO = re.compile(r"^proto=([0-9]{1,3})$")
ALLOWS_FIRMWARE = re.compile(r"^fw=([0-9]{1,20})$")
GUESTS_AN_ADDRESS = 10
DEVICE_FORM = re.compile(r"^[0-9a-f]{%d}$" % accounts.DEVICE_DIGITS)
GUEST_KEY_FORM = re.compile(r"^[0-9a-f]{64}$")
DECODES_KEPT_EVERY_S = 2
DECODES_REMEMBERED = 400
DECODE_LINE = re.compile(
    r"^DECODE ([0-9]{3,9}) ([0-9]{6})\|(TX|-?[0-9]{1,3})\|([0-9]{1,5})\|([ -~]{1,40})$")
MESSAGE_LONGEST = 65536
WEBSOCKET_GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
WRONG_PROOFS = 100
WINDOW_S = 15 * 60
PIPE_BYTES = 4096
PIPE_WAITING_MOST = 32 * 1024
CONTROL_LINE = re.compile(r"^[A-Z][A-Z0-9_]* ?")
TUNED_LINE = re.compile(r"^TUNED [0-9]{3,9} [A-Z0-9]{1,8}$")
# what a radio sends that is not a control's value
NOT_CONTROLS = ("SPECTRUM", "MODULATION", "MESSAGE", "CW", "SAY", "WARN", "QSO", "LOG",
                "LOG_LIST", "TIME", "ERROR", "CONTROL", "JTTY_BIN", "ADIF", "ADIF_BEGIN",
                "ADIF_END")


def proof(key, side, name, challenge, nonce):
    """the answer to a challenge, made with a stretched secret; side is
    radio, client or server, and name is what the one connecting called
    itself"""
    text = "zbitx-auth-1 %s %s %s %s" % (side, name, challenge, nonce)
    return hmac.new(key.encode(), text.encode(), hashlib.sha256).hexdigest()


class Stream:
    """a radio's sound on its way to those listening, and the owner's
    speech on its way back: the keys of the two, which differ, the number
    of the last packet of sound taken, where the sound comes from, and the
    number of the last packet of speech sent"""

    def __init__(self, radio, cookie_key, nonce):
        self.radio = radio
        self.key = self.key_for("zbitx-audio-1", cookie_key, nonce)
        self.speech_key = self.key_for("zbitx-speech-1", cookie_key, nonce)
        self.last = None
        self.address = None
        self.said = secrets.randbelow(65536)
        self.said_samples = 0

    @staticmethod
    def key_for(words, cookie_key, nonce):
        return hmac.new(cookie_key.encode(), (words + " " + nonce).encode(),
                        hashlib.sha256).hexdigest().encode()


class Remote:
    def __init__(self, settings):
        self.settings = settings
        self.service = accounts.Service(settings)
        self.store = self.service.store
        self.lines = {}      # a radio's id -> the writer of its daemon's kept connection
        self.sessions = {}   # a radio's id -> how many sessions it has open
        self.holders = {}    # a radio's id -> the event that lets go the one working it
        self.awaited = {}    # a session's token -> (the radio's id, the future it fulfils)
        self.wrong = {}      # an address -> when it gave wrong proofs
        self.listeners = {}  # a radio's id -> the browsers' writers listening to it
        self.listener_from = {}  # a browser's writer -> the address it came from
        self.tuned = {}      # a radio's id -> "7074000 USB", while its sound is asked for
        self.streams = {}    # a stream's id -> its Stream
        self.sound_port = None  # the UDP port, for sending speech back from
        self.stream_of = {}  # a radio's id -> its stream's id, while there is one
        self.heard = 0       # packets of sound taken, for the tests
        self.spoken = 0      # and of speech sent
        # how much the service was used since tell_usage() last said
        self.usage = dict.fromkeys(("came", "turned away", "most", "heard", "sent",
                                    "kept back", "spoken", "decodes", "texts"), 0)
        self.heard_at_start = 0
        self.cookie_keys = {}  # a radio's id -> its stretched cookie, while it is on line
        with self.store.open() as db:
            db.execute("update radios set online = 0, listeners = 0, listener_places = ''")
            db.execute("delete from globe")
        self.places = ip_places.Places(settings.ip_places)
        self.towns = ip_places.Towns(ip_places.towns_path(settings.ip_places)
                                     if settings.ip_places else "")
        self.decodes = decodes.Decodes(settings.decodes)
        self.decodes_waiting = []  # what radios have copied and is not yet in the file
        self.decodes_said = {}     # a radio's id -> the last messages it said, to know a repeat
        self.allowed = {}          # a radio's id -> what its owner allows: "remote", "streaming"
        self.owners_listening = set()  # those listening who are the radio's owner, signed in
        self.callsign_of = {}      # a radio's id -> its account's callsign, while it is on line
        self.name_of = {}          # and the name it is shown by: the callsign, VU2ESE?, ANON-7F3A
        self.guests = {}           # a guest's number -> what greet_guest() made of it, on line
        self.visible = set()       # the radios whose last ALLOWS said visible
        self.watching = {}         # a radio's id -> the callsigns it watches
        self.online_told = {}      # a callsign -> True, once watchers were told it is on line
        self.present_sent = {}     # (a radio's id, a room) -> when its PRESENT was last sent
        self.present_due = set()   # (a radio's id, a room) whose PRESENT is waiting its second
        self.grids = {}            # a radio's id -> the grid it said, while it is on line
        self.address_of = {}       # a radio's id -> where its line comes from, while on line
        self.unknown_told = {}     # a radio's id -> when it was last told a line was unknown
        self.proto_of = {}         # a radio's id -> the protocol it says it speaks, 1 unsaid
        self.firmware_told = set() # the radios whose firmware has been said, while on line
        self.text_tokens = {}      # a radio's id -> (words it may yet send, when that was)
        self.voip = voip.Voip(self.send_voip, self.tell_radio, settings.voip_packets_a_second,
                              lambda text: self.say(text),
                              lambda seconds, function:
                                  asyncio.get_running_loop().call_later(seconds, function))
        self.voip.rooms_changed = self.room_changed

    def say(self, text):
        print("remote: %s" % text, flush=True)

    # who is this

    def is_turned_away(self, address):
        since = time.time() - WINDOW_S
        times = [at for at in self.wrong.get(address, []) if at > since]
        self.wrong[address] = times
        return len(times) >= WRONG_PROOFS

    async def read_line(self, reader, wait_s):
        """a line without its end, '' at the end of the connection or when
        nothing comes in time"""
        try:
            line = await asyncio.wait_for(reader.readline(), wait_s)
        except (asyncio.TimeoutError, ValueError, ConnectionError):
            return ""
        return line.decode("utf-8", "replace").strip()

    def who_answered(self, side, name, challenge, nonce, answer):
        """the radio whose stretched secret made that answer, with that key,
        or None. A radio's daemon names only its callsign, and the cookie of
        each of that callsign's radios is tried; a client names the radio,
        and the key is its account's"""
        if side == "radio":
            tried = [(radio, accounts.stretch(radio["cookie"], name))
                     for radio in self.service.radios_of(name)]
        else:
            radio = self.service.radio_called(name)
            tried = [(radio, radio["client_key"])] if radio is not None else []
        # a window built before the challenge had the protocol's number
        # after it signs the whole line's rest, and is let in, and answered
        # in the same words
        for said in (challenge, "%s %d" % (challenge, PROTOCOL_VERSION)):
            for radio, key in tried:
                if key and hmac.compare_digest(answer, proof(key, side, name, said, nonce)):
                    return radio, key, said
        return None

    async def greet(self, reader, writer, address):
        """the challenge; returns the side that answered it, radio or
        client, and the radio it is or wants, or (None, None)"""
        if self.is_turned_away(address):
            writer.write(b"ERROR AUTH too many wrong tries from here\n")
            return None, None
        challenge = secrets.token_hex(16)
        writer.write(("CHALLENGE %s %d\n" % (challenge, PROTOCOL_VERSION)).encode())
        words = (await self.read_line(reader, HELLO_WAIT_S)).split()
        if words[:2] == ["AUTH", "guest"] and len(words) == 6:
            guest = await self.greet_guest(reader, writer, address, challenge, words[2:])
            return ("radio", guest) if guest is not None else (None, None)
        if (len(words) != 5 or words[0] != "AUTH" or words[1] not in ("radio", "client")
                or not re.fullmatch(r"[0-9a-f]{32}", words[3])):
            writer.write(b"ERROR AUTH expected: AUTH radio|client <name> <nonce> <proof>, "
                         b"or AUTH guest <device> <callsign or -> <nonce> <proof>\n")
            return None, None
        side, name, nonce = words[1], words[2][:40], words[3]
        found = await asyncio.get_running_loop().run_in_executor(
            None, self.who_answered, side, name, challenge, nonce, words[4])
        if found is None:
            self.wrong.setdefault(address, []).append(time.time())
            if side == "radio":
                writer.write(b"ERROR AUTH no radio of that callsign has this cookie; "
                             b"add it at the website\n")
            else:
                writer.write(("ERROR AUTH there is no radio %s with that callsign's "
                              "password: check the name, and sign in once at the website "
                              "with that password\n" % name.lower()).encode())
            return None, None
        radio, key, said = found
        writer.write(("WELCOME %s %s\n" % (
            accounts.radio_id(radio["callsign"], radio["suffix"]),
            proof(key, "server", name, said, nonce))).encode())
        if side == "radio":
            with self.store.open() as db:
                db.execute("update radios set last_seen = ? where id = ?",
                           (accounts.now(), radio["id"]))
        return side, radio

    @staticmethod
    def is_guest(radio):
        return radio < 0

    async def greet_guest(self, reader, writer, address, challenge, words):
        """a wBitx with no account: its device id, the callsign it claims or
        '-', its nonce and its proof. Returns what it is, as a radio's row
        would say, or None"""
        device, claim, nonce, answer = words
        if not DEVICE_FORM.match(device) or not re.fullmatch(r"[0-9a-f]{32}", nonce):
            writer.write(b"ERROR AUTH expected: AUTH guest <device> <callsign or -> "
                         b"<nonce> <proof>\n")
            return None
        kept = self.service.guest(device)
        key = kept["key"] if kept is not None else None
        if kept is None:
            # never seen: the key is asked for, and taken if it is the device's
            writer.write(b"KEY?\n")
            said = (await self.read_line(reader, HELLO_WAIT_S)).split()
            if (len(said) == 2 and said[0] == "KEY" and GUEST_KEY_FORM.match(said[1])
                    and accounts.device_of(said[1]) == device):
                key = said[1]
        refusal = ""
        if key is None:
            refusal = "that is not the key of that device"
        elif not hmac.compare_digest(answer, proof(key, "guest", device, challenge, nonce)):
            refusal = "wrong proof for that device"
        elif kept is not None and kept["banned"]:
            refusal = "this wBitx is barred from the service"
        if refusal:
            self.wrong.setdefault(address, []).append(time.time())
            writer.write(("ERROR AUTH %s\n" % refusal).encode())
            return None
        number = -kept["id"] if kept is not None else None
        from_there = [each for each, guest in self.guests.items()
                      if guest["address"] == address and each != number]
        if len(from_there) >= GUESTS_AN_ADDRESS:
            writer.write(b"ERROR AUTH too many wBitx guests on line from here\n")
            return None
        on_line = {guest["callsign"]: guest["device"] for guest in self.guests.values()
                   if guest["callsign"]}
        number, callsign = self.service.guest_signs_in(device, key, claim, on_line)
        guest = {"id": -number, "device": device, "callsign": callsign, "key": key,
                 "name": accounts.guest_name(device, callsign), "address": address}
        writer.write(("WELCOME %s %s\n" % (
            guest["name"], proof(key, "server", device, challenge, nonce))).encode())
        return guest

    def is_still_the_guest(self, guest):
        """whether a guest on line may stay one: once its talkie has been
        added to an account it is told the callsign, REGISTERED VU2ESE, and
        let go, to sign in as a radio; one barred, or whose callsign another
        has made an account of, is let go and comes back as it may"""
        registered, is_welcome = self.service.guest_standing(guest["device"],
                                                             guest["callsign"])
        if registered:
            self.tell_radio(guest["id"], "REGISTERED %s" % registered)
            self.say("%s is registered as %s" % (guest["name"], registered))
        return is_welcome

    async def meet(self, reader, writer):
        address = writer.get_extra_info("peername")[0]
        writer.transport.set_write_buffer_limits(high=PIPE_WAITING_MOST)
        is_kept = False
        try:
            side, radio = await self.greet(reader, writer, address)
            if side is None:
                await writer.drain()
            elif side == "radio":
                is_kept = await self.radio(radio, reader, writer, address)
            else:
                await self.join(radio, reader, writer)
        except (ConnectionError, asyncio.IncompleteReadError):
            pass
        finally:
            if not is_kept:
                writer.close()

    # a radio's daemon

    async def radio(self, device, reader, writer, address=""):
        """says whether the connection was handed on, to a session, and is
        not to be closed here"""
        words = (await self.read_line(reader, HELLO_WAIT_S)).split()
        if words == ["radio"]:
            await self.radio_line(device, reader, writer, address)
            return False
        if len(words) == 2 and words[0] == "session":
            awaited = self.awaited.get(words[1])
            if awaited is not None and awaited[0] == device["id"] and not awaited[1].done():
                writer.write(b"OK\n")
                awaited[1].set_result((reader, writer))
                return True
            writer.write(b"ERROR session nobody is waiting for that one\n")
            return False
        writer.write(b"ERROR expected: radio, or session <token>\n")
        return False

    async def radio_line(self, device, reader, writer, address=""):
        radio = device["id"]
        is_guest = self.is_guest(radio)
        if is_guest:
            name = device["name"]
        else:
            name = accounts.radio_id(device["callsign"], device["suffix"])
        before = self.lines.get(radio)
        if before is not None:
            before.close()
        self.lines[radio] = writer
        with self.store.open() as db:
            db.execute("update radios set online = 1 where id = ?", (radio,))
        writer.write(b"OK\n")
        self.say("%s is on line" % name)
        if is_guest:
            self.guests[radio] = device
            self.cookie_keys[radio] = device["key"]
            self.name_of[radio] = name
        else:
            self.cookie_keys[radio] = accounts.stretch(device["cookie"], device["callsign"])
            self.name_of[radio] = device["callsign"]
        self.callsign_of[radio] = device["callsign"]
        self.address_of[radio] = address
        self.watching[radio] = []
        self.proto_of[radio] = 1
        self.firmware_told.discard(radio)
        self.grids.pop(radio, None)
        # until its daemon says what its owner allows, it is taken to allow
        # everything, as a daemon from before there was a choice does
        self.set_allowed(radio, ALLOWED_OF_OLD)
        self.tell_listeners(radio, "online")
        if self.listeners.get(radio):
            self.start_stream(radio)
        if is_guest:
            copying = asyncio.ensure_future(asyncio.sleep(0))
            is_still_good = lambda: self.is_still_the_guest(device)
            # a talkie added to an account while it was away is told at once
            if not is_still_good():
                writer.close()
        else:
            copying = asyncio.ensure_future(self.keep_a_copy(radio))
            is_still_good = lambda: self.is_still_the_radio(device)
        revoked = asyncio.ensure_future(self.until_revoked(is_still_good, writer.close))
        try:
            while True:
                line = await self.read_line(reader, RADIO_QUIET_S)
                if line == "PING":
                    writer.write(b"PONG\n")
                    await writer.drain()
                elif line.split(" ")[0] == "GRID":
                    self.keep_the_grid(radio, line.partition(" ")[2])
                elif TUNED_LINE.match(line):
                    self.tuned[radio] = line[len("TUNED "):]
                    self.tell_listeners(radio, "tuned " + self.tuned[radio])
                elif line.split(" ")[0] == "DECODE":
                    if "streaming" in self.allowed.get(radio, ()):
                        self.take_decode(radio, line)
                elif line.split(" ")[0] == "ALLOWS":
                    self.take_versions(radio, line.split(" ")[1:])
                    self.set_allowed(radio, frozenset(line.split(" ")[1:]) & ALLOWED_WORDS)
                elif line.split(" ")[0] == "TEXT":
                    self.take_text(radio, line, time.monotonic())
                elif line.split(" ")[0] == "PRESENT":
                    self.ask_present(radio, line)
                elif line.split(" ")[0] == "WATCH":
                    self.take_watch(radio, line)
                elif not line:
                    break
                else:
                    self.refuse_unknown(radio, line, time.monotonic())
        finally:
            copying.cancel()
            revoked.cancel()
            if self.lines.get(radio) is writer:
                del self.lines[radio]
                self.text_tokens.pop(radio, None)
                self.forget_stream(radio)
                self.voip.close(radio)
                self.tell_listeners(radio, "offline")
                with self.store.open() as db:
                    db.execute("update radios set online = 0, last_seen = ? where id = ?",
                               (accounts.now(), radio))
                if is_guest:
                    self.guests.pop(radio, None)
                    self.service.guest_seen(device["device"])
                self.visible.discard(radio)
                self.watching.pop(radio, None)
                for each in [each for each in self.present_sent if each[0] == radio]:
                    del self.present_sent[each]
                self.present_due = {each for each in self.present_due if each[0] != radio}
                self.unknown_told.pop(radio, None)
                self.proto_of.pop(radio, None)
                self.firmware_told.discard(radio)
                self.grids.pop(radio, None)
                self.address_of.pop(radio, None)
                self.place_on_globe(radio)
                self.tell_watchers(device["callsign"])
                self.say("%s is off line" % name)

    # the radio's sound

    def start_stream(self, radio):
        """the radio's daemon is asked for its sound, on a stream with an id
        and a key of its own"""
        line = self.lines.get(radio)
        if line is None or radio in self.stream_of:
            return
        stream = secrets.token_bytes(STREAM_ID_BYTES)
        nonce = secrets.token_hex(16)
        self.streams[stream] = Stream(radio, self.cookie_keys[radio], nonce)
        self.stream_of[radio] = stream
        self.heard_at_start = self.heard
        self.say("the sound of radio %d is asked for" % radio)
        line.write(("AUDIO ON %s %s\n" % (stream.hex(), nonce)).encode())

    def forget_stream(self, radio):
        self.tuned.pop(radio, None)
        stream = self.stream_of.pop(radio, None)
        if stream is not None:
            del self.streams[stream]
            self.say("the sound of radio %d is no longer asked for, after %d packets" % (
                radio, self.heard - self.heard_at_start))

    def stop_stream(self, radio):
        if radio in self.stream_of:
            self.forget_stream(radio)
            line = self.lines.get(radio)
            if line is not None:
                line.write(b"AUDIO OFF\n")

    def take_packet(self, packet, address=None):
        """a packet from a radio's daemon: if it is a stream's, and its tag
        and its place in the order are right, its sound goes to the
        listeners, and where it came from is kept, to send speech back to"""
        if len(packet) != PACKET_BYTES:
            return
        stream = self.streams.get(packet[:STREAM_ID_BYTES])
        if stream is None:
            return
        radio, last = stream.radio, stream.last
        tag = hmac.new(stream.key, packet[:-TAG_BYTES], hashlib.sha256).digest()[:TAG_BYTES]
        if not hmac.compare_digest(tag, packet[-TAG_BYTES:]):
            return
        sequence = struct.unpack(">H", packet[STREAM_ID_BYTES + 2:STREAM_ID_BYTES + 4])[0]
        if last is not None and not 0 < (sequence - last) % 65536 < SEQUENCE_AHEAD_MOST:
            return
        if last is not None and (sequence - last) % 65536 > 1:
            # so that a player may cover the gap and not click at it
            self.tell_listeners(radio, "lost %d" % ((sequence - last) % 65536 - 1))
        stream.last = sequence
        stream.address = address
        self.heard += 1
        self.usage["heard"] += 1
        sound = packet[STREAM_ID_BYTES + RTP_HEADER_BYTES:-TAG_BYTES]
        frame = bytes([0x82, 126]) + struct.pack(">H", len(sound)) + sound
        for listener in self.listeners.get(radio, ()):
            if listener.transport.get_write_buffer_size() < LISTENER_WAITING_MOST:
                listener.write(frame)
                self.usage["sent"] += 1
            else:
                self.usage["kept back"] += 1

    def send_speech(self, radio, sound):
        """twenty milliseconds of the owner's speech, as the page sent it,
        go to the radio's daemon to be transmitted: by UDP, to where the
        radio's sound is coming from, numbered and tagged"""
        stream = self.streams.get(self.stream_of.get(radio))
        if (stream is None or stream.address is None or self.sound_port is None
                or len(sound) != RTP_BYTES - RTP_HEADER_BYTES):
            return
        stream.said = (stream.said + 1) % 65536
        stream.said_samples = (stream.said_samples + len(sound)) % (1 << 32)
        packet = (self.stream_of[radio]
                  + struct.pack(">BBHII", 0x80, 0, stream.said, stream.said_samples, SPEECH_SOURCE)
                  + sound)
        tag = hmac.new(stream.speech_key, packet, hashlib.sha256).digest()[:TAG_BYTES]
        self.sound_port.sendto(packet + tag, stream.address)
        self.spoken += 1
        self.usage["spoken"] += 1

    def tell_listeners(self, radio, word):
        for listener in self.listeners.get(radio, ()):
            listener.write(self.text_message(word))

    def listener_of(self, headers, path):
        """the radio a browser may listen to: the one its address names, if
        the page asking is the website's own and the radio is an active
        account's; None otherwise. Nobody need be signed in"""
        if headers.get("origin") != self.settings.base_url:
            return None
        number = path.partition("?radio=")[2]
        if not number.isdigit():
            return None
        with self.store.open() as db:
            return db.execute(
                "select radios.* from radios join accounts on accounts.id = radios.account "
                "where radios.id = ? and accounts.status = 'active'",
                (int(number),)).fetchone()

    def has_room(self, radio, address):
        from_there = sum(1 for listeners in self.listeners.values()
                         for listener in listeners if self.listener_from.get(listener) == address)
        return (len(self.listeners.get(radio, ())) < LISTENERS_A_RADIO
                and from_there < LISTENERS_AN_ADDRESS)

    def owner_of(self, headers, path):
        """the radio a browser may work: the one its address names, if the
        browser is signed in to the website as that radio's owner and the
        page asking is the website's own; None otherwise"""
        if headers.get("origin") != self.settings.base_url:
            return None
        name = "__Host-sid" if self.settings.base_url.startswith("https://") else "sid"
        secret = ""
        for part in headers.get("cookie", "").split(";"):
            key, _, value = part.strip().partition("=")
            if key == name:
                secret = value
        account = self.service.session_account(secret)
        number = path.partition("?radio=")[2]
        if account is None or not number.isdigit():
            return None
        with self.store.open() as db:
            return db.execute(
                "select radios.*, accounts.callsign from radios join accounts "
                "on accounts.id = radios.account where radios.id = ? and radios.account = ?",
                (int(number), account["id"])).fetchone()

    async def read_message(self, reader, wait_s):
        """the next message of a browser's WebSocket: (True, text) or
        (False, bytes); None when it closes, says nothing in time, or sends
        what is too long"""
        try:
            head = await asyncio.wait_for(reader.readexactly(2), wait_s)
            length = head[1] & 0x7f
            if length == 126:
                length = struct.unpack(">H", await reader.readexactly(2))[0]
            elif length == 127:
                length = struct.unpack(">Q", await reader.readexactly(8))[0]
            if length > MESSAGE_LONGEST:
                return None
            mask = await reader.readexactly(4) if head[1] & 0x80 else bytes(4)
            body = bytes(byte ^ mask[at % 4]
                         for at, byte in enumerate(await reader.readexactly(length)))
        except (asyncio.TimeoutError, asyncio.IncompleteReadError, ConnectionError):
            return None
        if head[0] & 0x0f == 8:
            return None
        if head[0] & 0x0f == 1:
            return True, body.decode("utf-8", "replace")
        return False, body

    @staticmethod
    def text_message(text):
        body = text.encode()
        if len(body) < 126:
            return bytes([0x81, len(body)]) + body
        if len(body) < 65536:
            return bytes([0x81, 126]) + struct.pack(">H", len(body)) + body
        return bytes([0x81, 127]) + struct.pack(">Q", len(body)) + body

    async def meet_browser(self, reader, writer):
        """a browser's WebSocket, RFC 6455: its request is answered, and it
        then listens to a radio or works one, as its address says"""
        try:
            request = await asyncio.wait_for(reader.readuntil(b"\r\n\r\n"), HELLO_WAIT_S)
            lines = request.decode("latin-1").split("\r\n")
            path = (lines[0].split(" ") + ["", ""])[1]
            headers = {}
            for line in lines[1:]:
                name, _, value = line.partition(":")
                headers[name.strip().lower()] = value.strip()
            found = None
            if path.startswith("/listen?"):
                found = self.listener_of(headers, path)
            elif path.startswith("/work?"):
                found = self.owner_of(headers, path)
            key = headers.get("sec-websocket-key", "")
            if found is None or not key:
                writer.write(b"HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\n\r\n")
                await writer.drain()
                return
            accept = base64.b64encode(hashlib.sha1((key + WEBSOCKET_GUID).encode()).digest())
            writer.write(b"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
                         b"Connection: Upgrade\r\nSec-WebSocket-Accept: " + accept
                         + b"\r\n\r\n")
            if path.startswith("/work?"):
                await self.work(found, reader, writer,
                                lambda: self.owner_of(headers, path) is not None)
            else:
                await self.listen(found, headers.get("x-real-ip", ""), reader, writer,
                                  self.owner_of(headers, path) is not None)
        except (asyncio.TimeoutError, asyncio.IncompleteReadError, asyncio.LimitOverrunError,
                ConnectionError, IndexError):
            pass
        finally:
            writer.close()

    async def listen(self, found, address, reader, writer, is_owner=False):
        """a browser listening to a radio, until it closes. A radio whose
        owner has streaming switched off is listened to by its owner alone,
        who has to hear it to work it from afar"""
        if "streaming" not in self.allowed.get(found["id"], ALLOWED_OF_OLD) and not is_owner:
            writer.write(self.text_message("closed"))
            await writer.drain()
            return
        if is_owner:
            self.owners_listening.add(writer)
        if not self.has_room(found["id"], address):
            self.usage["turned away"] += 1
            self.say("a listener from %s is turned away from radio %d: no room" % (
                address, found["id"]))
            writer.write(self.text_message("full"))
            await writer.drain()
            return
        radio = found["id"]
        came = time.time()
        self.listener_from[writer] = address
        self.listeners.setdefault(radio, set()).add(writer)
        self.usage["came"] += 1
        self.service.tally("listen", address)
        self.usage["most"] = max(self.usage["most"], self.listening())
        self.say("a listener has come to radio %d from %s: %d listening" % (
            radio, address, len(self.listeners[radio])))
        try:
            writer.write(self.text_message("online" if radio in self.lines else "offline"))
            if radio in self.tuned:
                writer.write(self.text_message("tuned " + self.tuned[radio]))
            self.start_stream(radio)
            self.count_listeners(radio)
            # what the browser sends is read only to learn that it has closed
            while await self.read_message(reader, None) is not None:
                pass
        finally:
            self.listener_from.pop(writer, None)
            self.owners_listening.discard(writer)
            self.listeners[radio].discard(writer)
            self.say("a listener from %s has left radio %d after %d s: %d listening" % (
                address, radio, time.time() - came, len(self.listeners[radio])))
            self.count_listeners(radio)
            if not self.listeners[radio]:
                self.stop_stream(radio)

    def listening(self):
        return sum(len(listeners) for listeners in self.listeners.values())

    def count_listeners(self, radio):
        """how many are listening to a radio is kept with it, for the globe
        to say beside its callsign, and those listening are told"""
        listening = len(self.listeners.get(radio, ()))
        # and the grid squares they are in, as far as their addresses say,
        # for the globe's dots: "MK97:2,FN31:1"; ip_places.py says how rough
        # that is and why it is no finer
        squares = {}
        for listener in self.listeners.get(radio, ()):
            square = self.places.where(self.listener_from.get(listener, ""))
            if square is not None:
                squares[square] = squares.get(square, 0) + 1
        places = ",".join("%s:%d" % each for each in sorted(squares.items()))
        with self.store.open() as db:
            db.execute("update radios set listeners = ?, listener_places = ? where id = ?",
                       (listening, places, radio))
        self.tell_listeners(radio, "listening %d" % listening)

    async def tell_usage(self):
        """every USAGE_EVERY_S, if anything happened, a line of how much the
        service was used: who is listening, how many came and were turned
        away, how many packets of sound came from radios and went to
        listeners, and how many were kept from listeners too slow to take
        them"""
        while True:
            await asyncio.sleep(USAGE_EVERY_S)
            used = self.usage
            voiced = self.voip.usage
            if not (used["came"] or used["turned away"] or used["heard"] or used["decodes"]
                    or used["texts"]
                    or self.listening() or voiced["in"] or voiced["dropped"]):
                continue
            self.say("usage, last %d min: radios on line %d, listening now %d, most at once %d, "
                     "came %d, turned away %d, packets from radios %d, to listeners %d, "
                     "kept from slow listeners %d, speech packets %d, FT8 messages kept %d, "
                     "working a radio now %d; VoIP: on %d, overs %d, packets in %d, "
                     "relayed %d, dropped %d; words of text %d" % (
                         USAGE_EVERY_S // 60, len(self.lines), self.listening(), used["most"],
                         used["came"], used["turned away"], used["heard"], used["sent"],
                         used["kept back"], used["spoken"], used["decodes"],
                         sum(self.sessions.values()), len(self.voip.streams),
                         voiced["overs"], voiced["in"], voiced["out"], voiced["dropped"],
                         used["texts"]))
            self.voip.usage = dict.fromkeys(voiced, 0)
            self.usage = dict.fromkeys(used, 0)
            self.usage["most"] = self.listening()

    async def work(self, radio, reader, writer, is_still_owner=lambda: True):
        """the owner's browser working a radio: its lines to the radio and
        the radio's to it, until the page goes; then the radio is told to
        stop transmitting, in case it was"""
        name = accounts.radio_id(radio["callsign"], radio["suffix"])
        refusal = ""
        if radio["id"] not in self.lines:
            refusal = "offline"
        elif "remote" not in self.allowed.get(radio["id"], ALLOWED_OF_OLD):
            refusal = "closed"
        elif (not await self.take_over(radio["id"])
              or self.sessions.get(radio["id"], 0) >= CLIENTS_A_RADIO):
            refusal = "busy"
        streams = None
        let_go = asyncio.Event()
        if not refusal:
            self.sessions[radio["id"]] = self.sessions.get(radio["id"], 0) + 1
            self.holders[radio["id"]] = let_go
            streams = await self.open_session(radio["id"])
            if streams is None:
                self.sessions[radio["id"]] -= 1
                self.let_go_of(radio["id"], let_go)
                refusal = "offline"
        if refusal:
            writer.write(self.text_message("! " + refusal))
            await writer.drain()
            return
        radio_reader, radio_writer = streams
        writer.write(self.text_message("! connected " + name))
        self.say("the owner's browser is on %s" % name)

        async def from_the_radio():
            waiting = b""
            while True:
                data = await radio_reader.read(PIPE_BYTES)
                if not data:
                    return
                waiting += data
                whole, _, waiting = waiting.rpartition(b"\n")
                if whole:
                    writer.write(self.text_message(whole.decode("utf-8", "replace")))
                    await writer.drain()

        async def from_the_page():
            while True:
                message = await self.read_message(reader, PAGE_QUIET_S)
                if message is None:
                    return
                is_text, body = message
                if not is_text:
                    self.send_speech(radio["id"], body)
                elif body != ".":
                    radio_writer.write(body.encode() + b"\n")
                    await radio_writer.drain()

        ways = [asyncio.ensure_future(from_the_radio()), asyncio.ensure_future(from_the_page()),
                asyncio.ensure_future(self.until_revoked(is_still_owner)),
                asyncio.ensure_future(let_go.wait())]
        try:
            await asyncio.wait(ways, return_when=asyncio.FIRST_COMPLETED)
        finally:
            for way in ways:
                way.cancel()
            try:
                radio_writer.write(b"TX OFF\n")
                await asyncio.wait_for(radio_writer.drain(), 2)
            except (ConnectionError, asyncio.TimeoutError):
                pass
            radio_writer.close()
            if let_go.is_set():
                try:
                    writer.write(self.text_message("! taken"))
                    await asyncio.wait_for(writer.drain(), 2)
                except (ConnectionError, asyncio.TimeoutError):
                    pass
            self.sessions[radio["id"]] -= 1
            self.let_go_of(radio["id"], let_go)
            self.say("the owner's browser has left %s" % name)

    async def take_over(self, radio):
        """whoever works the radio now, a browser or the window, is let go,
        for the newest to come to have it; False if it has not gone within
        TAKE_OVER_WAIT_S"""
        holder = self.holders.get(radio)
        if holder is None:
            return True
        holder.set()
        self.say("radio %d is taken by a newer client" % radio)
        waited = 0.0
        while radio in self.holders:
            if waited >= TAKE_OVER_WAIT_S:
                return False
            await asyncio.sleep(0.05)
            waited += 0.05
        return True

    def let_go_of(self, radio, holder):
        if self.holders.get(radio) is holder:
            del self.holders[radio]

    def set_allowed(self, radio, allowed):
        """what a radio's owner allows of it from afar, as its daemon says:
        "remote", that the owner may work it through here, and "streaming",
        that anyone may listen to it. Whether it is streaming is kept with
        the radio, for the globe to show it grey when it is not; and when
        streaming stops, those listening who are not its owner are told so
        and let go"""
        if self.is_guest(radio):
            # a guest's sound is not streamed, its FT8 not kept
            allowed = allowed - {"streaming"}
        self.allowed[radio] = allowed
        if "text" in allowed:
            self.tell_radio(radio, "TIME %d" % int(time.time()))
        with self.store.open() as db:
            db.execute("update radios set streaming = ? where id = ?",
                       (1 if "streaming" in allowed else 0, radio))
        self.allow_voip(radio, "voip" in allowed)
        self.voip.allow(radio, allowed)
        self.set_visible(radio, "visible" in allowed or self.proto_of.get(radio, 1) < 2)
        if "streaming" in allowed:
            return
        for listener in list(self.listeners.get(radio, ())):
            if listener not in self.owners_listening:
                listener.write(self.text_message("closed"))
                listener.close()

    def take_versions(self, radio, words):
        """the protocol a radio speaks and its firmware, from ALLOWS,
        proto=2 fw=1796236975: the protocol is kept, 1 if it is not said,
        and both are said once a connection"""
        proto, firmware = 1, "-"
        for word in words:
            if ALLOWS_PROTO.match(word):
                proto = int(word[len("proto="):])
            elif ALLOWS_FIRMWARE.match(word):
                firmware = word[len("fw="):]
        was = self.speaks(radio)
        self.proto_of[radio] = proto
        if was < 2 <= self.speaks(radio):
            for room in self.rooms_of(radio):
                self.push_present(radio, room)
        if radio not in self.firmware_told:
            self.firmware_told.add(radio)
            self.say("%s firmware %s, protocol %d" % (
                self.name_of.get(radio, radio), firmware, proto))

    def speaks(self, radio):
        """the protocol this end speaks with a radio: the lower of the two"""
        return min(PROTOCOL_VERSION, self.proto_of.get(radio, 1))

    def refuse_unknown(self, radio, line, now):
        """a line this end does not know is answered, ERROR UNKNOWN and its
        first word, and the line is kept: the talkies of 5 December 2026,
        sending WATCH to a service that did not yet know it, were let go
        every few seconds when an unknown line closed it. Answered once a
        second at most, so that it cannot be made to flood"""
        told = self.unknown_told.get(radio)
        if told is not None and now - told < UNKNOWN_EVERY_S:
            return
        self.unknown_told[radio] = now
        self.tell_radio(radio, "ERROR UNKNOWN %s" % line.split(" ")[0][:40])

    # seen, and who is there

    def set_visible(self, radio, is_visible):
        """a radio made visible, or not: the globe has it or loses it, and
        those watching its callsign are told"""
        if (radio in self.visible) == is_visible:
            return
        if is_visible:
            self.visible.add(radio)
        else:
            self.visible.discard(radio)
        self.place_on_globe(radio)
        self.tell_watchers(self.callsign_of.get(radio, ""))
        for room in self.rooms_of(radio):
            self.room_changed(room)

    def whereabouts(self, radio):
        """where a visible radio is put on the globe: (latitude, longitude,
        the place's name), by the grid it said, its square's middle, or by
        the town of its address; None if neither says"""
        square = accounts.square_of(self.grids.get(radio, ""))
        if square is not None:
            return round(square["lat"], 1), round(square["lon"], 1), square["grid"]
        return self.towns.where(self.address_of.get(radio, ""))

    def place_on_globe(self, radio):
        """the globe's row for a radio, written afresh: there while it is on
        line and visible, gone when not. A visible radio that is nowhere is
        counted, with no place"""
        with self.store.open() as db:
            db.execute("delete from globe where radio = ?", (radio,))
            if radio not in self.visible or radio not in self.lines:
                return
            if not self.is_guest(radio) and self.proto_of.get(radio, 1) < 2:
                return
            where = self.whereabouts(radio)
            if where is None:
                db.execute("insert into globe (radio) values (?)", (radio,))
            else:
                db.execute("insert into globe (radio, lat, lon, place) values (?, ?, ?, ?)",
                           (radio,) + tuple(where))

    def is_online(self, callsign):
        """a callsign is on line while a radio or a guest of it is, visible"""
        return any(self.callsign_of.get(radio, "").upper() == callsign
                   for radio in self.visible if radio in self.lines)

    def tell_watchers(self, callsign):
        """those watching a callsign are told when it comes on line or goes,
        once each time"""
        callsign = callsign.upper()
        if not callsign:
            return
        is_online = self.is_online(callsign)
        if is_online == self.online_told.get(callsign, False):
            return
        if is_online:
            self.online_told[callsign] = True
        else:
            self.online_told.pop(callsign, None)
        # a radio of protocol 1 that asked is answered, but sent nothing unasked
        for watcher, watched in self.watching.items():
            if callsign in watched and self.speaks(watcher) >= 2:
                self.tell_radio(watcher, "ONLINE %s %d" % (callsign, is_online))

    def take_watch(self, radio, line):
        """WATCH <callsign> ...: those, in place of what was watched, each
        answered at once with ONLINE <callsign> 1 or 0"""
        found = WATCH_LINE.match(line)
        if found is None:
            self.tell_radio(radio, "ERROR WATCH expected: WATCH <callsign> ..., twenty at most")
            return
        watched = []
        for word in found.group(1).split():
            callsign = word.rstrip("?").upper()
            if callsign not in watched:
                watched.append(callsign)
        self.watching[radio] = watched
        for callsign in watched:
            self.tell_radio(radio, "ONLINE %s %d" % (callsign, self.is_online(callsign)))

    def present_line(self, room):
        """PRESENT <kHz> and the visible radios in that room by their names,
        and how many others are there"""
        members = self.voip.channels.get(room, ())
        named = sorted(member.name for member in members
                       if member.radio in self.visible)[:PRESENT_NAMED_MOST]
        line = " ".join(["PRESENT %d" % room] + named)
        if len(members) > len(named):
            line += " +%d" % (len(members) - len(named))
        return line

    def rooms_of(self, radio):
        stream = self.voip.streams.get(self.voip.stream_of.get(radio))
        return stream.rooms if stream is not None else frozenset()

    def room_changed(self, room):
        """who is in a room, or whether they are visible, has changed: each
        radio in it is told"""
        for member in list(self.voip.channels.get(room, ())):
            self.push_present(member.radio, room)

    def push_present(self, radio, room, is_asked=False):
        """a room's PRESENT, to a radio of protocol 2 in it, or that asked:
        now, or if one went in the last PRESENT_EVERY_S, once that second
        is up, as the room is then"""
        if self.speaks(radio) < 2 or (room not in self.rooms_of(radio) and not is_asked):
            return
        kept = (radio, room)
        if kept in self.present_due:
            return
        now = time.monotonic()
        sent = self.present_sent.get(kept)
        if sent is None or now - sent >= PRESENT_EVERY_S:
            self.send_present(radio, room, now)
            return
        self.present_due.add(kept)

        def when_due():
            if kept not in self.present_due:
                return
            self.present_due.discard(kept)
            if radio in self.lines and (is_asked or room in self.rooms_of(radio)):
                self.send_present(radio, room, time.monotonic())

        asyncio.get_running_loop().call_later(PRESENT_EVERY_S - (now - sent), when_due)

    def send_present(self, radio, room, now):
        self.present_sent[(radio, room)] = now
        self.tell_radio(radio, self.present_line(room))

    def ask_present(self, radio, line):
        """PRESENT <kHz> from a radio: nothing needs it, the rooms being
        told unasked, and it is sent the room's as a change would be"""
        found = PRESENT_LINE.match(line)
        if found is None or not 1 <= int(found.group(1)) <= 999999:
            self.tell_radio(radio, "ERROR PRESENT expected: PRESENT <kHz>")
            return
        self.push_present(radio, int(found.group(1)), True)

    # the repeater, voip.py

    def allow_voip(self, radio, is_allowed):
        """a radio whose owner has VOIP online is given a stream for it,
        an id and a nonce its keys are made of, as its sound is; one whose
        owner has it offline is let go of"""
        if not is_allowed:
            if radio in self.voip.stream_of:
                self.voip.close(radio)
                self.say("radio %d has gone off VoIP" % radio)
            return
        if radio in self.voip.stream_of or radio not in self.lines:
            return
        stream = secrets.token_bytes(voip.STREAM_ID_BYTES)
        nonce = secrets.token_hex(16)
        self.voip.open(radio, stream, self.callsign_of[radio], self.cookie_keys[radio], nonce,
                       self.name_of[radio])
        self.say("radio %d is on VoIP" % radio)
        self.tell_radio(radio, "VOIP STREAM %s %s" % (stream.hex(), nonce))

    # text, a word at a time

    def take_text(self, radio, line, now):
        """a word a radio sends, TEXT <callsign or kHz> <wpm> <word>: passed
        to each radio that takes text and is that callsign, or is in that
        room, but the one that sent it, as TEXT <from> <to> <wpm> <word>;
        the sender is told how many it went to, TEXT SENT <n>. Nothing of
        it is kept"""
        found = TEXT_LINE.match(line)
        if "text" not in self.allowed.get(radio, ()):
            return
        if found is None or not TEXT_WPM_LEAST <= int(found.group(2)) <= TEXT_WPM_MOST:
            self.tell_radio(radio, "ERROR TEXT expected: TEXT <callsign or kHz> <wpm %d to %d> <word>"
                            % (TEXT_WPM_LEAST, TEXT_WPM_MOST))
            return
        tokens, at = self.text_tokens.get(radio, (TEXT_BURST, now))
        tokens = min(TEXT_BURST, tokens + (now - at) * TEXT_A_SECOND)
        if tokens < 1:
            self.text_tokens[radio] = (tokens, now)
            self.tell_radio(radio, "ERROR TEXT too fast")
            return
        self.text_tokens[radio] = (tokens - 1, now)
        to, wpm, word = found.groups()
        if to.isdigit():
            members = self.voip.channels.get(int(to), ())
            them = {member.radio for member in members}
        else:
            them = {each for each, callsign in self.callsign_of.items()
                    if callsign and callsign.upper() == to.upper()}
        them = [each for each in them
                if each != radio and "text" in self.allowed.get(each, ()) and each in self.lines]
        for each in them:
            self.tell_radio(each, "TEXT %s %s %s %s" % (self.name_of[radio], to, wpm, word))
        self.usage["texts"] += 1
        self.tell_radio(radio, "TEXT SENT %d" % len(them))

    def tell_radio(self, radio, text):
        line = self.lines.get(radio)
        if line is not None:
            line.write((text + "\n").encode())

    def send_voip(self, packet, address):
        if self.sound_port is not None:
            self.sound_port.sendto(packet, address)

    async def sweep_voip(self):
        while True:
            await asyncio.sleep(VOIP_SWEEP_S)
            self.voip.sweep(time.monotonic())

    def is_still_the_radio(self, device):
        """whether a radio on line would still be let in: it has not been
        removed on the website, given a new cookie there, nor had its
        owner's account suspended"""
        with self.store.open() as db:
            now = db.execute(
                "select radios.cookie from radios join accounts on accounts.id = radios.account "
                "where radios.id = ? and accounts.status = 'active'", (device["id"],)).fetchone()
        return now is not None and now[0] == device["cookie"]

    def take_decode(self, radio, line):
        """a message a radio has copied in FT8, "DECODE 14074000
        043015|-12|1797|CQ VU2ESE MK97", waits to be kept, unless it is not
        one or is one this radio has said before: a daemon that loses its
        radio program and finds it again is told the last messages over
        again"""
        found = DECODE_LINE.match(line)
        if found is None:
            return
        hz, sent, strength, pitch, text = found.groups()
        said = self.decodes_said.setdefault(radio, collections.OrderedDict())
        mark = (sent, pitch, text)
        if mark in said:
            return
        said[mark] = True
        if len(said) > DECODES_REMEMBERED:
            said.popitem(last=False)
        self.decodes_waiting.append((radio, int(time.time()), int(hz), sent,
                                     None if strength == "TX" else int(strength),
                                     int(pitch), text))
        self.usage["decodes"] += 1

    async def keep_decodes(self):
        """every DECODES_KEPT_EVERY_S what radios have copied since is put
        in the file, all at once: a radio copies a couple of dozen at a
        stroke, and each put by itself would open and close the file as
        often"""
        while True:
            await asyncio.sleep(DECODES_KEPT_EVERY_S)
            waiting, self.decodes_waiting = self.decodes_waiting, []
            try:
                self.decodes.add(waiting)
            except Exception as failed:
                self.say("what the radios copied could not be kept: %s" % failed)

    def keep_the_grid(self, radio, said):
        """a grid locator of four or six characters is kept with the radio,
        written as it is by custom, MK97fk; none at all clears it; anything
        else is let pass and what was kept stays. A guest's is kept here,
        while it is on line, for the globe, and never written down"""
        grid = said.strip().upper()
        if grid and not accounts.GRID_FORM.match(grid):
            return
        self.grids[radio] = grid
        if not self.is_guest(radio):
            with self.store.open() as db:
                db.execute("update radios set grid = ? where id = ?",
                           (grid[:4] + grid[4:].lower(), radio))
        if radio in self.visible:
            self.place_on_globe(radio)

    async def open_session(self, radio):
        """a connection to the radio program of a radio that is on line, by
        way of its daemon; None if it does not come"""
        line = self.lines.get(radio)
        if line is None or self.sessions.get(radio, 0) >= SESSIONS_A_RADIO:
            return None
        token = secrets.token_hex(16)
        arrives = asyncio.get_running_loop().create_future()
        self.awaited[token] = (radio, arrives)
        try:
            line.write(("SESSION %s\n" % token).encode())
            return await asyncio.wait_for(arrives, SESSION_WAIT_S)
        except (asyncio.TimeoutError, ConnectionError):
            return None
        finally:
            del self.awaited[token]

    async def keep_a_copy(self, radio):
        """the radio's settings and its logbook, read as a client reads them"""
        streams = await self.open_session(radio)
        if streams is None:
            return
        reader, writer = streams
        controls = {}
        log = []
        try:
            await asyncio.wait_for(self.read_a_copy(reader, writer, controls, log),
                                   COPY_MOST_S)
        except (asyncio.TimeoutError, ConnectionError, ValueError, IndexError):
            pass
        finally:
            writer.close()
        if not controls:
            return
        # the radio's key is not kept here, nor shown on the website
        controls.pop("RADIO_KEY", None)
        with self.store.open() as db:
            db.execute("insert or replace into snapshots (radio, taken, controls, log) "
                       "values (?, ?, ?, ?)",
                       (radio, accounts.now(), "\n".join(
                           "%s %s" % pair for pair in controls.items()), "\n".join(log)))

    async def read_a_copy(self, reader, writer, controls, log):
        """A radio is never quiet: its meter's reading changes five times a
        second and each change is told. So the values it tells a client as
        it connects are not known to have ended by a pause. They are taken
        for VALUES_S from the first, which is many times longer than they
        take to come, and of a control told more than once the last value
        is kept. The log is asked for after that, and has its own end: the
        line before it says how many entries are coming."""
        line = await self.read_line(reader, FIRST_LINE_WAIT_S)
        ends = time.monotonic() + VALUES_S
        while line and time.monotonic() < ends:
            name, _, value = line.partition(" ")
            if CONTROL_LINE.match(line) and name not in NOT_CONTROLS:
                controls[name] = value[:LINE_LONGEST]
            line = await self.read_line(reader, VALUES_S)
        writer.write(b"log\n")
        await writer.drain()
        coming = None
        while coming is None or len(log) < coming:
            line = await self.read_line(reader, LOG_WAIT_S)
            if not line:
                return
            if line.startswith("LOG_LIST "):
                coming = int(line.split()[1])
            elif line.startswith("LOG ") and coming is not None:
                log.append(line[4:][:LINE_LONGEST])

    # a client

    async def join(self, radio, reader, writer):
        name = accounts.radio_id(radio["callsign"], radio["suffix"])
        if radio["id"] not in self.lines:
            writer.write(b"ERROR connect that radio is not on line\n")
            return
        if "remote" not in self.allowed.get(radio["id"], ALLOWED_OF_OLD):
            writer.write(b"ERROR connect remote operation is switched off at that radio\n")
            return
        if (not await self.take_over(radio["id"])
                or self.sessions.get(radio["id"], 0) >= CLIENTS_A_RADIO):
            writer.write(b"ERROR connect that radio is being worked by another client\n")
            return
        let_go = asyncio.Event()
        self.holders[radio["id"]] = let_go
        streams = await self.open_session(radio["id"])
        if streams is None:
            self.let_go_of(radio["id"], let_go)
            writer.write(b"ERROR connect the radio did not answer\n")
            return
        radio_reader, radio_writer = streams
        writer.write(("CONNECTED %s\n" % name).encode())
        self.sessions[radio["id"]] = self.sessions.get(radio["id"], 0) + 1
        self.say("a client is on %s" % name)
        # the owner's password changed, the radio removed or the account
        # suspended, and the client is let go
        def has_the_password():
            with self.store.open() as db:
                now = db.execute("select accounts.client_key from radios join accounts on "
                                 "accounts.id = radios.account where radios.id = ? and "
                                 "accounts.status = 'active'", (radio["id"],)).fetchone()
            return now is not None and now[0] == radio["client_key"]
        ways = [asyncio.ensure_future(self.pass_on(reader, radio_writer)),
                asyncio.ensure_future(self.pass_on(radio_reader, writer)),
                asyncio.ensure_future(self.until_revoked(has_the_password)),
                asyncio.ensure_future(let_go.wait())]
        try:
            await asyncio.wait(ways, return_when=asyncio.FIRST_COMPLETED)
        finally:
            for way in ways:
                way.cancel()
            radio_writer.close()
            self.sessions[radio["id"]] -= 1
            self.let_go_of(radio["id"], let_go)
            self.say("a client has left %s" % name)

    async def until_revoked(self, is_still_good, then=lambda: None):
        """comes back when what let someone in no longer would: the radio's
        owner's password has been changed, which
        signs every browser out. The author's way of shutting someone out
        of a radio is to change the password; this makes that take hold of
        one who is already in, within REVOKED_LOOK_S, and not only of the
        next to come. So too for a radio: one removed on the website, or
        given a new cookie there, or whose owner is suspended, is let go"""
        while True:
            await asyncio.sleep(REVOKED_LOOK_S)
            if not is_still_good():
                then()
                return

    async def pass_on(self, reader, writer):
        try:
            while True:
                data = await reader.read(PIPE_BYTES)
                if not data:
                    return
                writer.write(data)
                await writer.drain()
        except ConnectionError:
            return

    async def serve(self, host, port, web_host="127.0.0.1", web_port=0):
        """the TCP port radios and clients come to, the UDP port of the same
        number that radios send their sound to, and the port nginx brings
        browsers' WebSockets to"""
        server = await asyncio.start_server(self.meet, host, port, limit=LINE_LONGEST * 4)
        port = server.sockets[0].getsockname()[1]
        remote = self

        class Sound(asyncio.DatagramProtocol):
            def datagram_received(self, data, address):
                if len(data) in voip.CODEC_OF_LENGTH:
                    remote.voip.take(data, address, time.monotonic())
                elif len(data) == voip.RECEIPT_BYTES:
                    remote.voip.take_receipt(data, address, time.monotonic())
                else:
                    remote.take_packet(data, address)

        self.sound_port, _ = await asyncio.get_running_loop().create_datagram_endpoint(
            Sound, local_addr=(host, port))
        self.web = await asyncio.start_server(self.meet_browser, web_host, web_port,
                                              limit=REQUEST_LONGEST)
        self.usage_teller = asyncio.ensure_future(self.tell_usage())
        self.decodes_keeper = asyncio.ensure_future(self.keep_decodes())
        self.voip_sweeper = asyncio.ensure_future(self.sweep_voip())
        self.say("listening on %s:%d, and for browsers on %s:%d" % (
            host, port, web_host, self.web.sockets[0].getsockname()[1]))
        return server


def main(argv):
    parser = argparse.ArgumentParser(description="where radios and their owners' clients meet")
    parser.add_argument("--settings", default=os.environ.get("ACCOUNTS_SETTINGS"))
    args = parser.parse_args(argv)
    settings = accounts.Settings(args.settings)

    async def run():
        server = await Remote(settings).serve(settings.remote_host, settings.remote_port,
                                              settings.listen_host, settings.listen_port)
        async with server:
            await server.serve_forever()

    asyncio.run(run())
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
