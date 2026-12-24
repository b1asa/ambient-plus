#!/usr/bin/env python3
"""Measure the car's light timing from a phone video, off the car.

    python3 tools/lamp_video.py <video> [--timing MS] [--steps]

Film the ambient light during the app's timing test (Settings: Start the timing test) while a steady click track
plays over CarPlay: 30 to 40 seconds with sound at 1080p and 60 fps (not slow motion), the lit strip filling a good part
of the picture, focus and exposure locked, the phone still. The video's sound has the clicks, its picture the flashes.
This finds the part of the picture that flashes, times each flash and each click, and says:
  - how long after its click each flash comes (the middle of the spread, and how wide it is);
  - how long the lamp takes to brighten and to dim (its own fade);
  - what to set Light timing to: the setting used while filming (--timing, the app shows it; default 40) plus the
    delay measured, so the flashes land on the clicks.
--steps: instead, list the steady brightness levels in the video (for a video of the Report a problem lamp test:
  low, high and middle, to see how even the lamp's brightness steps look).
A flash is timed where it's half way up, between frames. The phone keeps sound and picture together to within about a
frame; sound takes about 3 ms to cross a metre of cabin. Needs ffmpeg (brew install ffmpeg). No numpy: any python3.
"""
import argparse
import array
import json
import math
import re
import subprocess
import sys

W, H = 64, 36          # the picture, scaled down: enough to find the lamp
AUDIO_RATE = 16000


def probe(path):
    out = subprocess.run(["ffprobe", "-v", "error", "-show_streams", "-of", "json", path],
                         capture_output=True, text=True, check=True).stdout
    return json.loads(out)["streams"]


