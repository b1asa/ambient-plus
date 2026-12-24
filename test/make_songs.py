#!/usr/bin/env python3
"""Synthetic songs with known beats and sections, for judging the lighting modes off the car.

    python3 test/make_songs.py build/songs

Each song is <name>.raw (S16LE stereo 48 kHz, for `ambientd --analyze`) and <name>.json: beats, the bars' first
beats and sections (start, end, label, energy: silence/calm/groove/peak). Songs:
    pop124       intro pads, verse, build-up, chorus, breakdown, chorus, outro, then silence
    pop124quiet  the same 18 dB quieter (the automatic gain should make it look the same)
    dnb174       drum and bass: intro, drop, breakdown, drop
    hiphop90     swung hats, syncopated kicks; verse and a louder hook
    ballad72     piano-like chords with no drums, then soft drums
    talk         30 s of speech-like talk (a podcast or radio host: voiced syllables through formants, gaps between
                 words, a room-noise floor), then a song with drums comes in
Synthetic music is not real music: these show timing, structure and level handling, not taste.
Needs numpy.
"""
import json
import os
import sys

import numpy as np

SR = 48000
rng = np.random.default_rng(7)


def kick(n, amp=0.6):
    t = np.arange(int(0.3 * SR)) / SR
    return amp * np.sin(2 * np.pi * (48 + 90 * np.exp(-t * 30)) * t) * np.exp(-t * 9)


def snare(amp=0.3):
    t = np.arange(int(0.22 * SR)) / SR
    return amp * (rng.standard_normal(t.size) * np.exp(-t * 18) + 0.8 * np.sin(2 * np.pi * 190 * t) * np.exp(-t * 25))


def hat(amp=0.06, open_=False):
    t = np.arange(int((0.18 if open_ else 0.04) * SR)) / SR
    x = rng.standard_normal(t.size)
    x = np.diff(np.concatenate([[0], x]))       # brighter
    return amp * x * np.exp(-t * (12 if open_ else 80))


def chord(freqs, dur, amp=0.08, attack=0.01, decay=1.5):
    t = np.arange(int(dur * SR)) / SR
    env = np.minimum(t / attack, 1) * np.exp(-t * decay)
    return amp * env * sum(np.sin(2 * np.pi * f * t) + 0.3 * np.sin(4 * np.pi * f * t) for f in freqs) / len(freqs)


def pad(freqs, dur, amp=0.06):
    t = np.arange(int(dur * SR)) / SR
    env = np.minimum(t / 1.0, 1) * np.minimum((dur - t) / 1.0, 1)
    return amp * env * sum(np.sin(2 * np.pi * f * t + 0.3 * np.sin(2 * np.pi * 0.2 * t)) for f in freqs) / len(freqs)


def add(x, at, s):
    i = int(at * SR)
    if i >= x.size:
        return
    j = min(x.size, i + s.size)
    x[i:j] += s[:j - i]


class Song:
    def __init__(self, name, bpm, length):
        self.name, self.bpm, self.sp = name, bpm, 60.0 / bpm
        self.x = np.zeros(int(length * SR))
        self.beats, self.downbeats, self.sections = [], [], []

    def section(self, start_beat, nbeats, label, energy, drums=True):
        t0 = start_beat * self.sp
        self.sections.append({"start": round(t0, 4), "end": round(t0 + nbeats * self.sp, 4), "label": label, "energy": energy})
        if drums:
            for k in range(nbeats):
                b = t0 + k * self.sp
                self.beats.append(round(b, 4))
                if k % 4 == 0:
                    self.downbeats.append(round(b, 4))
        return t0

    def save(self, out):
        end = max(s["end"] for s in self.sections)
        if end < self.x.size / SR - 0.5:
            self.sections.append({"start": round(end, 4), "end": round(self.x.size / SR, 4), "label": "silence", "energy": "silence"})
        s = np.clip(self.x * 32767, -32768, 32767).astype("<i2")
        np.stack([s, s], 1).tofile(os.path.join(out, self.name + ".raw"))
        with open(os.path.join(out, self.name + ".json"), "w") as f:
            json.dump({"name": self.name, "bpm": self.bpm, "beats": self.beats, "downbeats": self.downbeats,
                       "sections": self.sections}, f, indent=1)


