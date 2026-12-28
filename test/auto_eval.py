#!/usr/bin/env python3
"""Judge the lighting modes on the synthetic songs (test/make_songs.py), off the car.

    python3 test/auto_eval.py build/ambientd-host build/songs [preset ...] [--check]

Presets: names of presets/<name>.conf or test/presets/<name>/ (default: auto spectrum kick beat). For each
song it runs `ambientd --analyze` and reads the lamp commands (DRY lines) it would have sent. Measures:
  beatF     F-measure of light events (a colour change, or brightness up 2+ levels) against the song's beats, within
            70 ms, in the parts with drums: does the light move with the beat, and only then?
  sect      share of section changes (verse to chorus, a drop, a break) answered by a colour change within a beat
  contrast  average brightness level in peak sections minus calm ones (0..10 scale): does a chorus look bigger?
  calm/pk   colour changes a minute in calm and in peak sections: calm should be slower
  flick     colours shown for less than 150 ms (flicker)
  max/s     most lamp commands in any one second (HMG-API's guard allows 10)
  tail      commands sent more than 2.5 s into the silence after a song (the last notes ring on for a while)
  quiet     (pop124quiet) average level difference from pop124: the same song 18 dB quieter should look the same
  talk      (the talk song) share of its talk, after the first 8 s, that Auto calls talk; and colour changes a minute
            while it does (talk should hold one colour). Talk heard in music is a false alarm, counted from 8 s into
            music that follows talk (Auto takes a few seconds to hear that a song has started)
--check: exit 1 unless Auto meets its targets (the test suite runs this).
"""
import glob
import json
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)


def preset_dir(name, tmp):
    d = os.path.join(HERE, "presets", name)
    if os.path.isdir(d):
        return d
    conf = os.path.join(ROOT, "presets", name + ".conf")
    d = os.path.join(tmp, name)
    os.makedirs(d, exist_ok=True)
    for line in open(conf):
        line = line.strip()
        if line and not line.startswith("#") and "=" in line:
            k, v = line.split("=", 1)
            open(os.path.join(d, k.strip()), "w").write(v.strip() + "\n")
    return d


def run(host, raw, pdir):
    os.environ.setdefault("AP_FAST", "25")   # what is heard, and when the light answers, is tested without the pacing of fast light changes: rate_test.py has that
    out = subprocess.run([host, "--analyze", raw, pdir], capture_output=True, text=True, check=True).stdout
    cmds = []          # (t_ms, kind, value)
    for line in out.splitlines():
        m = re.search(r"DRY rgb (\d+) (\d+) (\d+) t=(\d+)", line)
        if m:
            cmds.append((int(m.group(4)), "c", (int(m.group(1)), int(m.group(2)), int(m.group(3)))))
            continue
        m = re.search(r"DRY config mode 5 data (\d+) t=(\d+)", line)
        if m:
            cmds.append((int(m.group(2)), "b", int(m.group(1)) - 1))
            continue
        m = re.search(r"AUTO tier (\w+) t=(\d+)", line)
        if m:
            cmds.append((int(m.group(2)), "t", m.group(1)))
        m = re.search(r"AUTO talk (on|off) t=(\d+)", line)
        if m:
            cmds.append((int(m.group(2)), "k", m.group(1) == "on"))
    return cmds


