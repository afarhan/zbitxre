#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Ashhar Farhan
"""
test_sound_card.py — the names setup/sound_card.py gives its two devices in
ALSA: when it writes them, when it leaves a file alone, and that it writes
the file whole.

The file is ~/.config/alsa/asoundrc; here XDG_CONFIG_HOME points into a
folder of the test's own, so a user's file is never touched. No sound
server is needed: only the names are tried.

The case that brought it: an sbitx v3 lost its power just after the file
was written, and it was left 317 bytes long and all zero bytes. ALSA would
not read it, the radio found no sound card, and sound_card.py, not knowing
the file for its own, left it as it was.

Runs anywhere. Exits 0 when every check passes.
"""

import importlib.util
import os
import shutil
import sys
import tempfile

ZEROED_BYTES = 317

checks_failed = 0


def expect(ok, what):
    global checks_failed
    if ok:
        print("  ok      " + what)
        return
    print("  FAILED  " + what)
    checks_failed += 1


def load_sound_card(config):
    os.environ["XDG_CONFIG_HOME"] = config
    here = os.path.dirname(os.path.abspath(__file__))
    path = os.path.join(here, "..", "setup", "sound_card.py")
    spec = importlib.util.spec_from_file_location("sound_card", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def put(path, words):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as file:
        file.write(words)


def read(path):
    with open(path, "rb") as file:
        return file.read()


def is_given(sound_card):
    words = read(sound_card.ALSA_NAMES)
    return (words.startswith(sound_card.ALSA_NAMES_BEGIN.encode())
            and b"pcm.zBitx_receive" in words and b"pcm.zBitx_transmit" in words)


def main():
    config = tempfile.mkdtemp(prefix="zbitxre_sound_card_")
    sound_card = load_sound_card(config)
    names = sound_card.ALSA_NAMES
    owners = b"pcm.!default { type hw card 0 }\n"

    print("sound card names:")
    expect(names.startswith(config), "the file is under the test's own folder")

    sound_card.give_alsa_names()
    expect(is_given(sound_card), "with no file, the names are written")
    expect(not os.path.exists(names + ".new"), "and nothing is left beside it")

    sound_card.give_alsa_names()
    expect(is_given(sound_card), "written again over its own, they are the same")

    put(names, bytes(ZEROED_BYTES))
    expect(sound_card.is_alsa_names_ours(),
           "a file of nothing but zero bytes is taken for a write that did not finish")
    sound_card.give_alsa_names()
    expect(is_given(sound_card), "and is written again, whole")

    put(names, b"")
    sound_card.give_alsa_names()
    expect(is_given(sound_card), "an empty file is written again too")

    put(names, sound_card.ALSA_NAMES_BEGIN.encode() + bytes(40))
    expect(sound_card.is_alsa_names_ours(), "one of its own cut short is its own")

    put(names, owners)
    expect(not sound_card.is_alsa_names_ours(), "the owner's file is not its own")
    sound_card.give_alsa_names()
    expect(read(names) == owners, "and is left as it is, the names not given")
    sound_card.take_alsa_names_away()
    expect(read(names) == owners, "and is not taken away")

    os.remove(names)
    sound_card.give_alsa_names()
    sound_card.take_alsa_names_away()
    expect(not os.path.exists(names), "its own is taken away when it stops")

    put(names, bytes(ZEROED_BYTES))
    sound_card.take_alsa_names_away()
    expect(not os.path.exists(names), "and so is a zeroed one")

    shutil.rmtree(config)
    if checks_failed:
        print("sound card names: %d checks FAILED" % checks_failed)
        return 1
    print("sound card names: all checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