def pop124():
    s = Song("pop124", 124, 84)
    sp = s.sp
    C, Am, F, G = [261.6, 329.6, 392.0], [220.0, 261.6, 329.6], [174.6, 220.0, 261.6], [196.0, 246.9, 293.7]
    prog = [C, Am, F, G]
    # intro: 16 beats of pads, no drums
    t0 = s.section(0, 16, "intro", "calm", drums=False)
    for i in range(4):
        add(s.x, t0 + i * 4 * sp, pad(prog[i], 4 * sp + 0.3, 0.10))
    # verse: 32 beats, kick 1 & 3, snare 2 & 4, 8th hats, bass, chords per bar
    t0 = s.section(16, 32, "verse", "groove")
    for k in range(32):
        b = t0 + k * sp
        if k % 2 == 0: add(s.x, b, kick(0, 0.5))
        else: add(s.x, b, snare(0.22))
        add(s.x, b, hat(0.04)); add(s.x, b + sp / 2, hat(0.03))
        if k % 4 == 0: add(s.x, b, chord(prog[(k // 4) % 4], 4 * sp, 0.07, decay=0.6))
        add(s.x, b, 0.10 * np.sin(2 * np.pi * prog[(k // 4) % 4][0] / 4 * np.arange(int(sp * SR)) / SR) * np.exp(-np.arange(int(sp * SR)) / SR * 3))
    # build: 16 beats, kick every beat, snare roll doubling, rising noise
    t0 = s.section(48, 16, "build", "groove")
    for k in range(16):
        b = t0 + k * sp
        add(s.x, b, kick(0, 0.45))
        div = 1 if k < 8 else 2 if k < 12 else 4
        for d in range(div):
            add(s.x, b + d * sp / div, snare(0.10 + 0.012 * k))
    n = int(16 * sp * SR); t = np.arange(n) / SR
    add(s.x, t0, 0.15 * rng.standard_normal(n) * (t / t[-1]) ** 2)
    # chorus: 32 beats, four on the floor, snare 2 & 4, open hats, louder chords
    def chorus(start_beat):
        t0 = s.section(start_beat, 32, "chorus", "peak")
        for k in range(32):
            b = t0 + k * sp
            add(s.x, b, kick(0, 0.75))
            if k % 2 == 1: add(s.x, b, snare(0.35))
            add(s.x, b + sp / 2, hat(0.09, True)); add(s.x, b, hat(0.05))
            if k % 4 == 0: add(s.x, b, chord(prog[(k // 4) % 4], 4 * sp, 0.16, decay=0.3))
            add(s.x, b, 0.18 * np.sin(2 * np.pi * prog[(k // 4) % 4][0] / 4 * np.arange(int(sp * SR)) / SR) * np.exp(-np.arange(int(sp * SR)) / SR * 2))
    chorus(64)
    # breakdown: 16 beats, pads and soft hats only
    t0 = s.section(96, 16, "breakdown", "calm", drums=False)
    for i in range(4):
        add(s.x, t0 + i * 4 * sp, pad(prog[i], 4 * sp + 0.3, 0.09))
    for k in range(16):
        add(s.x, t0 + k * sp + sp / 2, hat(0.02))
    chorus(112)
    # outro: 16 beats, verse drums fading
    t0 = s.section(144, 16, "outro", "calm")
    for k in range(16):
        b = t0 + k * sp; g = 1 - k / 16
        if k % 2 == 0: add(s.x, b, kick(0, 0.4 * g))
        else: add(s.x, b, snare(0.15 * g))
        add(s.x, b, hat(0.03 * g))
    return s


def dnb174():
    s = Song("dnb174", 174, 60)
    sp = s.sp
    t0 = s.section(0, 16, "intro", "calm", drums=False)
    add(s.x, t0, pad([110, 165, 220], 16 * sp + 0.2, 0.10))
    for k in range(16):
        add(s.x, t0 + k * sp, hat(0.02))
    def drop(start, n):
        t0 = s.section(start, n, "drop", "peak")
        for k in range(n):
            b = t0 + k * sp
            if k % 4 == 0: add(s.x, b, kick(0, 0.8))
            if k % 4 == 2: add(s.x, b + sp / 2, kick(0, 0.6))      # the 2-step's late kick
            if k % 2 == 1: add(s.x, b, snare(0.4))
            add(s.x, b, hat(0.05)); add(s.x, b + sp / 2, hat(0.04))
            add(s.x, b, 0.2 * np.sin(2 * np.pi * 55 * np.arange(int(sp * SR)) / SR) * np.exp(-np.arange(int(sp * SR)) / SR * 4))
    drop(16, 64)
    t0 = s.section(80, 16, "breakdown", "calm", drums=False)
    add(s.x, t0, pad([110, 138.6, 165], 16 * sp + 0.2, 0.09))
    drop(96, 64)
    return s


def hiphop90():
    s = Song("hiphop90", 90, 60)
    sp = s.sp
    def part(start, n, label, energy, loud):
        t0 = s.section(start, n, label, energy)
        for k in range(n):
            b = t0 + k * sp
            if k % 4 == 0: add(s.x, b, kick(0, 0.7 * loud))
            if k % 4 == 1: add(s.x, b + 0.75 * sp, kick(0, 0.55 * loud))   # syncopated
            if k % 4 == 2: add(s.x, b + 0.5 * sp, kick(0, 0.5 * loud))
            if k % 2 == 1: add(s.x, b, snare(0.32 * loud))
            for j in range(4):                                          # swung 16ths
                add(s.x, b + (j // 2) * sp / 2 + (j % 2) * sp * 0.31, hat(0.035 * loud))
            if k % 4 == 0: add(s.x, b, chord([146.8, 174.6, 220.0] if (k // 4) % 2 else [130.8, 155.6, 196.0], 4 * sp, 0.08 * loud, decay=0.5))
    part(0, 32, "verse", "groove", 0.7)
    part(32, 16, "hook", "peak", 1.1)
    part(48, 32, "verse", "groove", 0.7)
    part(80, 8, "hook", "peak", 1.1)
    return s


def ballad72():
    s = Song("ballad72", 72, 52)
    sp = s.sp
    prog = [[261.6, 329.6, 392.0], [220.0, 261.6, 329.6], [174.6, 220.0, 261.6], [196.0, 246.9, 293.7]]
    t0 = s.section(0, 24, "verse", "calm", drums=False)
    for k in range(24):
        add(s.x, t0 + k * sp, chord(prog[(k // 4) % 4], 2 * sp, 0.10 if k % 4 == 0 else 0.06, attack=0.005, decay=1.2))
    t0 = s.section(24, 32, "chorus", "groove")
    for k in range(32):
        b = t0 + k * sp
        add(s.x, b, chord(prog[(k // 4) % 4], 2 * sp, 0.13 if k % 4 == 0 else 0.08, attack=0.005, decay=1.0))
        if k % 4 == 0: add(s.x, b, kick(0, 0.4))
        if k % 4 == 2: add(s.x, b, snare(0.15))
        add(s.x, b, hat(0.02))
    return s


def speech(dur, f0=120.0):
    """Speech-like sound: sentences of words of 1-3 syllables, voiced through three formants, some starting with a
    fricative, short gaps between words and longer ones between sentences. Not words, but the same rhythm of sound and
    gaps, which is what Auto tells talk from music by."""
    x = np.zeros(int(dur * SR))
    hl = np.arange(int(0.025 * SR)) / SR
    vowels = [(730, 1090, 2440), (270, 2290, 3010), (530, 1840, 2480), (300, 870, 2240), (570, 840, 2410), (440, 1020, 2240)]
    t = 0.3
    while t < dur - 1.0:
        words = rng.integers(6, 13)
        for w in range(words):
            for _ in range(rng.integers(1, 4)):
                sd = rng.uniform(0.12, 0.24)
                n = int(sd * SR)
                if int(t * SR) + n >= x.size:
                    break
                F1, F2, F3 = vowels[rng.integers(len(vowels))]
                h = sum(a * np.exp(-np.pi * b * hl) * np.sin(2 * np.pi * f * hl) for f, b, a in ((F1, 80, 1.0), (F2, 100, 0.5), (F3, 150, 0.25)))
                pitch = f0 * (1.15 - 0.3 * w / words) * (1 + 0.03 * rng.standard_normal())
                src = np.zeros(n)
                src[::max(1, int(SR / pitch))] = 1.0
                v = np.convolve(src, h)[:n]
                tt = np.arange(n) / n
                env = np.sin(np.pi * tt) ** 0.6
                syl = v * env
                if rng.random() < 0.25:     # a fricative before the vowel
                    fn = int(0.06 * SR)
                    fr = np.diff(np.concatenate([[0], rng.standard_normal(fn)])) * np.hanning(fn) * 0.15
                    syl = np.concatenate([fr, syl])
                add(x, t, 0.25 * syl / (np.abs(syl).max() + 1e-9))
                t += len(syl) / SR + rng.uniform(0.0, 0.03)
            t += rng.uniform(0.06, 0.2)          # between words
        t += rng.uniform(0.3, 0.7)               # between sentences
    return x + 0.0007 * rng.standard_normal(x.size)   # room noise, about 60 dB down


def talk():
    s = Song("talk", 124, 56)
    sp = s.sp
    s.sections.append({"start": 0.0, "end": 30.0, "label": "talk", "energy": "talk"})
    s.x[:int(30 * SR)] += speech(30.0)
    t0 = s.section(62, 48, "song", "groove")          # 30.0 s
    for k in range(48):
        b = t0 + k * sp
        add(s.x, b, kick(0, 0.5))
        if k % 2 == 1: add(s.x, b, snare(0.25))
        add(s.x, b, hat(0.05)); add(s.x, b + sp / 2, hat(0.04))
        if k % 4 == 0: add(s.x, b, pad([220.0, 277.2, 329.6], 4 * sp, 0.08))
    return s


if __name__ == "__main__":
    import copy
    out = sys.argv[1] if len(sys.argv) > 1 else "build/songs"
    os.makedirs(out, exist_ok=True)
    songs = [pop124(), dnb174(), hiphop90(), ballad72(), talk()]
    for s in songs:
        s.x *= 0.95 / np.abs(s.x).max()
    quiet = copy.deepcopy(songs[0]); quiet.name = "pop124quiet"; quiet.x *= 10 ** (-18 / 20)
    songs.insert(1, quiet)
    for s in songs:
        s.save(out)
        print(f"{s.name}: {s.x.size / SR:.0f} s, {len(s.beats)} beats, {len(s.sections)} sections")
