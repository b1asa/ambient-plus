#!/usr/bin/env python3
"""The timing test and the Light timing setting, off the car.

    python3 test/timing_test.py build/ambientd-host

Plays a click track (113 BPM: the same kind of track the owner plays over CarPlay for the test) through
`ambientd --analyze` with the app's timing test on, and checks that:
  - every click after the first few seconds gets a full flash, and the lamp is low in between;
  - moving Light timing moves the flashes by that much (positive: earlier, negative: later), within 10 ms of the
    flashes at 0 ms (the analysis itself adds a constant ~10 ms, which the owner's setting takes up with the rest);
  - it stays within 10 lamp commands a second.
The same at the 2 a second of fast light changes, where every other click gets its flash.
Also checks that the test ends by itself (a stale lamp_test file does nothing), and, on test/make_songs.py's pop
song when it's there (build/songs), calmer while driving: out of Park the light changes colour less often and less
quickly (no more than a third of the parked show's colour changes within 1.5 s of the last), its beat pulses are no
bigger than parked, and yet most beats still get a visible pulse (2 levels or more: Subtle gave 18%); Park unknown
counts as driving, and with the switch off nothing changes.
"""
import json
import os
import re
import struct
import subprocess
import sys
import tempfile
import time

RATE, BPM, SECS = 48000, 113, 40


def click_track(path, bpm=BPM, secs=SECS):
    period = 60.0 / bpm
    n = int(secs * RATE)
    clicks = [i * period for i in range(int(secs / period))]
    buf = bytearray(n * 4)
    import math
    for c in clicks:
        s0 = int(c * RATE)
        for k in range(int(0.03 * RATE)):         # a 30 ms click: a decaying 2 kHz tone plus a thump
            if s0 + k >= n:
                break
            tt = k / RATE
            v = (0.6 * math.sin(2 * math.pi * 2000 * tt) + 0.5 * math.sin(2 * math.pi * 70 * tt)) * math.exp(-tt / 0.008)
            x = int(max(-1, min(1, v)) * 20000)
            struct.pack_into("<hh", buf, (s0 + k) * 4, x, x)
    open(path, "wb").write(bytes(buf))
    return [c * 1000 for c in clicks]


def run(host, raw, settings, env=None):
    d = tempfile.mkdtemp()
    for k, v in settings.items():
        open(os.path.join(d, k), "w").write(str(v) + "\n")
    out = subprocess.run([host, "--analyze", raw, d], capture_output=True, text=True, check=True,
                         env=dict(os.environ, **dict({"AP_FAST": "25"}, **(env or {})))).stdout
    cmds = []
    for line in out.splitlines():
        m = re.search(r"DRY config mode 5 data (\d+) t=(\d+)", line)
        if m:
            cmds.append((int(m.group(2)), "b", int(m.group(1)) - 1))
        m = re.search(r"DRY rgb (\d+) (\d+) (\d+) t=(\d+)", line)
        if m:
            cmds.append((int(m.group(4)), "c", m.group(1, 2, 3)))
    return cmds