def frames(path):
    """(time, grey pixels) for every frame, with each frame's own timestamp (phones record at a varying rate)."""
    p = subprocess.run(["ffmpeg", "-v", "info", "-nostats", "-i", path, "-an", "-vf", f"scale={W}:{H},format=gray,showinfo",
                        "-fps_mode", "passthrough", "-f", "rawvideo", "-"], capture_output=True, check=True)
    times = [float(m) for m in re.findall(rb"pts_time:\s*([0-9.]+)", p.stderr)]
    size = W * H
    n = min(len(times), len(p.stdout) // size)
    return [(times[i], p.stdout[i * size:(i + 1) * size]) for i in range(n)]


def audio(path):
    p = subprocess.run(["ffmpeg", "-v", "error", "-i", path, "-vn", "-ac", "1", "-ar", str(AUDIO_RATE), "-f", "s16le", "-"],
                       capture_output=True, check=True)
    a = array.array("h")
    a.frombytes(p.stdout[:len(p.stdout) // 2 * 2])
    if sys.byteorder == "big":
        a.byteswap()
    return a


def lamp_curve(fr):
    """The brightness of the part of the picture that changes most (the lamp), frame by frame."""
    n, size = len(fr), W * H
    s = [0.0] * size
    s2 = [0.0] * size
    for _, px in fr:
        for i, v in enumerate(px):
            s[i] += v
            s2[i] += v * v
    var = [s2[i] / n - (s[i] / n) ** 2 for i in range(size)]
    k = max(8, size * 3 // 100)
    top = sorted(range(size), key=lambda i: -var[i])[:k]
    return [(t, sum(px[i] for i in top) / k) for t, px in fr], k


def percentile(xs, q):
    ys = sorted(xs)
    if not ys:
        return float("nan")
    i = (len(ys) - 1) * q
    lo = int(i)
    return ys[lo] + (ys[min(lo + 1, len(ys) - 1)] - ys[lo]) * (i - lo)


def flashes(curve):
    """Each flash's time (half way up, between frames), and its rise and fall times (10% to 90%)."""
    vals = [v for _, v in curve]
    lo, hi = percentile(vals, 0.1), percentile(vals, 0.9)
    if hi - lo < 4:
        return [], [], [], lo, hi
    mid, low_gate = (lo + hi) / 2, lo + 0.3 * (hi - lo)
    p10, p90 = lo + 0.1 * (hi - lo), lo + 0.9 * (hi - lo)
    out, rises, falls = [], [], []
    armed = vals[0] < low_gate
    for i in range(1, len(curve)):
        (t0, v0), (t1, v1) = curve[i - 1], curve[i]
        if v1 < low_gate:
            armed = True
        if armed and v0 < mid <= v1:
            out.append(t0 + (mid - v0) / (v1 - v0) * (t1 - t0))
            armed = False
            # rise: the last frame under 10% before it, to the first over 90% after
            a = next((j for j in range(i, max(0, i - 30), -1) if curve[j][1] <= p10), None)
            b = next((j for j in range(i, min(len(curve), i + 30)) if curve[j][1] >= p90), None)
            if a is not None and b is not None:
                rises.append(cross(curve, a, b, p10, p90))
            c = next((j for j in range(b or i, min(len(curve), i + 90)) if curve[j][1] <= p10), None)
            top = next((j for j in range(c or i, (b or i) - 1, -1) if curve[j][1] >= p90), None) if c else None
            if c is not None and top is not None:
                falls.append(cross(curve, top, c, p90, p10))
    return out, rises, falls, lo, hi


def cross(curve, a, b, from_v, to_v):
    """Time from the curve passing from_v to it passing to_v, between frames a and b."""
    def at(level, j0, j1, rising):
        for j in range(j0, j1):
            (t0, v0), (t1, v1) = curve[j], curve[j + 1]
            if (rising and v0 < level <= v1) or (not rising and v0 > level >= v1):
                return t0 + (level - v0) / (v1 - v0) * (t1 - t0)
        return curve[j1][0]
    rising = to_v > from_v
    return at(to_v, a, b, rising) - at(from_v, a, b, rising)


def clicks(a):
    """Each click's start: where the sound's envelope first rises past a third of a loud click, at least 150 ms apart."""
    env, e, prev = [], 0.0, 0
    k = 1 - math.exp(-1 / (0.001 * AUDIO_RATE))
    for x in a:
        d = abs(x - prev)          # a first difference: clicks are sharp, road and fan noise mostly low
        prev = x
        e += k * (d - e)
        env.append(e)
    if not env:
        return []
    th = percentile(env[::8], 0.995) / 3
    out, last, gate = [], -1e9, th / 2
    armed = True
    for i, v in enumerate(env):
        if v < gate:
            armed = True
        if armed and v >= th and i - last > 0.15 * AUDIO_RATE:
            out.append(i / AUDIO_RATE)
            last = i
            armed = False
    return out


def plateaus(curve, min_ms=600):
    """Steady stretches of brightness: (start, length in s, level)."""
    vals = [v for _, v in curve]
    lo, hi = min(vals), max(vals)
    tol = max(2.0, 0.04 * (hi - lo))
    out, i = [], 0
    while i < len(curve):
        j = i
        while j + 1 < len(curve) and abs(curve[j + 1][1] - curve[i][1]) <= tol:
            j += 1
        if curve[j][0] - curve[i][0] >= min_ms / 1000:
            out.append((curve[i][0], curve[j][0] - curve[i][0], sum(v for _, v in curve[i:j + 1]) / (j - i + 1)))
        i = j + 1
    return out, lo, hi


def main():
    ap = argparse.ArgumentParser(description="Measure light timing from a phone video of the timing test.")
    ap.add_argument("video")
    ap.add_argument("--timing", type=int, default=40, help="Light timing while filming, in ms (earlier is positive)")
    ap.add_argument("--steps", action="store_true", help="list steady brightness levels instead")
    a = ap.parse_args()
    streams = probe(a.video)
    v = next((s for s in streams if s.get("codec_type") == "video"), None)
    if not v:
        sys.exit("no picture in this file")
    fr = frames(a.video)
    if len(fr) < 30:
        sys.exit("too few frames to measure")
    fps = (len(fr) - 1) / (fr[-1][0] - fr[0][0])
    curve, k = lamp_curve(fr)
    print(f"{len(fr)} frames at {fps:.0f} a second; the lamp is the {k} pixels (of {W * H}) that change most")
    if a.steps:
        pl, lo, hi = plateaus(curve)
        print("steady levels (0% = the darkest in the video, 100% = the brightest):")
        for t, d, lv in pl:
            print(f"  at {t:6.2f} s for {d:4.1f} s: {100 * (lv - lo) / (hi - lo):5.1f}%")
        return 0
    if not any(s.get("codec_type") == "audio" for s in streams):
        sys.exit("no sound in this file: the clicks are needed (film with sound on)")
    fl, rises, falls, lo, hi = flashes(curve)
    cl = clicks(audio(a.video))
    print(f"clicks heard: {len(cl)}, flashes seen: {len(fl)}")
    if len(cl) < 8 or len(fl) < 8:
        print("not enough of both to measure: is the timing test running, the click track playing, and the light in the "
              "picture with the camera's exposure locked?")
        return 1
    gaps = sorted(b - c for c, b in zip(cl, cl[1:]))
    period = gaps[len(gaps) // 2]
    d = []
    for f in fl:
        c = min(cl, key=lambda c: abs(f - c))
        if abs(f - c) < period / 2:
            d.append((f - c) * 1000)
    if len(d) < 8:
        print("the flashes and clicks don't pair up: check the click track is steady and the test is running")
        return 1
    med, q1, q3 = percentile(d, 0.5), percentile(d, 0.25), percentile(d, 0.75)
    print(f"paired {len(d)} flashes with their clicks ({60 / period:.0f} clicks a minute)")
    when = "after" if med >= 0 else "before"
    print(f"the light is half way up {abs(med):.0f} ms {when} the click (the middle half of the flashes: {q1:+.0f} to {q3:+.0f} ms)")
    if rises:
        print(f"the lamp's own fade: it brightens in about {1000 * percentile(rises, 0.5):.0f} ms"
              + (f" and dims in about {1000 * percentile(falls, 0.5):.0f} ms" if falls else "") + " (10% to 90%)")
    if fps < 50:
        print(f"note: {fps:.0f} frames a second times each flash to within about {1000 / fps / 2:.0f} ms; 60 is better")
    want = a.timing + med
    rounded = int(round(want / 10.0)) * 10
    print(f"Light timing was {abs(a.timing)} ms {'earlier' if a.timing >= 0 else 'later'}: set it to "
          + ("on the beat" if rounded == 0 else f"{abs(rounded)} ms {'earlier' if rounded > 0 else 'later'}")
          + (" (the most the app allows is 200 ms earlier and 100 ms later)" if rounded > 200 or rounded < -100 else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
