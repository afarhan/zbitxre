#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Ashhar Farhan
"""
test_voip.py — the repeater's deciding, voip.py, with a clock of its own.

    python3 accounts/test_voip.py

No sockets: what the repeater would send, and what it would tell each
radio, is kept here and looked at. remote.py's part, the stream given to a
radio that has VOIP online and the packets it takes on its UDP port, is
tried at the end against the service itself, on this computer.
"""

import asyncio
import os
import socket
import sys
import tempfile
import shutil
import threading
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gsm
import voip

COOKIE_KEY = "stretched"
STEP = 0.02


class Radio:
    """a radio with VOIP online, as the repeater sees it: what it sends is
    numbered and tagged with its up key"""

    def __init__(self, repeater, number, callsign, address, name=None):
        self.number = number
        self.id = bytes([number]) * voip.STREAM_ID_BYTES
        self.address = address
        self.nonce = "%032x" % number
        self.stream = repeater.open(number, self.id, callsign, COOKIE_KEY, self.nonce, name)
        self.up_key = voip.key_for("zbitx-voip-up-1", COOKIE_KEY, self.nonce)
        self.down_key = voip.key_for("zbitx-voip-down-1", COOKIE_KEY, self.nonce)
        self.said = 100

    def packet(self, kind, hz, sound=bytes(voip.SOUND_BYTES), callsign="NOBODY",
               codec=voip.CODEC_MULAW):
        self.said += 1
        return voip.packet(self.id, self.up_key, kind, callsign, hz, self.said, sound, codec)