def main():
    host = sys.argv[1]
    fails = []
    tmp = tempfile.mkdtemp()
    raw = os.path.join(tmp, "clicks.raw")
    clicks = click_track(raw)
    until = int(time.time()) + 300
    base = None
    for lead in (0, -60, 40, 120):
        cmds = run(host, raw, {"mode": "auto", "lamp_test": f"timing {until}", "auto_lead_ms": lead})
        flashes = [t for t, k, v in cmds if k == "b" and v == 10]
        lows = [t for t, k, v in cmds if k == "b" and v == 1]
        late = [c for c in clicks if c > 8000]
        offs = []
        for c in late:
            near = [f for f in flashes if abs(f - (c - lead)) < 200]
            if near:
                offs.append(min(near, key=lambda f: abs(f - (c - lead))) - c)
        hit = len(offs) / len(late)
        mean = sum(offs) / len(offs) if offs else float("nan")
        ts = sorted(t for t, k, v in cmds)
        busiest = max(sum(1 for u in ts if t <= u < t + 1000) for t in ts) if ts else 0
        if base is None:
            base = mean
        print(f"  light timing {lead:+4d} ms: {hit:.0%} of clicks flashed, flash {mean:+.0f} ms from the click "
              f"({mean - base:+.0f} from 0 ms, want {-lead:+d}), {len(lows)} back to low, at most {busiest} commands a second")
        if hit < 0.95: fails.append(f"timing {lead}: only {hit:.0%} of clicks flashed")
        if not offs or abs(mean - base + lead) > 10: fails.append(f"timing {lead}: flashes moved {mean - base:+.0f} ms, want {-lead:+d}")
        if lead == 0 and abs(base) > 25: fails.append(f"at 0 ms the flashes are {base:+.0f} ms from the clicks")
        if len(lows) < len(flashes) - 1: fails.append(f"timing {lead}: the lamp didn't go low between flashes")
        if busiest > 10: fails.append(f"timing {lead}: {busiest} commands in one second")
    cmds = run(host, raw, {"mode": "auto", "lamp_test": f"timing {until}", "auto_lead_ms": 0}, {"AP_FAST": "2"})
    flashes = [t for t, k, v in cmds if k == "b" and v == 10 and t > 8000]
    offs = [min((f - c for c in clicks), key=abs) for f in flashes]
    gaps = [b - a for a, b in zip(flashes, flashes[1:])]
    print(f"  at 2 a second: {len(flashes)} flashes in {SECS - 8} s, {min(gaps)} to {max(gaps)} ms apart, {sum(offs) / len(offs):+.0f} ms from the click")
    if max(abs(o - base) for o in offs) > 25: fails.append("at 2 a second a flash is off its click")
    if max(gaps) > 1700 or len(cmds) > 2 * SECS + 4: fails.append(f"at 2 a second: flashes up to {max(gaps)} ms apart, {len(cmds)} commands")
    stale = run(host, raw, {"mode": "auto", "lamp_test": f"timing {int(time.time()) - 5}"})
    if sum(1 for t, k, v in stale if k == "b" and v == 10) > len(clicks) // 2:
        fails.append("an expired timing test still flashed every beat")
    else:
        print("  an expired timing test is ignored")
    song = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(host))), "build", "songs", "pop124.raw")
    if os.path.exists(song):
        truth = json.load(open(song[:-4] + ".json"))
        drums = [s for s in truth["sections"] if s["energy"] in ("groove", "peak")]

        def show(settings, park):
            cmds = run(host, song, dict({"mode": "auto", "brightness_min": 2}, **settings), {"AP_PARK": park})
            cs = [t for t, k, v in cmds if k == "c"]
            lv = [(t, v) for t, k, v in cmds if k == "b"]
            pulses = []   # per beat in the drum parts: highest level in the 200 ms after it minus lowest in the 200 ms before
            for b in truth["beats"]:
                ms = b * 1000
                if not any(x["start"] * 1000 <= ms < x["end"] * 1000 for x in drums):
                    continue
                prior = [v for t, v in lv if t <= ms - 200][-1:]
                before = prior + [v for t, v in lv if ms - 200 < t <= ms]
                after = before[-1:] + [v for t, v in lv if ms < t <= ms + 200]
                if before and after:
                    pulses.append(max(after) - min(before))
            quick = sum(1 for a, b in zip(cs, cs[1:]) if b - a < 1500)
            return len(cs), quick, sum(pulses) / max(1, len(pulses)), sum(p >= 2 for p in pulses) / max(1, len(pulses)), cmds
        parked, driving, unknown, off = show({}, "1"), show({}, "0"), show({}, "-1"), show({"auto_drive_calm": 0}, "0")
        print(f"  calmer while driving, pop song: in Park {parked[0]} colour changes ({parked[1]} within 1.5 s), beat pulse "
              f"{parked[2]:.2f} levels; out of Park {driving[0]} ({driving[1]} within 1.5 s), beat pulse {driving[2]:.2f} levels, "
              f"{100 * driving[3]:.0f}% of beats visible")
        if not driving[0] < parked[0]: fails.append("calmer while driving doesn't change colour less often")
        if not driving[1] <= parked[1] / 3: fails.append("calmer while driving still changes colour quickly")
        if not driving[2] <= parked[2]: fails.append("calmer while driving pulses bigger than parked")
        if not driving[3] >= 0.75: fails.append("out of Park, under 75% of beats get a visible pulse")
        if unknown[4] != driving[4]: fails.append("Park unknown should count as driving")
        if off[4] != parked[4]: fails.append("calmer while driving switched off still changed the show")
    for f in fails:
        print("FAIL " + f)
    print("timing test: " + ("ok" if not fails else f"{len(fails)} failed"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
