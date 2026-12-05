# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Ashhar Farhan
"""
gsm.py — GSM 06.10 by libgsm, and mu-law, for the repeater (voip.py).

A wifitalkie on mobile data sends its speech as GSM 06.10, ten frames of
33 bytes to a packet, the author's design of 2 December 2026; a radio that
does not take GSM, the sBitx's daemon and the radios of before, is sent it
as mu-law, and this decodes it. libgsm, the TU Berlin coder that Ubuntu
packages as libgsm1, is called through ctypes: Python has no GSM of its
own, and a coder in Python would be slow. A decoder keeps state from one
frame to the next, so each speaker has one, begun afresh with each over.

Without libgsm, is_had() says so and nothing is decoded: GSM speech then
reaches only the radios that take GSM.

mu-law is reckoned here, not by audioop, which is gone from Python 3.13.
"""

import ctypes
import ctypes.util

FRAME_BYTES = 33
FRAME_SAMPLES = 160
_BIAS = 0x84
_CLIP = 32635

_library = None
for _name in (ctypes.util.find_library("gsm"), "libgsm.so.1"):
    if not _name:
        continue
    try:
        _library = ctypes.CDLL(_name)
        break
    except OSError:
        pass
if _library is not None:
    _library.gsm_create.restype = ctypes.c_void_p
    _library.gsm_destroy.argtypes = [ctypes.c_void_p]
    _library.gsm_decode.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_void_p]
    _library.gsm_encode.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_char_p]


def is_had():
    """whether libgsm was found"""
    return _library is not None


def _ulaw_of(sample):
    sign = 0x80 if sample < 0 else 0
    if sample < 0:
        sample = -sample
    sample = min(sample, _CLIP) + _BIAS
    exponent = 7
    mask = 0x4000
    while exponent > 0 and not sample & mask:
        exponent -= 1
        mask >>= 1
    mantissa = (sample >> (exponent + 3)) & 0x0f
    return ~(sign | (exponent << 4) | mantissa) & 0xff


# every 16-bit sample's mu-law, by the sample as an unsigned number
ULAW_OF = bytes(_ulaw_of(value - 65536 if value >= 32768 else value) for value in range(65536))


def linear_of_ulaw(byte):
    """a mu-law byte's sample, for the tests"""
    byte = ~byte & 0xff
    sample = ((((byte & 0x0f) << 3) + _BIAS) << ((byte & 0x70) >> 4)) - _BIAS
    return -sample if byte & 0x80 else sample


class _Coder:
    def __init__(self):
        if _library is None:
            raise RuntimeError("no libgsm")
        self.handle = _library.gsm_create()
        self.samples = (ctypes.c_short * FRAME_SAMPLES)()

    def __del__(self):
        if getattr(self, "handle", None):
            _library.gsm_destroy(self.handle)
            self.handle = None


class Decoder(_Coder):
    def ulaw(self, frames):
        """GSM frames, 33 bytes each, as mu-law, 160 bytes for each; a frame
        libgsm will not take is silence"""
        made = []
        for at in range(0, len(frames) - FRAME_BYTES + 1, FRAME_BYTES):
            if _library.gsm_decode(self.handle, frames[at:at + FRAME_BYTES], self.samples) != 0:
                made.append(bytes([0xff]) * FRAME_SAMPLES)
                continue
            made.append(bytes(ULAW_OF[sample & 0xffff] for sample in self.samples))
        return made


class Encoder(_Coder):
    def frame(self, samples):
        """160 samples as one GSM frame, for the tests and for a radio
        made in Python"""
        for i, sample in enumerate(samples):
            self.samples[i] = sample
        out = ctypes.create_string_buffer(FRAME_BYTES)
        _library.gsm_encode(self.handle, self.samples, out)
        return out.raw