class VoipTest(unittest.TestCase):
    def setUp(self):
        self.sent = []   # (packet, address)
        self.told = []   # (radio, line)
        self.said = []
        self.now = 1000.0
        self.repeater = voip.Voip(lambda packet, address: self.sent.append((packet, address)),
                                  lambda radio, line: self.told.append((radio, line)),
                                  2000, self.said.append)

    def radio(self, number, callsign, hz=7074000, name=None):
        radio = Radio(self.repeater, number, callsign, ("198.51.100.%d" % number, 40000 + number),
                      name)
        self.tuned(radio, hz)
        return radio

    def take(self, radio, data, address=None):
        # as remote.py's Sound does, by the length
        if len(data) == voip.RECEIPT_BYTES:
            self.repeater.take_receipt(data, address or radio.address, self.now)
        else:
            self.repeater.take(data, address or radio.address, self.now)

    def tuned(self, radio, hz, listening=()):
        sound = bytearray(voip.SOUND_BYTES)
        for i, each in enumerate(listening):
            sound[4 * i:4 * i + 4] = voip.struct.pack(">I", each)
        self.take(radio, radio.packet(voip.KIND_TUNED, hz, bytes(sound)))

    def speak(self, radio, hz=7074000, packets=1, sound=b"\x55" * voip.SOUND_BYTES):
        for _ in range(packets):
            self.take(radio, radio.packet(voip.KIND_SPEECH, hz, sound))
            self.now += STEP

    def to(self, radio):
        return [packet for packet, address in self.sent if address == radio.address]

    def told_to(self, radio):
        return [line for number, line in self.told if number == radio.number]

    def wait(self, seconds):
        self.now += seconds
        self.repeater.sweep(self.now)

    def test_speech_reaches_the_others_in_the_channel_with_the_accounts_callsign(self):
        a = self.radio(1, "VU2ESE")
        b = self.radio(2, "VU3XYZ", 7074400)
        c = self.radio(3, "VU2ABC", 7074600)
        self.speak(a, packets=3)
        self.assertEqual(self.to(a), [])
        self.assertEqual(self.to(c), [])
        got = self.to(b)
        self.assertEqual(len(got), 3)
        kind, codec, callsign, hz, number = voip.struct.unpack(
            voip.HEAD, got[0][voip.STREAM_ID_BYTES:voip.STREAM_ID_BYTES + voip.HEAD_BYTES])
        self.assertEqual((kind, codec, callsign.rstrip(b"\0"), hz), (3, 0, b"VU2ESE", 7074000))
        self.assertEqual(got[0][:voip.STREAM_ID_BYTES], b.id)
        self.assertEqual(got[0][-voip.TAG_BYTES:], voip.tag_of(b.down_key, got[0][:-voip.TAG_BYTES]))
        self.assertEqual(got[0][voip.STREAM_ID_BYTES + voip.HEAD_BYTES:-voip.TAG_BYTES],
                         b"\x55" * voip.SOUND_BYTES)
        self.assertEqual([voip.struct.unpack(">I", each[24:28])[0] for each in got], [1, 2, 3])

    def test_the_callsign_a_radio_writes_is_not_believed(self):
        a = self.radio(1, "VU2ESE")
        b = self.radio(2, "VU3XYZ")
        self.take(a, a.packet(voip.KIND_SPEECH, 7074000, callsign="W1AW"))
        self.assertEqual(self.to(b)[0][10:16], b"VU2ESE")

    def test_the_room_is_a_count_told_to_each(self):
        a = self.radio(1, "VU2ESE")
        self.assertEqual(self.told_to(a)[-1], "VOIP ROOM 7074 1")
        b = self.radio(2, "VU3XYZ")
        self.assertEqual(self.told_to(a)[-1], "VOIP ROOM 7074 2")
        self.assertEqual(self.told_to(b)[-1], "VOIP ROOM 7074 2")
        self.tuned(b, 14074000)
        self.assertEqual(self.told_to(a)[-1], "VOIP ROOM 7074 1")
        self.assertEqual(self.told_to(b)[-1], "VOIP ROOM 14074 1")
        self.repeater.close(1)
        self.assertNotIn(7074, self.repeater.channels)

    def hz_of(self, data):
        return voip.struct.unpack(">I", data[20:24])[0]

    def test_a_radio_hears_the_channels_it_listens_to_as_well_as_its_own(self):
        a = self.radio(1, "VU2ESE")
        b = self.radio(2, "VU3XYZ", 7150000)
        c = self.radio(3, "VU2ABC", 14230000)
        d = self.radio(4, "VU2DEF", 21090000)
        self.tuned(a, 7074000, (7150000, 14230400))
        # counted in each, told each count
        self.assertIn("VOIP ROOM 7150 2", self.told_to(a))
        self.assertIn("VOIP ROOM 14230 2", self.told_to(a))
        self.assertEqual(self.told_to(b)[-1], "VOIP ROOM 7150 2")
        self.speak(b, 7150000)
        self.speak(c, 14230000)
        self.speak(d, 21090000)
        self.assertEqual([self.hz_of(each) for each in self.to(a)], [7150000, 14230000])
        self.assertEqual(self.to(a)[0][10:16], b"VU3XYZ")
        # it still speaks on its dial's alone
        self.speak(a)
        self.assertEqual([len(self.to(each)) for each in (b, c, d)], [0, 0, 0])
        # its dial moved: it listens on, and is in its new dial's
        self.tuned(a, 21090000, (7150000, 14230000))
        self.assertNotIn(7074, self.repeater.channels)
        self.assertEqual(self.told_to(d)[-1], "VOIP ROOM 21090 2")
        self.assertIn(a.stream, self.repeater.channels[7150])
        # none: it leaves them, their counts told
        self.tuned(a, 21090000)
        self.assertEqual(self.told_to(b)[-1], "VOIP ROOM 7150 1")
        self.assertEqual(self.told_to(c)[-1], "VOIP ROOM 14230 1")
        self.assertEqual(self.repeater.channels[21090], {a.stream, d.stream})

    def test_a_radio_listening_to_its_own_dials_channel_is_in_it_once(self):
        a = self.radio(1, "VU2ESE")
        b = self.radio(2, "VU3XYZ")
        self.tuned(a, 7074000, (7074000,))
        self.speak(b)
        self.assertEqual(len(self.to(a)), 1)
        self.assertEqual(self.told_to(b)[-1], "VOIP ROOM 7074 2")

    def test_a_call_and_speech_leave_the_rooms_listened_to_as_they_are(self):
        a = self.radio(1, "VU2ESE")
        b = self.radio(2, "VU3XYZ", 7150000)
        self.tuned(a, 7074000, (7150000,))
        self.take(a, a.packet(voip.KIND_TUNED, voip.call_hz("VU3XYZ")))
        self.speak(a)
        self.assertIn(a.stream, self.repeater.channels[7150])

    def test_the_rooms_listened_to_come_back_after_a_radio_is_let_go_for_silence(self):
        a = self.radio(1, "VU2ESE")
        self.tuned(a, 7074000, (7150000,))
        b = self.radio(2, "VU3XYZ", 7150000)
        self.wait(voip.GONE_AFTER_S + 1)
        self.tuned(b, 7150000)
        self.assertNotIn(a.stream, self.repeater.channels.get(7150, ()))
        self.tuned(a, 7074000, (7150000,))
        self.assertIn(a.stream, self.repeater.channels[7150])
        self.repeater.close(1)
        self.assertEqual(self.repeater.channels[7150], {b.stream})

    def test_a_full_channel_is_not_listened_to(self):
        for number in range(voip.CHANNEL_MOST):
            self.radio(10 + number, "VU2A%02d" % number, 7150000)
        a = self.radio(1, "VU2ESE")
        self.tuned(a, 7074000, (7150000,))
        self.assertNotIn(a.stream, self.repeater.channels[7150])
        self.assertIn("VOIP BUSY channel full", self.told_to(a))

    def gsm_sound(self, level=8000):
        """200 ms of a 1 kHz tone, as ten GSM frames"""
        import math
        coder = gsm.Encoder()
        samples = [int(level * math.sin(2 * math.pi * 1000 * i / 8000)) for i in range(1600)]
        return b"".join(coder.frame(samples[i:i + 160]) for i in range(0, 1600, 160))

    def speak_gsm(self, radio, hz=7074000, packets=1, codec=voip.CODEC_GSM):
        sound = self.gsm_sound()
        if codec & voip.PRIVATE:
            sound = bytes(voip.NONCE_BYTES) + sound + bytes(voip.SEAL_BYTES)
        for _ in range(packets):
            self.take(radio, radio.packet(voip.KIND_SPEECH, hz, sound, codec=codec))
            self.now += voip.GSM_FRAMES * voip.FRAME_S
        return sound

    def codec_of(self, data):
        return data[voip.STREAM_ID_BYTES + 1]

    @unittest.skipUnless(gsm.is_had(), "no libgsm")
    def test_gsm_goes_as_it_came_to_who_takes_it_and_as_mu_law_to_the_rest(self):
        a = self.radio(1, "VU2TUV")
        b = self.radio(2, "VU2ESE")
        c = self.radio(3, "VU2SBX")
        self.repeater.allow(1, {"voip", "gsm"})
        self.repeater.allow(2, {"voip", "text", "gsm"})
        sound = self.speak_gsm(a)
        got = self.to(b)
        self.assertEqual([len(each) for each in got], [voip.GSM_PACKET_BYTES])
        self.assertEqual(self.codec_of(got[0]), voip.CODEC_GSM)
        self.assertEqual(got[0][voip.STREAM_ID_BYTES + voip.HEAD_BYTES:-voip.TAG_BYTES], sound)
        self.assertEqual(got[0][-voip.TAG_BYTES:], voip.tag_of(b.down_key, got[0][:-voip.TAG_BYTES]))
        # the sBitx: ten of mu-law, numbered in turn, the tone heard at its level
        got = self.to(c)
        self.assertEqual([len(each) for each in got], [voip.PACKET_BYTES] * voip.GSM_FRAMES)
        self.assertEqual({self.codec_of(each) for each in got}, {voip.CODEC_MULAW})
        self.assertEqual([voip.struct.unpack(">I", each[24:28])[0] for each in got],
                         list(range(1, 11)))
        self.assertEqual(got[0][10:16], b"VU2TUV")
        peak = max(abs(gsm.linear_of_ulaw(byte)) for byte in got[5][28:188])
        self.assertTrue(6000 < peak < 10000, "the tone decoded at %d" % peak)
        # a mu-law speaker is mu-law to all, the talkie taking GSM too
        self.speak(c)
        self.assertEqual(len(self.to(b)[-1]), voip.PACKET_BYTES)

    @unittest.skipUnless(gsm.is_had(), "no libgsm")
    def test_a_gsm_call_is_decoded_for_a_radio_that_takes_only_mu_law(self):
        a = self.radio(1, "VU2TUV")
        b = self.radio(2, "VU2ESE", 14074000)
        self.repeater.allow(1, {"voip", "gsm"})
        self.speak_gsm(a, voip.call_hz("VU2ESE"))
        self.assertEqual(len(self.to(b)), voip.GSM_FRAMES)

    @unittest.skipUnless(gsm.is_had(), "no libgsm")
    def test_gsm_decoded_is_paced_twenty_milliseconds_apart(self):
        timers = []   # (when, function)
        self.repeater.later = lambda seconds, function: timers.append((self.now + seconds, function))
        a = self.radio(1, "VU2TUV")
        c = self.radio(3, "VU2SBX")
        self.repeater.allow(1, {"voip", "gsm"})
        began = self.now
        sound = self.gsm_sound()
        self.take(a, a.packet(voip.KIND_SPEECH, 7074000, sound, codec=voip.CODEC_GSM))
        self.assertEqual(len(self.to(c)), 1, "the first at once")
        # the next comes bunched, 50 ms after: its frames follow the first's
        self.now += 0.05
        self.take(a, a.packet(voip.KIND_SPEECH, 7074000, sound, codec=voip.CODEC_GSM))
        whens = sorted(round(when - began, 3) for when, _ in timers)
        self.assertEqual(whens, [round(0.02 * i, 3) for i in range(1, 20)])
        for when, function in sorted(timers, key=lambda each: each[0]):
            function()
        got = self.to(c)
        self.assertEqual(len(got), 20)
        self.assertEqual([voip.struct.unpack(">I", each[24:28])[0] for each in got],
                         list(range(1, 21)), "in turn")
        # far behind, as after a long stall: begun again from now
        timers.clear()
        a.stream.paced_until = self.now + 5
        self.take(a, a.packet(voip.KIND_SPEECH, 7074000, sound, codec=voip.CODEC_GSM))
        self.assertEqual(len(self.to(c)), 21)

    def test_a_codec_not_its_lengths_is_dropped(self):
        a = self.radio(1, "VU2TUV")
        b = self.radio(2, "VU2ESE")
        self.repeater.allow(2, {"voip", "gsm"})
        self.take(a, a.packet(voip.KIND_SPEECH, 7074000, codec=voip.CODEC_GSM))
        self.take(a, a.packet(voip.KIND_SPEECH, 7074000, bytes(voip.GSM_SOUND_BYTES)))
        self.take(a, a.packet(voip.KIND_TUNED, 7074000, bytes(voip.GSM_SOUND_BYTES),
                              codec=voip.CODEC_GSM))
        self.assertEqual(self.to(b), [])

    def test_gsm_costs_ten_frames_of_tokens(self):
        a = self.radio(1, "VU2TUV")
        b = self.radio(2, "VU2ESE")
        self.repeater.allow(2, {"voip", "gsm"})
        # five a second keep up for a while, as they should
        self.speak_gsm(a, packets=50)
        self.assertEqual(len(self.to(b)), 50)
        # more than the burst at once is not passed
        sound = self.gsm_sound()
        for _ in range(8):
            self.take(a, a.packet(voip.KIND_SPEECH, 7074000, sound, codec=voip.CODEC_GSM))
        self.assertLess(len(self.to(b)), 50 + 8)
        self.assertGreaterEqual(len(self.to(b)), 50 + voip.BURST // voip.GSM_FRAMES - 1)

    def test_private_goes_unopened_to_who_takes_it_alone(self):
        a = self.radio(1, "VU2TUV")
        b = self.radio(2, "VU2ESE")
        c = self.radio(3, "VU2GSM")
        d = self.radio(4, "VU2SBX")
        self.repeater.allow(1, {"voip", "gsm", "private"})
        self.repeater.allow(2, {"voip", "gsm", "private"})
        self.repeater.allow(3, {"voip", "gsm"})
        sound = self.speak_gsm(a, codec=voip.CODEC_GSM | voip.PRIVATE)
        got = self.to(b)
        self.assertEqual([len(each) for each in got], [voip.PRIVATE_PACKET_BYTES])
        self.assertEqual(self.codec_of(got[0]), voip.CODEC_GSM | voip.PRIVATE)
        self.assertEqual(got[0][voip.STREAM_ID_BYTES + voip.HEAD_BYTES:-voip.TAG_BYTES], sound)
        self.assertEqual(self.to(c), [])
        self.assertEqual(self.to(d), [])

    @unittest.skipUnless(gsm.is_had(), "no libgsm")
    def test_an_over_in_gsm_is_counted_in_frames_and_not_late(self):
        a = self.radio(1, "VU2TUV")
        self.radio(2, "VU2ESE")
        self.speak_gsm(a, packets=10)
        self.wait(voip.OVER_GAP_S + 1)
        said = [each for each in self.said if "spoke" in each][-1]
        self.assertIn("100 frames", said)
        self.assertIn(", 0 more than", said)

    def test_a_forged_packet_is_answered_by_nothing(self):
        a = self.radio(1, "VU2ESE")
        b = self.radio(2, "VU3XYZ")
        victim = ("203.0.113.9", 53)
        sent_before, told_before = len(self.sent), len(self.told)
        # a wrong tag, a stream that is not one, a short packet, another's key
        bad = bytearray(a.packet(voip.KIND_SPEECH, 7074000))
        bad[-1] ^= 1
        self.repeater.take(bytes(bad), victim, self.now)
        self.repeater.take(b"\x09" * 8 + bytes(bad[8:]), victim, self.now)
        self.repeater.take(bytes(bad[:-1]), victim, self.now)
        self.repeater.take(voip.packet(a.id, b.up_key, 3, "", 7074000, 999), victim, self.now)
        self.assertEqual(len(self.sent), sent_before)
        self.assertEqual(len(self.told), told_before)
        self.assertEqual(a.stream.address, a.address)
        self.assertNotIn(victim, [address for _, address in self.sent])

    def test_a_packet_sent_again_is_dropped(self):
        a = self.radio(1, "VU2ESE")
        b = self.radio(2, "VU3XYZ")
        first = a.packet(voip.KIND_SPEECH, 7074000)
        self.take(a, first)
        self.take(a, first, ("203.0.113.9", 53))
        self.assertEqual(len(self.to(b)), 1)
        self.assertEqual(a.stream.address, a.address)

    def test_a_radio_sending_too_fast_is_held_to_fifty_a_second(self):
        a = self.radio(1, "VU2ESE")
        b = self.radio(2, "VU3XYZ")
        for _ in range(500):    # five hundred in a second
            self.take(a, a.packet(voip.KIND_SPEECH, 7074000))
            self.now += 0.002
        self.assertLessEqual(len(self.to(b)), voip.PACKETS_A_SECOND + voip.BURST)
        self.assertGreater(self.repeater.usage["dropped"], 400)

    def test_steady_speech_with_jitter_is_not_dropped(self):
        a = self.radio(1, "VU2ESE")
        b = self.radio(2, "VU3XYZ")
        for at in range(500):
            # ten seconds, in clumps of five as the internet brings them
            self.take(a, a.packet(voip.KIND_SPEECH, 7074000))
            self.now += 0.1 if at % 5 == 4 else 0.0
        self.assertEqual(len(self.to(b)), 500)

    def both(self, a, b, packets):
        for _ in range(packets):
            self.take(a, a.packet(voip.KIND_SPEECH, 7074000, b"\x55" * voip.SOUND_BYTES))
            self.take(b, b.packet(voip.KIND_SPEECH, 7074000, b"\x55" * voip.SOUND_BYTES))
            self.now += STEP

    def test_one_who_speaks_while_another_speaks_breaks_in(self):
        a = self.radio(1, "VU2ESE")
        b = self.radio(2, "VU3XYZ")
        self.speak(a, packets=5)
        # a speaks on; b begins: b takes the channel, and a, speaking on,
        # is told busy and does not take it back
        self.both(a, b, packets=10)
        self.assertEqual(len(self.to(b)), 6)
        self.assertEqual(len(self.to(a)), 10)
        self.assertIn("VOIP BUSY VU3XYZ", self.told_to(a))
        self.assertEqual(self.told_to(a).count("VOIP BUSY VU3XYZ"), 1)
        self.assertIn("VU2ESE spoke on 7074 kHz", self.said[0])

    def test_the_one_broken_in_on_may_break_in_again_by_beginning_again(self):
        a = self.radio(1, "VU2ESE")
        b = self.radio(2, "VU3XYZ")
        self.speak(a, packets=5)
        self.both(a, b, packets=5)
        self.now += voip.OVER_GAP_S + 0.1    # a lets go, b speaks on
        self.speak(b, packets=1)
        self.both(b, a, packets=5)
        self.assertEqual(len(self.to(b)), 6 + 5)

    def test_when_the_over_ends_another_may_answer(self):
        a = self.radio(1, "VU2ESE")
        b = self.radio(2, "VU3XYZ")
        self.speak(a, packets=5)
        self.wait(1.5)
        self.assertEqual(len(self.said), 1)
        self.assertIn("VU2ESE spoke on 7074 kHz", self.said[0])
        self.assertIn("heard by 1", self.said[0])
        self.speak(b, packets=3)
        self.assertEqual(len(self.to(a)), 3)
        self.wait(1.5)
        self.speak(a, packets=2)
        self.assertEqual(len(self.to(b)), 7)

    def test_a_ptt_pressed_again_at_once_goes_on_with_the_same_over(self):
        a = self.radio(1, "VU2ESE")
        b = self.radio(2, "VU3XYZ")
        self.speak(a, packets=5)
        self.wait(1.5)
        self.speak(a, packets=2)
        self.assertEqual(len(self.to(b)), 7)
        self.assertNotIn("VOIP BUSY wait", self.told_to(a))

    def test_a_long_over_with_breaks_is_never_refused(self):
        a = self.radio(1, "VU2ESE")
        b = self.radio(2, "VU3XYZ")
        sent = 0
        for _ in range(4):
            self.speak(a, packets=int(25 / STEP))
            sent += int(25 / STEP)
            self.tuned(b, 7074000)
            self.wait(0.5)
            self.tuned(b, 7074000)
        self.assertEqual(len(self.to(b)), sent)
        self.assertNotIn("VOIP BUSY", " ".join(self.told_to(a)))

    def test_a_full_channel_takes_no_more(self):
        for number in range(1, voip.CHANNEL_MOST + 1):
            self.radio(number, "VU2A%02d" % number)
        late = self.radio(99, "VU3LATE")
        self.assertIn("VOIP BUSY channel full", self.told_to(late))
        self.assertNotIn(late.stream, self.repeater.channels[7074])

    def test_an_over_that_would_pass_the_ceiling_is_refused(self):
        self.repeater.ceiling = 2 * voip.PACKETS_A_SECOND
        a = self.radio(1, "VU2ESE")
        for number in range(2, 4):
            self.radio(number, "VU2B%02d" % number)
        c = self.radio(10, "VU2C10", 14074000)
        d = self.radio(11, "VU2C11", 14074000)
        self.speak(a, packets=2)
        self.speak(c, 14074000, packets=2)
        self.assertIn("VOIP BUSY service full", self.told_to(c))
        self.wait(2)
        self.speak(c, 14074000, packets=2)
        self.assertEqual(len(self.to(d)), 2)

    def test_a_radio_not_heard_from_is_let_go(self):
        a = self.radio(1, "VU2ESE")
        b = self.radio(2, "VU3XYZ")
        self.wait(voip.GONE_AFTER_S - 5)
        self.tuned(a, 7074000)
        self.wait(10)
        self.assertEqual(self.repeater.channels[7074], {a.stream})
        self.speak(a)
        self.assertEqual(self.to(b), [])

    def test_a_radio_going_offline_while_speaking_frees_the_channel(self):
        a = self.radio(1, "VU2ESE")
        b = self.radio(2, "VU3XYZ")
        self.speak(a, packets=3)
        self.repeater.close(1)
        self.assertEqual(self.repeater.floors, {})
        self.speak(b)
        self.assertEqual(self.to(b), self.to(b)[:3])


    def test_a_callsign_is_a_number_above_every_frequency(self):
        self.assertEqual(voip.call_hz("ZZZZZZ"), (1 << 32) - 1)
        self.assertEqual(voip.call_hz("vu2ese-sbitx"), voip.call_hz("VU2ESE"))
        self.assertNotEqual(voip.call_hz("VU2ES"), voip.call_hz("VU2ESE"))
        self.assertGreater(voip.call_hz("0"), 1300000000)
        for callsign in ("", "VU2ESEX", "VU2/P", "-sbitx", "VU2ÉSE"):
            self.assertIsNone(voip.call_hz(callsign), callsign)
        for callsign in ("A", "VU2ESE", "W1AW", "9W2ABC", "ZZZZZZ"):
            self.assertEqual(voip.callsign_of_call(voip.call_hz(callsign)), callsign)

    def test_a_call_reaches_the_account_called_alone_wherever_it_is_tuned(self):
        a = self.radio(1, "VU2XZ")
        b = self.radio(2, "VU2ESE", 14200000)
        b2 = self.radio(3, "vu2ese", 21090000)
        c = self.radio(4, "VU3XYZ")
        call = voip.call_hz("VU2ESE")
        self.speak(a, hz=call, packets=3)
        self.assertEqual(self.to(c), [])
        self.assertEqual(self.to(a), [])
        for radio in (b, b2):
            got = self.to(radio)
            self.assertEqual(len(got), 3)
            _, _, callsign, hz, _ = voip.struct.unpack(
                voip.HEAD, got[0][voip.STREAM_ID_BYTES:voip.STREAM_ID_BYTES + voip.HEAD_BYTES])
            self.assertEqual((callsign.rstrip(b"\0"), hz), (b"VU2XZ", call))
        # the caller stays in its channel, and its channel is not taken
        self.assertEqual(a.stream.channel, 7074)
        self.assertNotIn(7074, self.repeater.floors)
        self.wait(voip.OVER_GAP_S + 0.1)
        self.assertIn("VU2XZ spoke to VU2ESE", self.said[0])

    def test_one_called_answers_by_calling_back(self):
        a = self.radio(1, "VU2XZ")
        b = self.radio(2, "VU2ESE", 14200000)
        self.speak(a, hz=voip.call_hz("VU2ESE"), packets=3)
        self.wait(voip.OVER_GAP_S + 0.1)
        self.speak(b, hz=voip.call_hz("VU2XZ"), packets=2)
        self.assertEqual(len(self.to(a)), 2)

    def receipt(self, radio, to, report=b"\x00\x62\x07\xd0\0\0\0\0"):
        data = radio.packet(voip.KIND_RECEIPT, voip.call_hz(to), report)
        self.assertEqual(len(data), voip.RECEIPT_BYTES)
        return data

    def test_a_receipt_reaches_the_speakers_account_alone(self):
        a = self.radio(1, "VU2XZ")
        b = self.radio(2, "VU2ESE", 14200000)
        c = self.radio(3, "VU3XYZ")
        self.speak(a, packets=2)
        self.sent.clear()
        self.take(c, self.receipt(c, "VU2XZ"))
        self.assertEqual(self.to(b), [])
        self.assertEqual(self.to(c), [])
        got = self.to(a)
        self.assertEqual(len(got), 1)
        self.assertEqual(len(got[0]), voip.RECEIPT_BYTES)
        body, tag = got[0][:-voip.TAG_BYTES], got[0][-voip.TAG_BYTES:]
        self.assertEqual(voip.tag_of(a.down_key, body), tag)
        kind, _, callsign, hz, _ = voip.struct.unpack(
            voip.HEAD, body[voip.STREAM_ID_BYTES:voip.STREAM_ID_BYTES + voip.HEAD_BYTES])
        self.assertEqual((kind, callsign.rstrip(b"\0"), hz),
                         (voip.KIND_RECEIPT, b"VU3XYZ", voip.call_hz("VU2XZ")))
        self.assertEqual(body[-voip.REPORT_BYTES:], b"\x00\x62\x07\xd0\0\0\0\0")
        # it takes no floor and moves nobody
        self.assertEqual(c.stream.channel, 7074)
        self.assertEqual(set(self.repeater.floors), {7074})

    def test_a_receipt_spoilt_replayed_or_not_to_a_callsign_is_dropped(self):
        a = self.radio(1, "VU2XZ")
        c = self.radio(3, "VU3XYZ")
        self.sent.clear()
        data = self.receipt(c, "VU2XZ")
        self.take(c, data[:-1] + bytes([data[-1] ^ 1]))
        self.take(c, self.receipt(c, "VU2XZ"))
        self.take(c, data)          # behind the one taken
        self.take(c, c.packet(voip.KIND_RECEIPT, 7074000, bytes(voip.REPORT_BYTES)))
        self.assertEqual(len(self.to(a)), 1)

    def test_a_call_to_one_not_online_is_told_off(self):
        a = self.radio(1, "VU2XZ")
        self.speak(a, hz=voip.call_hz("VU2ESE"), packets=3)
        self.assertEqual(self.told_to(a).count("VOIP BUSY VU2ESE OFF"), 1)
        self.assertEqual(self.sent, [])

    def test_a_call_and_its_channel_do_not_stop_each_other(self):
        a = self.radio(1, "VU2XZ")
        b = self.radio(2, "VU2ESE")
        c = self.radio(3, "VU3XYZ")
        self.speak(a, hz=voip.call_hz("VU2ESE"), packets=2)
        self.speak(c, packets=2)
        self.assertEqual(len(self.to(b)), 4)
        self.assertNotIn("VOIP BUSY", " ".join(self.told_to(c)))

    # a wBitx as a guest: called by its callsign, shown by its name

    def callsign_in(self, data):
        return data[voip.STREAM_ID_BYTES + 2:voip.STREAM_ID_BYTES + 12].rstrip(b"\0")

    def test_a_guest_is_shown_by_its_name_and_called_by_its_callsign(self):
        a = self.radio(1, "VU2XZ")
        b = self.radio(2, "VU2ESE", 14200000, name="VU2ESE?")
        c = self.radio(3, "", name="ANON-7F3A")
        # in the room, each guest's speech carries its name
        self.speak(c, packets=2)
        self.assertEqual([self.callsign_in(each) for each in self.to(a)], [b"ANON-7F3A"] * 2)
        self.wait(voip.OVER_GAP_S + 0.1)
        self.assertIn("ANON-7F3A spoke on 7074 kHz", self.said[-1])
        # a call to the claimed callsign reaches the guest, and its answer
        # carries its name
        self.sent.clear()
        self.speak(a, hz=voip.call_hz("VU2ESE"), packets=2)
        self.assertEqual(len(self.to(b)), 2)
        self.assertEqual(self.to(c), [])
        self.wait(voip.OVER_GAP_S + 0.1)
        self.speak(b, hz=voip.call_hz("VU2XZ"), packets=1)
        self.assertEqual(self.callsign_in(self.to(a)[-1]), b"VU2ESE?")
        # and its receipt
        self.sent.clear()
        self.take(b, self.receipt(b, "VU2XZ"))
        self.assertEqual(self.callsign_in(self.to(a)[0]), b"VU2ESE?")
        # an ANON cannot be called, not even as ANON
        self.speak(a, hz=voip.call_hz("ANON"), packets=1)
        self.assertIn("VOIP BUSY ANON OFF", self.told_to(a))

    def test_one_broken_in_on_by_a_guest_is_told_its_name(self):
        a = self.radio(1, "VU2XZ")
        b = self.radio(2, "VU2ESE", name="VU2ESE?")
        self.speak(a, packets=3)
        self.both(a, b, packets=3)
        self.assertIn("VOIP BUSY VU2ESE?", self.told_to(a))

    def test_tuned_to_a_call_keeps_the_radio_in_its_channel(self):
        a = self.radio(1, "VU2XZ")
        self.tuned(a, voip.call_hz("VU2ESE"))
        self.assertEqual(a.stream.channel, 7074)

class ServiceTest(unittest.TestCase):
    """remote.py's part: a radio that says ALLOWS voip is given a stream,
    and the packets go by its UDP port"""

    def setUp(self):
        import accounts
        import remote
        self.accounts, self.remote_module = accounts, remote
        self.folder = tempfile.mkdtemp()
        settings = accounts.Settings()
        settings.database = os.path.join(self.folder, "accounts.db")
        settings.decodes = os.path.join(self.folder, "decodes.db")
        settings.registration = "open"
        settings.pow_bits = 0
        self.loop = asyncio.new_event_loop()
        self.remote = remote.Remote(settings)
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
        self.sockets = []

    def tearDown(self):
        for each in self.sockets:
            each.close()

        async def stop():
            self.tcp.close()
            for task in asyncio.all_tasks():
                if task is not asyncio.current_task():
                    task.cancel()

        asyncio.run_coroutine_threadsafe(stop(), self.loop).result(5)
        time.sleep(0.1)
        self.loop.call_soon_threadsafe(self.loop.stop)
        shutil.rmtree(self.folder, ignore_errors=True)

    def add(self, callsign):
        """an account with a radio, its cookie and its stretched key"""
        service = self.remote.service
        with service.store.open() as db:
            db.execute("insert into accounts (callsign, email, password, status, created) "
                       "values (?, ?, 'x', 'active', 0)",
                       (callsign, callsign.lower() + "@example.org"))
            account = db.execute("select * from accounts where callsign = ?",
                                 (callsign,)).fetchone()
        # each radio has a key of its own: the service refuses one in use
        letters = self.accounts.SECRET_LETTERS
        cookie = "".join(letters[(ord(c) * 7 + i) % len(letters)]
                         for i, c in enumerate((callsign * 12)[:12]))
        ok, told = service.radio_add(account, "home", cookie)
        self.assertTrue(ok, told)
        return cookie

    def online(self, callsign, cookie):
        """a radio's daemon: signed in, VOIP allowed, its stream returned"""
        line = socket.create_connection(("127.0.0.1", self.port), timeout=5)
        self.sockets.append(line)
        file = line.makefile("rw", newline="\n")
        challenge = file.readline().split()[1]
        nonce = "0" * 32
        file.write("AUTH radio %s %s %s\n" % (callsign, nonce, self.remote_module.proof(
            self.accounts.stretch(cookie, callsign), "radio", callsign, challenge, nonce)))
        file.write("radio\n")
        file.flush()
        self.assertTrue(file.readline().startswith("WELCOME"))
        self.assertEqual(file.readline().strip(), "OK")
        file.write("ALLOWS voip\n")
        file.flush()
        words = file.readline().split()
        while words[:2] != ["VOIP", "STREAM"]:
            words = file.readline().split()
        key = self.accounts.stretch(cookie, callsign)
        udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        udp.bind(("127.0.0.1", 0))
        udp.settimeout(2)
        self.sockets.append(udp)
        return {"id": bytes.fromhex(words[2]), "file": file, "udp": udp, "said": 0,
                "up": voip.key_for("zbitx-voip-up-1", key, words[3]),
                "down": voip.key_for("zbitx-voip-down-1", key, words[3])}

    def send(self, radio, kind):
        radio["said"] += 1
        radio["udp"].sendto(voip.packet(radio["id"], radio["up"], kind, "", 7074000,
                                        radio["said"], b"\x42" * voip.SOUND_BYTES),
                            ("127.0.0.1", self.port))

    def test_two_radios_on_the_service_hear_each_other(self):
        a = self.online("VU2ESE", self.add("VU2ESE"))
        b = self.online("VU3XYZ", self.add("VU3XYZ"))
        self.send(a, voip.KIND_TUNED)
        self.send(b, voip.KIND_TUNED)
        time.sleep(0.2)
        self.send(a, voip.KIND_SPEECH)
        heard, _ = b["udp"].recvfrom(1024)
        self.assertEqual(len(heard), voip.PACKET_BYTES)
        self.assertEqual(heard[10:16], b"VU2ESE")
        self.assertEqual(heard[-8:], voip.tag_of(b["down"], heard[:-8]))
        self.assertEqual(heard[28:188], b"\x42" * voip.SOUND_BYTES)

    def test_a_radio_given_a_new_cookie_on_the_website_is_let_go(self):
        self.remote_module.REVOKED_LOOK_S = 0.3
        try:
            a = self.online("VU2ESE", self.add("VU2ESE"))
            radio = self.remote.service.radio_called("vu2ese-home")
            account = {"id": radio["account"], "callsign": "VU2ESE"}
            ok, told = self.remote.service.radio_new_cookie(account, radio["id"], "pqrstuvwxyza")
            self.assertTrue(ok, told)
            a["file"].readline()
            ends = time.time() + 3
            while time.time() < ends and a["file"].readline():
                pass
            self.assertEqual(self.remote.voip.streams, {})
            self.assertNotIn(radio["id"], self.remote.lines)
        finally:
            self.remote_module.REVOKED_LOOK_S = 20

    def test_voip_offline_lets_the_stream_go(self):
        a = self.online("VU2ESE", self.add("VU2ESE"))
        a["file"].write("ALLOWS remote\n")
        a["file"].flush()
        time.sleep(0.3)
        self.assertEqual(self.remote.voip.streams, {})


if __name__ == "__main__":
    unittest.main(verbosity=1, warnings="ignore")
