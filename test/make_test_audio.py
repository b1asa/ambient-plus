#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""A short synthetic song for `ambientd --analyze`: raw 16-bit little-endian stereo at 48 kHz (both channels the
same). 12 s of a 124 BPM groove (kick on every beat, snare on every second beat, hi-hat on every half beat, a 55 Hz
bass, and a 330 Hz "voice" with vibrato from 4 s to 10 s), then 4 s of silence. The noise comes from a fixed seed, so
every run writes the same file. ./build.sh test makes it as build/song.raw and expects about 24 beats from it.
    python3 test/make_test_audio.py build/song.raw"""
import os
import sys

import numpy as np

RATE, BPM, MUSIC_S, SILENCE_S = 48000, 124, 12.0, 4.0


def place(track, start_s, sound):
    i = int(start_s * RATE)
    n = min(len(sound), len(track) - i)
    if n > 0:
        track[i:i + n] += sound[:n]


def main(path):
    rng = np.random.default_rng(20261221)
    music = np.zeros(int(MUSIC_S * RATE))
    beat = 60.0 / BPM

    t = np.arange(int(0.3 * RATE)) / RATE                     # kick: a falling sine, 120 Hz down to 50 Hz
    pitch = 50 + 70 * np.exp(-t * 30)
    kick = 0.55 * np.exp(-t * 10) * np.sin(2 * np.pi * np.cumsum(pitch) / RATE)
    t = np.arange(int(0.2 * RATE)) / RATE                     # snare: white noise and a 200 Hz tone
    snare = np.exp(-t * 25) * (0.25 * rng.standard_normal(len(t)) + 0.2 * np.sin(2 * np.pi * 200 * t))
    t = np.arange(int(0.04 * RATE)) / RATE                    # hi-hat: 40 ms of white noise
    hat = 0.06 * rng.standard_normal(len(t))

    kicks = 0
    n_beats = int(MUSIC_S / beat)
    for b in range(n_beats):
        place(music, b * beat, kick)
        kicks += 1
        if b % 2 == 1:
            place(music, b * beat, snare)
    for h in range(int(MUSIC_S / (beat / 2))):
        place(music, h * beat / 2, hat)

    t = np.arange(len(music)) / RATE
    music += 0.15 * np.sin(2 * np.pi * 55 * t)                # bass
    voice = (t >= 4) & (t < 10)                               # the "voice": 330 Hz with a 5 Hz, +/-20 Hz vibrato
    phase = 2 * np.pi * np.cumsum(330 + 20 * np.sin(2 * np.pi * 5 * t)) / RATE
    music += np.where(voice, 0.12 * np.sin(phase), 0)

    song = np.concatenate([music, np.zeros(int(SILENCE_S * RATE))])
    pcm = np.clip(song * 0.6 * 32767, -32768, 32767).astype("<i2")
    stereo = np.repeat(pcm, 2)
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    stereo.tofile(path)
    print("%s: %.0f s, %d kicks" % (path, len(song) / RATE, kicks))


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])
