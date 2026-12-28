# SPDX-License-Identifier: GPL-3.0-or-later
# Nonsense settings folders through the sanitized service (test/safety_check.sh): every run must finish, log
# "analyzed", leave no sanitizer report, and keep within the logged max_changes_per_s (clamped to 1-25) lamp commands
# in any second.
#   fuzz_settings.py SERVICE SONG COVER OUT_DIR RUNS
import os, random, re, subprocess, sys, tempfile
binary, song, cover, out = sys.argv[1:5]
keys = ("art_colors art_dir art_max_colors art_vivid auto_drive_calm auto_intensity auto_lead_ms band_smoothing_ms bands "
        "beat_avg_ms beat_high_hz beat_low_hz beat_step brightness_curve brightness_fixed brightness_max brightness_min "
        "debug eff_color_high eff_color_low eff_high eff_low eff_source eff_unit effect_color1 effect_color2 "
        "effect_speed enabled fast_changes fast_rate flash_ms flash_on_beat gauge_brightness gauge_dim idle_seconds lamp_test "
        "loudness_range_db max_changes_per_s min_beat_ms min_interval_ms mode override_drive_mode palette pedal_color_high pedal_color_low pedal_high pedal_low power_color_high "
        "power_color_low power_color_zero power_high power_low preset pulse_color pulse_decay pulse_set_car sensitivity "
        "silence_db skip_white speed_color_high speed_color_low speed_high speed_limit speed_low speed_unit switch_margin").split()
modes = "alternate auto beat breathe christmas efficiency nightdrive pedal power pulse rainbow solid spectrum speed".split()
words = "on off kia hyundai auto km mi mph subtle balanced lively driving steady small medium large slow fast own repo".split()
rnd = random.Random(1222)
def junk():
    c = rnd.randrange(14)
    return [lambda: "", lambda: " ", lambda: str(rnd.randint(-10**6, 10**6)), lambda: str(rnd.choice([-2**63, 2**31, 2**63, -1, 0, 1])),
            lambda: rnd.choice(["1e309", "nan", "-inf", "0x7f", "12abc", "--5", "+"]), lambda: rnd.choice(words),
            lambda: "#" + "".join(rnd.choice("0123456789abcdefxyz") for _ in range(rnd.randint(0, 8))),
            lambda: " ".join("%d-%d:#%06x" % (rnd.randint(-100, 30000), rnd.randint(-100, 30000), rnd.randrange(1 << 24)) for _ in range(rnd.randint(1, 30))),
            lambda: "x" * rnd.randint(200, 20000), lambda: "".join(chr(rnd.randrange(1, 256)) for _ in range(rnd.randint(1, 400))),
            lambda: "\n".join(str(rnd.randint(0, 99)) for _ in range(5)), lambda: rnd.choice(modes),
            lambda: str(rnd.uniform(-1e6, 1e6)), lambda: "%d-%d:" % (rnd.randint(0, 99), rnd.randint(0, 99))][c]()
results = {"ok": 0, "bad": 0}
peak_all = 0
for i in range(int(sys.argv[5])):
    d = tempfile.mkdtemp(prefix="set%03d-" % i, dir=out)
    with open(os.path.join(d, "mode"), "w", encoding="latin-1") as f: f.write(rnd.choice(modes) if rnd.random() < 0.85 else junk())
    cap = None
    for k in rnd.sample(keys, rnd.randint(5, 30)):
        if k in ("mode", "art_dir"): continue
        v = junk()
        with open(os.path.join(d, k), "w", encoding="latin-1") as f: f.write(v + ("\n" if rnd.random() < 0.7 else ""))
        if k == "max_changes_per_s": cap = v
    env = dict(os.environ, AP_PARK=str(rnd.randint(0, 1)), AP_SPEED=str(rnd.choice([0, 30, 60, 140, 400, -5])))
    args = [binary, "--analyze", song, d] + ([cover] if rnd.random() < 0.5 else [])
    try:
        r = subprocess.run(args, env=env, capture_output=True, timeout=120)
        text = r.stdout.decode("latin-1")
        ok = r.returncode == 0 and "analyzed" in text
    except subprocess.TimeoutExpired:
        ok, text = False, "TIMEOUT"
    ts = sorted(int(m) for m in re.findall(r" DRY [^\n]* t=(\d+)", text))
    j = peak = 0
    for k, t in enumerate(ts):
        while ts[j] <= t - 1000: j += 1
        peak = max(peak, k - j + 1)
    m = re.search(r"no more than (\d+) lamp commands a second", text)
    allowed = int(m.group(1)) if m else 10
    if peak > allowed or allowed > 25: ok = False
    peak_all = max(peak_all, peak)
    results["ok" if ok else "bad"] += 1
    if not ok: print("BAD", d, r.returncode if text != "TIMEOUT" else "timeout", "peak", peak, "allowed", allowed, text[-300:])
print("settings fuzz: %d runs fine, %d bad; highest per-second peak %d" % (results["ok"], results["bad"], peak_all))
sys.exit(1 if results["bad"] else 0)
