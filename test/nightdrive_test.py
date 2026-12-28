#!/usr/bin/env python3
"""Night Drive (hybrid): the colour follows the speed, the brightness follows the music, within the lamp rate.

    python3 test/nightdrive_test.py build/ambientd-host build/songs/pop124.raw
--analyze takes the speed from AP_SPEED (km/h); the car's reader thread is not involved here.
"""
import os, re, subprocess, sys, tempfile

BIN, SONG = sys.argv[1], sys.argv[2]
fails = 0


def run(mode, speed=None):
    with tempfile.TemporaryDirectory() as d:
        for k, v in {"mode": mode, "speed_unit": "kmh", "speed_low": 0, "speed_high": 120,
                     "speed_color_low": 44, "speed_color_high": 22}.items():
            open(os.path.join(d, k), "w").write(f"{v}\n")
        env = dict(os.environ, AP_FAST="25")   # without the pacing of fast light changes: rate_test.py has that
        env.pop("AP_SPEED", None)
        if speed is not None:
            env["AP_SPEED"] = str(speed)
        out = subprocess.run([BIN, "--analyze", SONG, d], capture_output=True, text=True, env=env).stdout
    colours = [m.group(1) for m in re.finditer(r"DRY rgb (\d+ \d+ \d+) ", out)]
    levels = [int(m.group(1)) for m in re.finditer(r"DRY config mode 5 data \d+ t=(\d+)", out)]
    times = sorted(int(m.group(1)) for m in re.finditer(r"DRY (?:rgb|config mode 5) .*t=(\d+)", out))
    return colours, levels, times


def peak(ts):
    best = j = 0
    for i, t in enumerate(ts):
        while ts[j] < t - 999:
            j += 1
        best = max(best, i - j + 1)
    return best


def check(ok, what):
    global fails
    print(("ok    " if ok else "FAIL  ") + what)
    fails += 0 if ok else 1


slow, slow_lv, slow_t = run("nightdrive", 0)
fast, fast_lv, fast_t = run("nightdrive", 130)
unknown, _, _ = run("nightdrive")
auto_c, auto_lv, _ = run("auto")
check(len(set(slow)) == 1 and len(set(fast)) == 1, f"one colour at a steady speed ({len(set(slow))} at 0 km/h, {len(set(fast))} at 130 km/h)")
check(slow[:1] != fast[:1], f"a different colour at 0 and 130 km/h ({slow[:1]} vs {fast[:1]})")
check(unknown[:1] == slow[:1], "no speed reading: the low-speed colour")
check(len(slow_lv) >= 0.8 * len(auto_lv), f"brightness follows the music as in Auto ({len(slow_lv)} brightness commands, Auto {len(auto_lv)})")
check(peak(slow_t) <= 10 and peak(fast_t) <= 10, f"at most 10 lamp commands in any second ({peak(slow_t)}, {peak(fast_t)})")
print(f"night drive tests: {fails} failed")
sys.exit(1 if fails else 0)
