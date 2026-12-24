#!/usr/bin/env python3
"""Lamp command rate in the music modes: never more than max_changes_per_s in any second, and beats still answered.

    python3 test/rate_test.py build/ambientd-host build/song.raw
Runs --analyze over the song with the busiest built-in presets (and a cover), from presets/*.conf.
"""
import os, re, subprocess, sys, tempfile

BIN, SONG = sys.argv[1], sys.argv[2]
fails = 0


def analyze(settings, cover=None):
    with tempfile.TemporaryDirectory() as d:
        for k, v in settings.items():
            open(os.path.join(d, k), "w").write(f"{v}\n")
        args = [BIN, "--analyze", SONG, d] + ([cover] if cover else [])
        out = subprocess.run(args, capture_output=True, text=True).stdout
    cmds = sorted(int(m.group(1)) for m in re.finditer(r"DRY (?:rgb|config mode 5) .*t=(\d+)", out))
    beats = [int(m.group(1)) for m in re.finditer(r"t=\s*(\d+) ms BEAT", out)]
    return cmds, beats


def peak(ts):
    best = j = 0
    for i, t in enumerate(ts):
        while ts[j] < t - 999:
            j += 1
        best = max(best, i - j + 1)
    return best


def preset(name):
    s = {}
    for line in open(f"presets/{name}.conf"):
        line = line.strip()
        if line and not line.startswith("#") and "=" in line:
            k, v = line.split("=", 1)
            s[k] = v
    return s


def check(ok, what):
    global fails
    if not ok:
        fails += 1
        print("FAIL:", what)


for name in ("spectrum", "kick", "beat", "album"):
    for cap in (10, 6):
        for cover in (None, "test/art/sunset.jpg"):
            s = dict(preset(name), max_changes_per_s=cap, debug=1)
            cmds, beats = analyze(s, cover)
            p = peak(cmds)
            check(p <= cap, f"{name} cap {cap}{' + cover' if cover else ''}: {p} commands in one second")
            if cap == 10 and beats:
                answered = sum(1 for b in beats if any(b <= c <= b + 60 for c in cmds))
                check(answered >= 0.6 * len(beats), f"{name}: only {answered} of {len(beats)} beats answered within 60 ms")
# the default is HMG-API's guard
cmds, _ = analyze(dict(preset("spectrum")))
check(peak(cmds) <= 10, f"spectrum, default cap: {peak(cmds)} commands in one second")
print(f"rate tests: {'passed' if not fails else f'{fails} failed'}")
sys.exit(1 if fails else 0)
