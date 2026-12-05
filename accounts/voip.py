# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Ashhar Farhan
"""
voip.py — the repeater of my.sbitx.net: speech from one radio relayed to
the others tuned to the same frequency.

WHAT THE AUTHOR ASKED FOR

The dial is the room. A radio whose owner has VOIP online is in the
channel of its dial, the frequency rounded to the nearest kilohertz, and
hears whoever speaks there; its owner speaks by putting the radio in the
mode VOIP and pressing PTT, which then sends to the internet and never
keys the transmitter. The first to speak holds the channel, for a minute
at most. The speaker is named by the callsign of the account the radio
belongs to, written in here and never taken from the radio; how many
radios are in a channel is said to each, as a count, and who they are is
not: "that's the nature of ham radio: you have no idea who is listening".

NOT A TRAFFIC AMPLIFIER

A repeater sends many packets for each it is sent, and a UDP packet's
return address can be forged. The author's words: "as the media repeater
at my.sbitx.net is a traffic amplifier, it is vital that we have some way
to throttle and also authenticate the device/user". So, as he agreed on
15 October 2026:

  - Nothing is sent back to where a packet came from. Speech goes only to
    radios that hold a signed-in connection to remote.py, at the address
    their own tagged packets come from. A packet whose tag is wrong is
    dropped and answered by nothing at all, so a forged one gains nothing.
  - A radio may send PACKETS_A_SECOND, the rate of twenty milliseconds of
    speech, with BURST over it for the internet's unevenness; more is
    dropped.
  - A channel has one speaker at a time. A radio that begins to speak
    while another speaks breaks in and takes the channel, the author's
    wish of 11 November 2026: "when i speak while someone else is already
    speaking, it should switch to tx". The one broken in on is told BUSY
    with the other's callsign, and takes it back by beginning again. There
    is no other gate: no wait after an over and no limit to one, the
    author's wish of 13 November 2026, "this busy/gating at the repeater
    is more of a pain than a feature, turn it off: when a user starts to
    transmit, let that user continue even after a break". A channel holds
    CHANNEL_MOST radios.
  - All channels together are sent no more than the service's ceiling, a
    setting, voip_packets_a_second; an over that would take the service
    past it is refused.
  - Every over is said, with its callsign, channel, length and how many
    heard it. Someone who abuses the rest is suspended by customer
    service, which stops all of an account's radios at once.

THE PACKET

The same, 196 bytes, each way:

     0   8   the stream's id
     8   1   kind: 0 a radio saying where it is tuned, 3 speech
     9   1   codec: 0 mu-law, 8000 a second, 20 ms
    10  10   callsign, with noughts after it; from here, the speaker's
    20   4   the dial's frequency in Hz, the more significant byte first
    24   4   the packet's number, likewise
    28 160   sound
   188   8   tag

The tag is the first eight bytes of HMAC-SHA256 of all before it. A
radio's stream has two keys, made from the stretched cookie and a nonce
that remote.py sends it, as the radio's sound's are, and never sent: one
for what the radio sends, of the words "zbitx-voip-up-1", and one for what
is sent to it, "zbitx-voip-down-1", so that a radio's own packet, copied
on its way, cannot be sent back to it as another's. A packet numbered at
or behind the last taken is dropped.

A CALL BY CALLSIGN

The frequency also carries a callsign, for speech to one account and not
a room. From CALL_BASE, 2^32 less 37^6, up, it is a callsign of up to six
letters and figures read as a number in base 37: a blank 0, the figures 1
to 10, the letters 11 to 36. Every frequency below 1.729 GHz is as it was,
and no two callsigns are the same number. Speech so addressed goes to the
radios of the account with that callsign, wherever they are tuned, and to
no other; the number is sent on as it came, so the radio hearing it knows
it for a call to itself, and answers by calling the speaker's callsign
back. A call has a floor of its own, by the callsign called, as a channel
has, with the same breaking in; one to an account with no radio online is
told VOIP BUSY <callsign> OFF. A packet of kind 0 with a call in it keeps
the radio's address and its time, and does not move it from its channel.
The talkie's voip_packet.c does the same reckoning.

A RECEIPT

The wifitalkie's way of knowing that it is heard: a listener sends the
speaker a receipt, a packet of RECEIPT_BYTES, 44, every two seconds of an
over and as it ends. It is the same head, kind 5, with eight bytes of
report where the sound would be, then the tag:

     0   8   the stream's id
     8  20   the head: kind 5, codec 0, callsign, frequency, number
    28   2   speech packets heard in the window, the more significant first
    30   2   the window, in milliseconds, likewise
    32   4   noughts, kept for later
    36   8   tag

Its frequency is the speaker's callsign, as a call's is, and it goes to
that account's radios alone, the listener's callsign written in and
numbered afresh, as speech is; it takes no floor. The numbers it has from
the listener are in turn with the listener's other packets, and the
tokens are the same. Radios of before, and the sBitx's daemon, never see
one: a packet of any other length than theirs is dropped by them.

LISTENING TO MORE ROOMS

The author's wish of 2 December 2026, for the wifitalkie: to hear three
channels at once, F1, F2 and F3, besides calls to itself. A packet of
kind 0 has no sound, so the radio puts there the frequencies it listens
to besides its dial, LISTEN_MOST of them at most, each in four bytes, the
more significant first, in Hz, and noughts after; all noughts, as the
sBitx's daemon and the radios of before send, is none. Being in the packet
that is sent every quarter of a minute, the list is had again after the
service restarts, with nothing kept for it, and it is signed as the rest
is. The author chose it over a line on the connection on 2 December 2026.

The radio is in each of those channels as it is in its dial's: it hears
whoever speaks there, is counted in their VOIP ROOM, and is sent their
text. It speaks only on its dial's. The frequency in a packet it is sent
is the speaker's, so it knows which room it came from; two rooms speaking
at once both come, and it chooses. A call in a packet of kind 0 changes
nothing of it.

GSM, FOR MOBILE DATA

The author's design of 2 December 2026: speech as GSM 06.10, codec 1, ten
frames of 33 bytes and 200 ms to a packet of GSM_PACKET_BYTES, 366, five a
second, about 15 kbit/s where mu-law's is 78, so that a talkie on mobile
data keeps up. A radio that says "gsm" among what it allows, allow(), is
sent GSM as it came; one that does not, the sBitx's daemon and the radios
of before, is sent each GSM packet decoded, gsm.py, as ten of mu-law, from
a decoder of the speaker's own, begun afresh with each over. mu-law is
sent as it came to all. The tokens, the over's count and its lateness are
reckoned in frames of 20 ms, so that a GSM packet is ten of them.

The ten of mu-law are sent twenty milliseconds apart, and each packet's
after the last of the packet before, not all at once: the sBitx begins to
play once 120 ms is waiting and cuts back what passes 400 ms, so ten at
once every 200 ms played dry before each next and was heard to jitter, the
author's ear of 3 December 2026. Paced, the sBitx's 120 ms rides over a
GSM packet that comes late, and two that come together are spread out. A
pacing more than PACED_MOST_S ahead begins again from now, so that the
delay cannot grow. later(), from remote.py, is the event loop's timer.

PRIVATE

Reserved in the protocol and not yet used, the author's of 2 December
2026: the codec's top bit, PRIVATE, says that the sound is encrypted by
the talkies, end to end, with a passphrase the service never knows. Codec
0x81 is private GSM, in a packet of PRIVATE_PACKET_BYTES, 382: an eight
byte nonce, the ten frames encrypted, an eight byte seal. It is passed on
unopened, never decoded, and only to radios that say "private" among what
they allow, never an sBitx, whose speech may go on the air.

A WBITX AS A GUEST

A wBitx with no account, remote.py's guest, the author's of 5 December
2026, is a stream like any other, with two names: the callsign it claims,
VU2ESE, by which a call reaches it as it reaches an account's radios, or
none, and then it cannot be called; and the name it is shown by, VU2ESE?
or ANON-7F3A, which is written into the packets it speaks and the
receipts it sends, and said when it breaks in. An account's radio has its
callsign for both.

A radio sends kind 0 every quarter of a minute and when its dial moves:
that keeps it in its channel, keeps its home router's way in open, and
says where it is tuned. One not heard from for GONE_AFTER_S is let go.
The kinds 1, 2 and 4 are the radio's own, rtp_microphone.h has them, and
are not taken here; 5 is the receipt.

This file does the deciding and knows nothing of sockets: remote.py gives
it each packet and the times, and it says what to send where, by the two
functions it is made with. test_voip.py tries it with a clock of its own.
"""

