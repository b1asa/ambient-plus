#!/usr/bin/env python3
"""Lamp command rate in the music modes: never more than max_changes_per_s in any second, and beats still answered. Then fast
light changes, off (the quick modes send nothing, the others a handful) and on (2 a second, the pulses on the bar).

    python3 test/rate_test.py build/ambientd-host build/song.raw [build/songs]
Runs --analyze over the song with the busiest built-in presets (and a cover), from presets/*.conf.
"""
import json, os, re, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

BIN, SONG = sys.argv[1], sys.argv[2]
fails = 0


def analyze(settings, cover=None, song=SONG, fast="25", trace=False):
    with tempfile.TemporaryDirectory() as d:
        for k, v in settings.items():
            open(os.path.join(d, k), "w").write(f"{v}\n")
        env = dict(os.environ, AP_PARK="1")
        env.pop("AP_FAST", None)
        if fast:
            env["AP_FAST"] = fast
        args = [BIN, "--analyze", song, d] + ([cover] if cover else [])
        out = subprocess.run(args, capture_output=True, text=True, env=env).stdout
    if trace:
        return out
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


# fast light changes, off and on: every built-in music preset on every test song (the rest never get here: test_lamp.c has them)
QUICK = {"spectrum", "beat", "pulse"}
MUSIC = {"auto", "christmas", "nightdrive", "spectrum", "beat", "pulse"}
presets = sorted(f[:-5] for f in os.listdir("presets") if f.endswith(".conf") and preset(f[:-5])["mode"] in MUSIC)
songs = sorted(os.path.join(sys.argv[3], f) for f in os.listdir(sys.argv[3]) if f.endswith(".raw")) if len(sys.argv) > 3 else [SONG]


def limits(job):
    name, song, fast = job
    out = analyze(preset(name), song=song, fast=fast, trace=True)
    return job, sorted(int(t) for t in re.findall(r"DRY .*t=(\d+)", out)), int(re.search(r"analyzed (\d+) ms", out).group(1)) / 1000


busiest = {None: 0, "2": 0}
with ThreadPoolExecutor(4) as pool:
    for (name, song, fast), ts, secs in pool.map(limits, [(p, s, f) for p in presets for s in songs for f in (None, "2")]):
        mode, where = preset(name)["mode"], f"{name} on {os.path.basename(song)}, fast light changes {'on' if fast else 'off'}"
        busiest[fast] = max(busiest[fast], len(ts) / secs * 3600)
        if fast:
            check(len(ts) <= 2 * secs + 4, f"{where}: {len(ts)} commands in {secs:.0f} s")
            check(len(ts) > 0.2 * secs, f"{where}: only {len(ts)} commands in {secs:.0f} s")
        else:
            check(len(ts) == 0 if mode in QUICK else len(ts) <= 2 + secs / 20, f"{where}: {len(ts)} commands in {secs:.0f} s")
print(f"fast light changes: the busiest song would send {busiest[None]:.0f} an hour with them off (the service stops at 120), {busiest['2']:.0f} with them on")

# with them on, Auto's pulses are on the bar's first beat, and come down again
for song in songs:
    truth = json.load(open(song[:-4] + ".json")) if os.path.exists(song[:-4] + ".json") else {}
    if not os.path.basename(song).startswith(("pop124.", "hiphop90")):
        continue
    out = analyze(dict(preset("auto")), song=song, fast="2", trace=True)
    bars = [int(t) for t in re.findall(r"AUTO beat bar t=(\d+)", out) if int(t) > 12000]
    levels = [(int(t), int(v) - 1) for v, t in re.findall(r"DRY config mode 5 data (\d+) t=(\d+)", out)]
    ups = [t for (t, v), (_, was) in zip(levels[1:], levels) if v > was]
    downs = [t for (t, v), (_, was) in zip(levels[1:], levels) if v < was]
    met = sum(any(b <= u <= b + 60 for u in ups) for b in bars) / max(1, len(bars))
    down = sum(any(u < d <= u + 700 for d in downs) for u in ups) / max(1, len(ups))
    print(f"  {os.path.basename(song)}: {met:.0%} of bars get a pulse on their first beat, {down:.0%} of the rises come down within 0.7 s")
    check(met >= 0.6 and down >= 0.75, f"{song}: the pulses at 2 a second")
print(f"rate tests: {'passed' if not fails else f'{fails} failed'}")
sys.exit(1 if fails else 0)