def measure(cmds, truth):
    secs = truth["sections"]
    beats = [b * 1000 for b in truth["beats"]]
    sp = 60000.0 / truth["bpm"]
    drum = [(s["start"] * 1000, s["end"] * 1000) for s in secs if any(s["start"] <= b < s["end"] for b in truth["beats"])]
    in_drum = lambda t: any(a - 70 <= t < b + 70 for a, b in drum)
    # light events
    events, level, colour = [], None, None
    for t, k, v in cmds:
        if k in ("t", "k"):
            continue
        if k == "c":
            if colour is not None and v != colour:
                events.append(t)
            colour = v
        else:
            if level is not None and v - level >= 2:
                events.append(t)
            level = v
    ev = sorted(set(events))
    dev = [t for t in ev if in_drum(t)]
    hit_beats = sum(1 for b in beats if any(abs(t - b) <= 70 for t in dev))
    good_ev = sum(1 for t in dev if any(abs(t - b) <= 70 for b in beats))
    R = hit_beats / len(beats) if beats else 0
    P = good_ev / len(dev) if dev else 0
    F = 2 * P * R / (P + R) if P + R else 0
    # section changes answered by a colour change
    cchanges, colour = [], None
    for t, k, v in cmds:
        if k == "c":
            if colour is not None and v != colour:
                cchanges.append(t)
            colour = v
    bounds = [s["start"] * 1000 for s in secs[1:] if s["energy"] != "silence"]
    sect = sum(1 for b in bounds if any(b - 150 <= t <= b + 1.5 * sp + 100 for t in cchanges)) / len(bounds) if bounds else 1
    # brightness over time
    end = secs[-1]["end"] * 1000

    def mean_level(a, b):
        cur, last, acc = None, a, 0.0
        tot = 0.0
        for t, k, v in cmds:
            if k != "b":
                continue
            if t <= a:
                cur = v
                continue
            if t >= b:
                break
            if cur is not None:
                acc += cur * (t - last); tot += t - last
            cur, last = v, t
        if cur is not None:
            acc += cur * (b - last); tot += b - last
        return acc / tot if tot else 0

    def per(energy):
        ss = [s for s in secs if s["energy"] == energy]
        if not ss:
            return None, None
        dur = sum(s["end"] - s["start"] for s in ss)
        lv = sum(mean_level(s["start"] * 1000, s["end"] * 1000) * (s["end"] - s["start"]) for s in ss) / dur
        n = sum(1 for t in cchanges for s in ss if s["start"] * 1000 <= t < s["end"] * 1000)
        return lv, n / (dur / 60)
    calm_lv, calm_rate = per("calm")
    peak_lv, peak_rate = per("peak")
    contrast = (peak_lv - calm_lv) if peak_lv is not None and calm_lv is not None else None
    # flicker: a colour that lasted under 150 ms
    ct = [t for t, k, v in cmds if k == "c"]
    flick = sum(1 for a, b in zip(ct, ct[1:]) if b - a < 150)
    # rate
    ts = sorted(t for t, k, v in cmds if k in ("c", "b"))
    mx, j = 0, 0
    for i in range(len(ts)):
        while ts[i] - ts[j] >= 1000:
            j += 1
        mx = max(mx, i - j + 1)
    sil = [s for s in secs if s["energy"] == "silence"]
    tail = sum(1 for t in ts for s in sil if t > s["start"] * 1000 + 2500) if sil else 0   # the last notes ring on
    # Auto's own idea of how much is going on, against the song's labels (the first 3 s of each section excused)
    tiers = [(t, v) for t, k, v in cmds if k == "t"]
    tier_ok = None
    if tiers:
        ok = tot = 0
        for s in secs:
            if s["energy"] == "talk":
                continue
            for ms in range(int(s["start"] * 1000) + 3000, int(s["end"] * 1000), 100):
                cur = None
                for t, v in tiers:
                    if t > ms: break
                    cur = v
                tot += 1; ok += cur == s["energy"]
        tier_ok = ok / tot if tot else None
    # talk: Auto's own "talk on/off", against the song's talk sections
    talks = [(t, v) for t, k, v in cmds if k == "k"]
    def talk_at(ms):
        cur = False
        for t, v in talks:
            if t > ms: break
            cur = v
        return cur
    talk_hit = talk_false = None
    tsecs = [s for s in secs if s["energy"] == "talk"]
    if tsecs:
        pts = [ms for s in tsecs for ms in range(int(s["start"] * 1000) + 8000, int(s["end"] * 1000), 100)]
        talk_hit = sum(talk_at(ms) for ms in pts) / len(pts) if pts else None
    # music: from 8 s into a part that follows talk (Auto takes a few seconds to hear the music has started)
    other = [ms for i, s in enumerate(secs) if s["energy"] not in ("talk", "silence")
             for ms in range(int(s["start"] * 1000) + (8000 if i and secs[i - 1]["energy"] == "talk" else 0), int(s["end"] * 1000), 100)]
    talk_false = sum(talk_at(ms) for ms in other) / len(other) if other else 0
    on_ms = sum(100 for ms in range(0, int(end), 100) if talk_at(ms))
    talk_cc = sum(1 for t in cchanges if talk_at(t - 1)) / (on_ms / 60000) if on_ms else None
    return {"talk": talk_hit, "talk_false": talk_false, "talk_cc": talk_cc, "tier": tier_ok, "beatF": F, "P": P, "R": R, "sect": sect, "contrast": contrast, "calm_rate": calm_rate,
            "peak_rate": peak_rate, "flick": flick, "max_s": mx, "tail": tail, "mean": mean_level(0, end), "n": len(cmds)}


