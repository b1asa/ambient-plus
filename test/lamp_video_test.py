#!/usr/bin/env python3
"""tools/lamp_video.py on made-up videos with a known answer.

    python3 test/lamp_video_test.py

A grey cabin with a lamp in it that flashes a known time after each click (113 clicks a minute, 60 frames a second,
H.264 and AAC in an MP4, as a phone films), with a little noise on the picture and the sound. The tool must find the
delay to within 12 ms and suggest the Light timing that makes up for it. Then a video of three steady levels (as the
Report a problem lamp test shows low, high and middle) for --steps. Skipped when ffmpeg isn't installed.
"""
import math
import os
import random
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import wave

HERE = os.path.dirname(os.path.abspath(__file__))
TOOL = os.path.join(os.path.dirname(HERE), "tools", "lamp_video.py")
FPS, VW, VH, SR = 60, 160, 90, 48000


def make(path, secs, lamp, clicks):
    """lamp(t) -> 0..1 brightness of the lamp; clicks: times of clicks in the sound."""
    rnd = random.Random(4)
    tmp = tempfile.mkdtemp()
    wav = os.path.join(tmp, "a.wav")
    n = int(secs * SR)
    pcm = bytearray(n * 2)
    for i in range(0, n, 7):           # road noise
        struct.pack_into("<h", pcm, i * 2, int(rnd.gauss(0, 300)))
    for c in clicks:
        s0 = int(c * SR)
        for k in range(int(0.02 * SR)):
            if s0 + k < n:
                v = 14000 * math.sin(2 * math.pi * 2500 * k / SR) * math.exp(-k / (0.004 * SR))
                struct.pack_into("<h", pcm, (s0 + k) * 2, int(v))
    with wave.open(wav, "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(SR); w.writeframes(bytes(pcm))
    ff = subprocess.Popen(["ffmpeg", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "gray", "-s", f"{VW}x{VH}", "-r", str(FPS),
                           "-i", "-", "-i", wav, "-c:v", "libx264", "-pix_fmt", "yuv420p", "-c:a", "aac", "-shortest", path],
                          stdin=subprocess.PIPE)
    # the cabin: a fixed noisy grey; the lamp: a 50x10 patch at its brightness, with fresh noise from a table
    cabin = bytearray(max(0, min(255, int(30 + rnd.gauss(0, 2)))) for _ in range(VW * VH))
    noise = [int(rnd.gauss(0, 2)) for _ in range(4099)]
    for f in range(int(secs * FPS)):
        v = 40 + 200 * lamp(f / FPS)
        frame = bytearray(cabin)
        for y in range(50, 60):
            o = y * VW
            for x in range(100, 150):
                frame[o + x] = max(0, min(255, int(v + noise[(f * 61 + y * 50 + x) % 4099])))
        ff.stdin.write(bytes(frame))
    ff.stdin.close()
    if ff.wait():
        raise RuntimeError("ffmpeg failed")
    shutil.rmtree(tmp)


def main():
    if not shutil.which("ffmpeg"):
        print("lamp video test: skipped (no ffmpeg)")
        return 0
    fails = []
    tmp = tempfile.mkdtemp()
    period, delay, rise, fall = 60 / 113, 0.070, 0.015, 0.060
    clicks = [0.5 + k * period for k in range(int(24 / period))]

    def lamp(t):
        best = 0.0
        for c in clicks:
            f = c + delay
            if f <= t < f + 0.15:
                best = max(best, 1 - math.exp(-(t - f) / rise))
            elif t >= f + 0.15:
                best = max(best, (1 - math.exp(-0.15 / rise)) * math.exp(-(t - f - 0.15) / fall))
        return best
    vid = os.path.join(tmp, "timing.mp4")
    make(vid, 25, lamp, clicks)
    out = subprocess.run([sys.executable, TOOL, vid, "--timing", "40"], capture_output=True, text=True).stdout
    print("\n".join("  " + l for l in out.splitlines()))
    m = re.search(r"half way up (\d+) ms (after|before)", out)
    measured = (int(m.group(1)) * (1 if m.group(2) == "after" else -1)) if m else None
    want = 1000 * (delay + rise * math.log(2))      # half way up
    if measured is None or abs(measured - want) > 12:
        fails.append(f"measured {measured} ms, want {want:.0f} +- 12")
    if measured is not None and f"set it to {int(round((40 + measured) / 10.0)) * 10} ms earlier" not in out:
        fails.append("the suggested Light timing isn't 40 + the delay, to the nearest 10 ms")
    m = re.search(r"brightens in about (\d+) ms", out)
    if not m or abs(int(m.group(1)) - 1000 * rise * math.log(9)) > 20:
        fails.append(f"rise time {m and m.group(1)} ms, want about {1000 * rise * math.log(9):.0f}")

    levels = [(0.0, 1.5, 0.1), (1.5, 3.0, 1.0), (3.0, 4.5, 0.5)]
    vid2 = os.path.join(tmp, "steps.mp4")
    make(vid2, 4.5, lambda t: next(b for a, z, b in levels if a <= t < z), [])
    out2 = subprocess.run([sys.executable, TOOL, vid2, "--steps"], capture_output=True, text=True).stdout
    print("\n".join("  " + l for l in out2.splitlines()))
    got = [float(x) for x in re.findall(r"(\d+\.\d)%", out2)]
    if len(got) != 3 or abs(got[0]) > 3 or abs(got[1] - 100) > 3 or abs(got[2] - 44) > 6:
        fails.append(f"steps: {got}, want about 0, 100, 44 (the middle level's share of the range)")
    shutil.rmtree(tmp)
    for f in fails:
        print("FAIL " + f)
    print("lamp video test: " + ("ok" if not fails else f"{len(fails)} failed"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