import hashlib
import hmac
import struct

import gsm

STREAM_ID_BYTES = 8
CALLSIGN_BYTES = 10
SOUND_BYTES = 160
TAG_BYTES = 8
HEAD = ">BB10sII"
HEAD_BYTES = struct.calcsize(HEAD)
PACKET_BYTES = STREAM_ID_BYTES + HEAD_BYTES + SOUND_BYTES + TAG_BYTES
REPORT_BYTES = 8
RECEIPT_BYTES = STREAM_ID_BYTES + HEAD_BYTES + REPORT_BYTES + TAG_BYTES
KIND_TUNED = 0
KIND_SPEECH = 3
KIND_RECEIPT = 5
CODEC_MULAW = 0
PACKETS_A_SECOND = 50
# frames of 20 ms a radio may send at once over its rate, for the
# internet's unevenness; four GSM packets bunched by mobile data
BURST = 40
CODEC_GSM = 1
# the codec's top bit: the sound is encrypted by the talkies
PRIVATE = 0x80
GSM_FRAMES = 10
GSM_SOUND_BYTES = GSM_FRAMES * gsm.FRAME_BYTES
GSM_PACKET_BYTES = STREAM_ID_BYTES + HEAD_BYTES + GSM_SOUND_BYTES + TAG_BYTES
NONCE_BYTES = 8
SEAL_BYTES = 8
PRIVATE_PACKET_BYTES = GSM_PACKET_BYTES + NONCE_BYTES + SEAL_BYTES
# the codecs a packet of speech may have, by its length, and its frames
CODEC_OF_LENGTH = {PACKET_BYTES: CODEC_MULAW, GSM_PACKET_BYTES: CODEC_GSM,
                   PRIVATE_PACKET_BYTES: CODEC_GSM | PRIVATE}