def fmt(v, f="{:.2f}"):
    return "  -  " if v is None else f.format(v)


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    check = "--check" in sys.argv
    host, songs = args[0], args[1]
    presets = args[2:] or ["auto", "spectrum", "kick", "beat"]
    tmp = tempfile.mkdtemp()
    res = {}
    for raw in sorted(glob.glob(os.path.join(songs, "*.raw"))):
        name = os.path.basename(raw)[:-4]
        truth = json.load(open(raw[:-4] + ".json"))
        print(f"\n{name} ({truth['bpm']} BPM)")
        print(f"  {'preset':10} {'beatF':>6} {'(P/R)':>10} {'sect':>5} {'contrast':>8} {'calm/pk':>11} {'flick':>5} {'max/s':>5} {'tail':>4} {'tier':>5}")
        for p in presets:
            m = measure(run(host, raw, preset_dir(p, tmp)), truth)
            res[(name, p)] = m
            print(f"  {p:10} {m['beatF']:6.2f} {m['P']:5.2f}/{m['R']:4.2f} {m['sect']:5.2f} {fmt(m['contrast'], '{:8.1f}')} "
                  f"{fmt(m['calm_rate'], '{:5.1f}')}/{fmt(m['peak_rate'], '{:<5.1f}')} {m['flick']:5d} {m['max_s']:5d} {m['tail']:4d} {fmt(m['tier'], '{:5.2f}')}")
    if ("talk", presets[0]) in res:
        print("\ntalk (share of the talk Auto calls talk after its first 8 s; colour changes a minute while it does):")
        for p in presets:
            m = res[("talk", p)]
            print(f"  {p:10} {fmt(m['talk'], '{:.2f}')}  {fmt(m['talk_cc'], '{:.1f}')} a minute")
    if ("pop124", presets[0]) in res:
        print("\nquiet master (pop124quiet vs pop124, average level difference):")
        for p in presets:
            if ("pop124quiet", p) in res:
                print(f"  {p:10} {res[('pop124quiet', p)]['mean'] - res[('pop124', p)]['mean']:+.1f}")
    names = sorted({n for n, _ in res})
    print("\naverage over the songs:")
    print(f"  {'preset':10} {'beatF':>6} {'sect':>5} {'contrast':>8} {'calm/pk':>11} {'flick':>5}")
    avg = {}
    for p in presets:
        rows = [res[(n, p)] for n in names if n != "talk"]   # the talk song has its own lines above
        a = lambda k: sum(r[k] for r in rows if r[k] is not None) / max(1, sum(1 for r in rows if r[k] is not None))
        avg[p] = {k: a(k) for k in ("beatF", "sect", "contrast", "calm_rate", "peak_rate", "flick")}
        avg[p]["max_s"] = max(r["max_s"] for r in rows)
        avg[p]["tail"] = max(r["tail"] for r in rows)
        print(f"  {p:10} {avg[p]['beatF']:6.2f} {avg[p]['sect']:5.2f} {avg[p]['contrast']:8.1f} "
              f"{avg[p]['calm_rate']:5.1f}/{avg[p]['peak_rate']:<5.1f} {avg[p]['flick']:5.1f}")
    if not check:
        return 0
    a = avg.get("auto")
    fails = []
    if a is None:
        fails.append("auto wasn't measured")
    else:
        older = [p for p in presets if not p.startswith("auto")]
        best_other = max(avg[p]["beatF"] for p in older) if older else 0
        if a["beatF"] < max(0.75, best_other): fails.append(f"beatF {a['beatF']:.2f} (others' best {best_other:.2f}, target 0.75)")
        if a["sect"] < 0.75: fails.append(f"sections answered {a['sect']:.2f} (target 0.75)")
        if a["contrast"] < 2.5: fails.append(f"peak-calm contrast {a['contrast']:.1f} (target 2.5)")
        if a["calm_rate"] >= a["peak_rate"]: fails.append("calm changes colour as often as peaks")
        if a["flick"] > 1: fails.append(f"flicker {a['flick']:.1f} a song")
        if a["max_s"] > 10: fails.append(f"{a['max_s']} commands in one second")
        if a["tail"] > 0: fails.append(f"{a['tail']} commands in the silence after a song")
        tk = res.get(("talk", "auto"))
        if tk and (tk["talk"] is None or tk["talk"] < 0.7): fails.append(f"talk heard as talk {tk['talk']} of the time (target 0.7)")
        if tk and tk["talk_cc"] is not None and tk["talk_cc"] > 2: fails.append(f"{tk['talk_cc']:.1f} colour changes a minute during talk")
        worst = max(((r["talk_false"], n) for (n, p), r in res.items() if p == "auto"), default=(0, ""))
        if worst[0] > 0.02: fails.append(f"music heard as talk {worst[0]:.0%} of the time ({worst[1]})")
        q = res.get(("pop124quiet", "auto")), res.get(("pop124", "auto"))
        if all(q) and abs(q[0]["mean"] - q[1]["mean"]) > 1.0: fails.append(f"quiet master off by {q[0]['mean'] - q[1]['mean']:+.1f} levels")
    for f in fails:
        print("FAIL auto: " + f)
    print("auto evaluation: " + ("passed" if not fails else f"{len(fails)} target(s) missed"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