FRAMES_OF_CODEC = {CODEC_MULAW: 1, CODEC_GSM: GSM_FRAMES, CODEC_GSM | PRIVATE: GSM_FRAMES}
FRAME_S = 0.02
# how far ahead of now the decoded frames may be paced
PACED_MOST_S = 0.6
# a gap this long in a radio's speech ends its over
OVER_GAP_S = 1.0
CHANNEL_MOST = 50
GONE_AFTER_S = 45
AHEAD_MOST = 3000
# told a radio of its speech being dropped no oftener than this
BUSY_EVERY_S = 1.0
HZ_A_CHANNEL = 1000
# a packet that comes this long after the one before it is counted late
LATE_S = 0.1
CALL_LETTERS = 6
CALL_RADIX = 37
CALL_BASE = (1 << 32) - CALL_RADIX ** CALL_LETTERS
CALL_ALPHABET = " 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"
# the most rooms a radio listens to besides its dial's
LISTEN_MOST = 3


def channel_of(hz):
    """the dial rounded to the nearest kilohertz, in kilohertz"""
    return (hz + HZ_A_CHANNEL // 2) // HZ_A_CHANNEL


def call_hz(callsign):
    """the frequency that calls a callsign, or None if it cannot be called;
    what follows a '-', a radio's name, is not part of it"""
    callsign = callsign.split("-")[0].upper()
    if not 0 < len(callsign) <= CALL_LETTERS or not callsign.isalnum() or not callsign.isascii():
        return None
    value = 0
    for letter in callsign.ljust(CALL_LETTERS):
        value = value * CALL_RADIX + CALL_ALPHABET.index(letter)
    return CALL_BASE + value


def callsign_of_call(hz):
    """the callsign a frequency from CALL_BASE up calls"""
    value = hz - CALL_BASE
    letters = []
    for _ in range(CALL_LETTERS):
        value, digit = divmod(value, CALL_RADIX)
        letters.append(CALL_ALPHABET[digit])
    return "".join(reversed(letters)).rstrip()


def key_for(words, cookie_key, nonce):
    return hmac.new(cookie_key.encode(), (words + " " + nonce).encode(),
                    hashlib.sha256).hexdigest().encode()


def tag_of(key, body):
    return hmac.new(key, body, hashlib.sha256).digest()[:TAG_BYTES]


def packet(stream_id, key, kind, callsign, hz, number, sound=bytes(SOUND_BYTES),
           codec=CODEC_MULAW):
    body = stream_id + struct.pack(HEAD, kind, codec,
                                   callsign.encode()[:CALLSIGN_BYTES], hz, number) + sound
    return body + tag_of(key, body)


class Stream:
    """a radio that has VOIP online: its keys, its account's callsign, or
    a guest's, which calls reach it by, the name it is shown by, the
    address its packets come from, its channel, and how it has been
    speaking"""

    def __init__(self, radio, stream_id, callsign, cookie_key, nonce, name=None):
        self.radio = radio
        self.id = stream_id
        self.callsign = callsign
        self.name = callsign if name is None else name
        self.up_key = key_for("zbitx-voip-up-1", cookie_key, nonce)
        self.down_key = key_for("zbitx-voip-down-1", cookie_key, nonce)
        self.address = None
        self.heard_at = None
        self.last = None
        self.channel = None
        # the channels it listens to besides its dial's, from its packets of kind 0
        self.listening = frozenset()
        # the channels it is in: its dial's and those, while it is heard from
        self.rooms = frozenset()
        self.sent = 0
        self.tokens = BURST
        self.tokens_at = None
        # this radio's run of speech: when its PTT went down, and its last
        # packet
        self.run_began = None
        self.last_speech = None
        self.busy_told_at = None
        # what it says it takes, besides mu-law: "gsm", "private"
        self.takes = frozenset()
        # its GSM decoded for those that take only mu-law, begun with each over,
        # and when the last of its frames so decoded is to be sent
        self.decoder = None
        self.paced_until = None


class Floor:
    def __init__(self, stream, now):
        self.stream = stream
        self.began = now
        self.heard_by = 0
        # how the speaker's packets came: how many, and the gaps between
        # them, which the log says at the end of the over. The author heard
        # the zbitx's speech pumping at the sbitx on 16 October 2026, and
        # the other way not; this says whether the packets came late
        self.packets = 0
        self.last_at = now
        self.longest_gap = 0.0
        self.late = 0


class Voip:
    def __init__(self, send, tell, ceiling, say=lambda text: None, later=None):
        """send(packet, address) puts a packet on the wire; tell(radio,
        line) says a line on a radio's connection; ceiling is the most
        packets a second sent by all channels together; later(seconds,
        function) calls it that much later, for decoded GSM's pacing"""
        self.later = later
        self.send = send
        self.tell = tell
        self.say = say
        self.ceiling = ceiling
        self.streams = {}    # a stream's id -> its Stream
        self.stream_of = {}  # a radio's id -> its stream's id
        self.channels = {}   # a channel -> the streams in it
        # a channel, or a callsign called, -> its Floor, while someone speaks
        self.floors = {}
        self.usage = dict.fromkeys(("in", "out", "dropped", "overs", "receipts"), 0)
        self.is_gsm_missing_said = False
        # told of a room whose radios have changed, for remote.py's PRESENT
        self.rooms_changed = lambda channel: None

    # a radio's VOIP going online and offline, from remote.py

    def open(self, radio, stream_id, callsign, cookie_key, nonce, name=None):
        self.close(radio)
        stream = Stream(radio, stream_id, callsign, cookie_key, nonce, name)
        self.streams[stream_id] = stream
        self.stream_of[radio] = stream_id
        return stream

    def close(self, radio):
        stream = self.streams.pop(self.stream_of.pop(radio, None), None)
        if stream is not None:
            self.leave(stream, None)

    def allow(self, radio, words):
        """what a radio takes besides mu-law, from what it allows"""
        stream = self.streams.get(self.stream_of.get(radio))
        if stream is not None:
            stream.takes = frozenset(words) & {"gsm", "private"}

    @staticmethod
    def listened(sound):
        """the channels a packet of kind 0 says its radio listens to"""
        heard = struct.unpack(">%dI" % LISTEN_MOST, sound[:4 * LISTEN_MOST])
        return frozenset(channel_of(hz) for hz in heard if 0 < hz < CALL_BASE)

    # channels

    def join(self, stream, channel, now):
        if stream.channel == channel:
            return True
        if channel not in stream.rooms and len(self.channels.get(channel, ())) >= CHANNEL_MOST:
            self.leave(stream, now)
            self.busy(stream, "channel full", now)
            return False
        self.end_floor(stream, now)
        stream.channel = channel
        self.place(stream, now)
        return True

    def leave(self, stream, now):
        if stream.channel is None:
            return
        self.end_floor(stream, now)
        stream.channel = None
        self.place(stream, now)

    def end_floor(self, stream, now):
        """the over a radio holds in its dial's channel ended, as it leaves it"""
        floor = self.floors.get(stream.channel)
        if floor is not None and floor.stream is stream:
            self.end_over(stream.channel, stream.last_speech if now is None else now)

    def place(self, stream, now):
        """the radio put in the channels it should be in, its dial's and
        those it listens to, while it is in one; each channel it comes into
        or goes from is told its count"""
        wanted = set()
        if stream.channel is not None:
            wanted = {stream.channel}
            for channel in sorted(stream.listening - {stream.channel}):
                if channel in stream.rooms or len(self.channels.get(channel, ())) < CHANNEL_MOST:
                    wanted.add(channel)
                else:
                    self.busy(stream, "channel full", now)
        wanted = frozenset(wanted)
        gone, come = stream.rooms - wanted, wanted - stream.rooms
        stream.rooms = wanted
        for channel in gone:
            members = self.channels.get(channel, set())
            members.discard(stream)
            if members:
                self.count(channel)
            else:
                self.channels.pop(channel, None)
        for channel in come:
            self.channels.setdefault(channel, set()).add(stream)
            self.count(channel)

    def count(self, channel):
        members = self.channels.get(channel, ())
        for member in members:
            self.tell(member.radio, "VOIP ROOM %d %d" % (channel, len(members)))
        self.rooms_changed(channel)

    # a packet

    def take(self, data, address, now):
        """a packet of PACKET_BYTES, or of speech in GSM, from the UDP port:
        dropped, without a word to where it came from, unless it is a
        stream's, its tag is right, its number is ahead and its codec is
        its length's"""
        stream = self.streams.get(data[:STREAM_ID_BYTES])
        if stream is None:
            return
        if not hmac.compare_digest(tag_of(stream.up_key, data[:-TAG_BYTES]),
                                   data[-TAG_BYTES:]):
            return
        kind, codec, _, hz, number = struct.unpack(
            HEAD, data[STREAM_ID_BYTES:STREAM_ID_BYTES + HEAD_BYTES])
        if stream.last is not None and not 0 < (number - stream.last) % (1 << 32) < AHEAD_MOST:
            return
        if kind not in (KIND_TUNED, KIND_SPEECH) or codec != CODEC_OF_LENGTH.get(len(data)):
            return
        if kind == KIND_TUNED and codec != CODEC_MULAW:
            return
        stream.last = number
        if not self.has_tokens(stream, now, FRAMES_OF_CODEC[codec]):
            self.usage["dropped"] += 1
            return
        stream.address = address
        stream.heard_at = now
        if hz >= CALL_BASE:
            if kind == KIND_SPEECH:
                self.usage["in"] += 1
                self.call(stream, hz, data[STREAM_ID_BYTES + HEAD_BYTES:-TAG_BYTES], now, codec)
            return
        if not self.join(stream, channel_of(hz), now):
            return
        if kind == KIND_TUNED:
            listening = self.listened(data[STREAM_ID_BYTES + HEAD_BYTES:-TAG_BYTES])
            if listening != stream.listening:
                stream.listening = listening
                self.place(stream, now)
        if kind == KIND_SPEECH:
            self.usage["in"] += 1
            self.speech(stream, hz, data[STREAM_ID_BYTES + HEAD_BYTES:-TAG_BYTES], now,
                        codec=codec)

    def take_receipt(self, data, address, now):
        """a receipt of RECEIPT_BYTES: checked as a packet is, then sent on
        to the account it calls, with the listener's callsign"""
        stream = self.streams.get(data[:STREAM_ID_BYTES])
        if stream is None:
            return
        if not hmac.compare_digest(tag_of(stream.up_key, data[:-TAG_BYTES]),
                                   data[-TAG_BYTES:]):
            return
        kind, codec, _, hz, number = struct.unpack(
            HEAD, data[STREAM_ID_BYTES:STREAM_ID_BYTES + HEAD_BYTES])
        if stream.last is not None and not 0 < (number - stream.last) % (1 << 32) < AHEAD_MOST:
            return
        if kind != KIND_RECEIPT or codec != CODEC_MULAW or hz < CALL_BASE:
            return
        stream.last = number
        if not self.has_tokens(stream, now):
            self.usage["dropped"] += 1
            return
        stream.address = address
        stream.heard_at = now
        report = data[STREAM_ID_BYTES + HEAD_BYTES:-TAG_BYTES]
        for member in self.audience(callsign_of_call(hz)):
            if member is stream or member.address is None:
                continue
            member.sent = (member.sent + 1) % (1 << 32)
            self.send(packet(member.id, member.down_key, KIND_RECEIPT, stream.name, hz,
                             member.sent, report), member.address)
            self.usage["receipts"] += 1

    def has_tokens(self, stream, now, frames=1):
        if stream.tokens_at is not None:
            stream.tokens = min(BURST, stream.tokens
                                + (now - stream.tokens_at) * PACKETS_A_SECOND)
        stream.tokens_at = now
        if stream.tokens < frames:
            return False
        stream.tokens -= frames
        return True

    def audience(self, room):
        """who hears a room: a channel's radios, or a callsign's"""
        if isinstance(room, str):
            return [each for each in self.streams.values()
                    if each.callsign and each.callsign.upper() == room]
        return self.channels.get(room, ())

    def call(self, stream, hz, sound, now, codec=CODEC_MULAW):
        callsign = callsign_of_call(hz)
        if not self.audience(callsign):
            self.drop(stream, callsign + " OFF", now)
            return
        self.speech(stream, hz, sound, now, callsign, codec)

    def speech(self, stream, hz, sound, now, room=None, codec=CODEC_MULAW):
        channel = stream.channel if room is None else room
        # an over that has had its gap is ended first, the speaker's own
        # among them: one who lets go of PTT and presses it again is
        # beginning another over, and waits as anyone does
        floor = self.floors.get(channel)
        if floor is not None and self.is_over(floor, now):
            self.end_over(channel, floor.stream.last_speech)
            floor = None
        if stream.last_speech is None or now - stream.last_speech > OVER_GAP_S:
            stream.run_began = now
            stream.decoder = None
            stream.paced_until = None
        stream.last_speech = now
        if floor is None:
            refusal = self.refusal(stream, channel, now)
            if refusal:
                self.drop(stream, refusal, now)
                return
            floor = self.floors[channel] = Floor(stream, now)
        elif floor.stream is not stream:
            # one who began speaking after the speaker did breaks in; the
            # speaker, speaking on, has not begun again and cannot
            if stream.run_began <= floor.began:
                self.drop(stream, floor.stream.name, now)
                return
            self.end_over(channel, now)
            floor = self.floors[channel] = Floor(stream, now)
        frames = FRAMES_OF_CODEC[codec]
        gap = now - floor.last_at
        floor.last_at = now
        if floor.packets > 0:
            floor.longest_gap = max(floor.longest_gap, gap)
            # late: after the sound the one before held, and LATE_S more
            if gap > LATE_S + (frames - 1) * FRAME_S:
                floor.late += 1
        floor.packets += frames
        listeners = [member for member in self.audience(channel)
                     if member is not stream and member.address is not None]
        floor.heard_by = max(floor.heard_by, len(listeners))
        decoding = []
        for member in listeners:
            if codec == CODEC_MULAW or (codec == CODEC_GSM and "gsm" in member.takes):
                self.send_speech(member, stream, hz, sound, codec)
            elif codec & PRIVATE:
                if "private" in member.takes:
                    self.send_speech(member, stream, hz, sound, codec)
            else:
                decoding.append(member)
        if decoding:
            self.pace(stream, hz, self.decode(stream, sound), decoding, now)

    def pace(self, stream, hz, frames, members, now):
        """decoded frames of mu-law sent FRAME_S apart, after the speaker's
        last so sent"""
        begin = now if stream.paced_until is None else max(now, stream.paced_until)
        if begin - now > PACED_MOST_S:
            begin = now
        stream.paced_until = begin + len(frames) * FRAME_S

        def send(sound):
            for member in members:
                if member.address is not None and member.id in self.streams:
                    self.send_speech(member, stream, hz, sound, CODEC_MULAW)

        for i, sound in enumerate(frames):
            delay = begin - now + i * FRAME_S
            if self.later is None or delay <= 0:
                send(sound)
            else:
                self.later(delay, lambda sound=sound: send(sound))

    def send_speech(self, member, stream, hz, sound, codec):
        member.sent = (member.sent + 1) % (1 << 32)
        self.send(packet(member.id, member.down_key, KIND_SPEECH, stream.name, hz,
                         member.sent, sound, codec), member.address)
        self.usage["out"] += 1

    def decode(self, stream, sound):
        """a speaker's GSM as mu-law, ten packets' sound; none without libgsm"""
        if not gsm.is_had():
            if not self.is_gsm_missing_said:
                self.is_gsm_missing_said = True
                self.say("voip: no libgsm, so GSM speech goes to radios that take GSM alone")
            return []
        if stream.decoder is None:
            stream.decoder = gsm.Decoder()
        return stream.decoder.ulaw(sound)

    def refusal(self, stream, channel, now):
        """why a radio may not take a free channel, or '' if it may"""
        sending = sum(len([each for each in self.audience(room) if each is not floor.stream])
                      for room, floor in self.floors.items())
        hearing = len([each for each in self.audience(channel) if each is not stream])
        if (sending + hearing) * PACKETS_A_SECOND > self.ceiling:
            return "service full"
        return ""

    def drop(self, stream, why, now):
        self.usage["dropped"] += 1
        self.busy(stream, why, now)

    def busy(self, stream, why, now):
        if (stream.busy_told_at is None or now is None
                or now - stream.busy_told_at >= BUSY_EVERY_S):
            stream.busy_told_at = now
            self.tell(stream.radio, "VOIP BUSY %s" % why)

    # overs

    @staticmethod
    def is_over(floor, now):
        return now - floor.stream.last_speech > OVER_GAP_S

    def end_over(self, channel, ended):
        floor = self.floors.pop(channel, None)
        if floor is None:
            return
        self.usage["overs"] += 1
        seconds = ended - floor.began
        where = ("to " + channel if isinstance(channel, str)
                 else "on %d kHz" % channel)
        self.say("voip: %s spoke %s for %d s, heard by %d; %d frames of %d, "
                 "%d more than %d ms after the one before, the longest gap %d ms" % (
                     floor.stream.name, where, round(seconds), floor.heard_by,
                     floor.packets, round(seconds * PACKETS_A_SECOND) + 1, floor.late,
                     round(LATE_S * 1000), round(floor.longest_gap * 1000)))

    def sweep(self, now):
        """each second or so: overs that have ended are ended, and radios
        not heard from are let go"""
        for channel, floor in list(self.floors.items()):
            if self.is_over(floor, now):
                self.end_over(channel, floor.stream.last_speech)
        for stream in list(self.streams.values()):
            if (stream.channel is not None and stream.heard_at is not None
                    and now - stream.heard_at > GONE_AFTER_S):
                self.leave(stream, now)
