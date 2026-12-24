#!/usr/bin/env python3
"""See and hear a lighting preset on a song, off the car: one HTML page that plays the song while a strip shows what the
ambient light would do, for each preset side by side, with the colour timeline under it.

    python3 tools/preview.py <song> [--cover art.jpg] [--presets auto,spectrum] [--out page.html] [--host build/ambientd-host]
    python3 tools/preview.py --folder <folder of songs> [--presets ...] [--out <folder for the pages>]

<song>: any file macOS can decode (mp3, m4a, wav, aiff, ...) or a .raw from test/make_songs.py (with its .json, the
sections are marked). The page runs on its own (the audio is inside it), in any browser. It runs the same ambientd the
car gets, built for the Mac, in its analysis mode: the commands are the ones the car would be sent.
--folder: a page for every song in the folder, and an index.html listing them (default: build/preview/<folder name>/).
The cover is the song's own embedded artwork (with ffmpeg), else cover.jpg or folder.jpg beside it, else none (Auto then
uses its own colours, as in the car with no art). Next to each page, <song>.auto.txt: what Auto heard (its tempo, the
song's parts, talk), for looking up a moment that looked wrong.
Default presets: Auto as it ships (Balanced), Auto as it is while driving (auto_driving: Balanced out of Park, with
Calmer while driving on) and Auto Expressive (auto_lively). auto_subtle shows Subtle.
Each page has Mark this moment and a notes box (kept in the browser), and Copy notes to take them along.
What it can't show: the lamp's own fade and delay and how its brightness steps look. It shows colour changes with a
short fade, and brightness levels 1-10 in equal steps.
Needs macOS's afconvert (or ffmpeg) for anything but .raw songs, and for the page's audio. Songs downloaded from Apple
Music are copy-protected and can't be read: use purchased (iTunes Store), CD or MP3 copies.
"""
import argparse
import base64
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def engine_version():
    """The version the Mac copy of ambientd is built from (VERSION, the one place it is set)."""
    try:
        return open(os.path.join(ROOT, "VERSION")).read().strip() or "?"
    except OSError:
        return "?"
TITLES = {"auto": "Auto · Balanced (as it ships)", "auto_subtle": "Auto · Subtle", "auto_driving": "Auto · While driving", "auto_lively": "Auto · Expressive",
          "album": "Album Art", "spectrum": "Warm", "gentle": "Gentle", "kick": "Kick Flash",
          "pulse": "Soft Pulse", "beat": "Cinematic"}
AUDIO_EXT = (".mp3", ".m4a", ".m4b", ".aac", ".wav", ".aif", ".aiff", ".caf", ".flac", ".mp4", ".alac", ".m4p")


class SongError(Exception):
    pass


def preset_dir(name, tmp):
    if name == "auto_driving":            # Auto as it ships; timeline() runs it out of Park
        name = "auto"
    for d in (os.path.join(ROOT, "test", "presets", name),):
        if os.path.isdir(d):
            return d
    conf = os.path.join(ROOT, "presets", name + ".conf")
    if not os.path.exists(conf):
        sys.exit(f"no preset {name}")
    d = os.path.join(tmp, "p-" + name)
    os.makedirs(d, exist_ok=True)
    for line in open(conf):
        line = line.strip()
        if line and not line.startswith("#") and "=" in line:
            k, v = line.split("=", 1)
            open(os.path.join(d, k.strip()), "w").write(v.strip() + "\n")
    return d


def timeline(host, raw, pdir, cover, log=None, park="1"):
    cmd = [host, "--analyze", raw, pdir] + ([cover] if cover else [])
    env = dict(os.environ, AP_PARK=park)      # the analysis reads Park from AP_PARK (1: in Park)
    out = subprocess.run(cmd, capture_output=True, text=True, check=True, env=env).stdout
    if log is not None:
        log.extend(out.splitlines())
    colours, levels, palette = [], [], ""
    for line in out.splitlines():
        m = re.search(r"DRY rgb (\d+) (\d+) (\d+) t=(\d+)", line)
        if m:
            colours.append([int(m.group(4)), int(m.group(1)), int(m.group(2)), int(m.group(3))])
            continue
        m = re.search(r"DRY config mode 5 data (\d+) t=(\d+)", line)
        if m:
            levels.append([int(m.group(2)), int(m.group(1)) - 1])
            continue
        m = re.search(r"(artwork: .*|Auto colours .*)$", line)
        if m:
            palette = m.group(1)
    return colours, levels, palette


def summary(colours, levels, dur_ms):
    """Plain-words facts for the page: each colour's share of the song, and how often colour and brightness change."""
    share = {}
    for i, (t, r, g, b) in enumerate(colours):
        end = colours[i + 1][0] if i + 1 < len(colours) else dur_ms
        share[(r, g, b)] = share.get((r, g, b), 0) + max(0, min(end, dur_ms) - t)
    tot = sum(share.values()) or 1
    top = sorted(share.items(), key=lambda kv: -kv[1])[:8]
    changes = sum(1 for a, b in zip(colours, colours[1:]) if a[1:] != b[1:])
    lv = [l for _, l in levels]
    return {"swatches": [[r, g, b, round(100 * v / tot)] for (r, g, b), v in top],
            "changes": changes, "per_min": round(changes / (dur_ms / 60000), 1) if dur_ms else 0,
            "lv_min": min(lv) if lv else None, "lv_max": max(lv) if lv else None}


def thumbnail(path, tmp):
    """The cover as a small data URI for the page (macOS sips), or None."""
    out = os.path.join(tmp, "cover.jpg")
    try:
        subprocess.run(["sips", "-Z", "160", "-s", "format", "jpeg", path, "--out", out], check=True, capture_output=True)
        return "data:image/jpeg;base64," + base64.b64encode(open(out, "rb").read()).decode()
    except (OSError, subprocess.CalledProcessError):
        return None


def decode(song, tmp):
    """The song as raw S16LE stereo 48 kHz (what ambientd analyses)."""
    if song.lower().endswith(".m4p"):
        raise SongError("copy-protected (a song downloaded from Apple Music): use a purchased, CD or MP3 copy")
    raw = os.path.join(tmp, "song.raw")
    caf = os.path.join(tmp, "song.caf")
    r = subprocess.run(["afconvert", "-f", "caff", "-d", "LEI16@48000", "-c", "2", song, caf], capture_output=True, text=True)
    if r.returncode == 0:
        b = open(caf, "rb").read()    # strip the CAF header: find the data chunk
        i = b.find(b"data")
        size = int.from_bytes(b[i + 4:i + 12], "big")
        open(raw, "wb").write(b[i + 16:] if size <= 0 or size > len(b) else b[i + 16:i + 12 + size])
        return raw
    if shutil.which("ffmpeg"):
        r2 = subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", song, "-f", "s16le", "-ac", "2", "-ar", "48000", raw],
                            capture_output=True, text=True)
        if r2.returncode == 0 and os.path.getsize(raw) > 48000 * 4:
            return raw
        if "drm" in (r2.stderr + r.stderr).lower() or "protected" in (r2.stderr + r.stderr).lower():
            raise SongError("copy-protected: use a purchased, CD or MP3 copy")
    raise SongError("can't be read: " + (r.stderr.strip().splitlines() or ["unknown format"])[-1])


def find_cover(song, tmp):
    """The song's embedded artwork (ffmpeg), else cover.jpg / folder.jpg / front.jpg beside it."""
    if shutil.which("ffmpeg"):
        out = os.path.join(tmp, "embedded.jpg")
        r = subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", song, "-an", "-map", "0:v:0", "-frames:v", "1", out],
                           capture_output=True)
        if r.returncode == 0 and os.path.exists(out) and os.path.getsize(out) > 1000:
            return out
    d = os.path.dirname(os.path.abspath(song))
    for n in ("cover.jpg", "cover.png", "folder.jpg", "front.jpg", "Cover.jpg", "Folder.jpg"):
        if os.path.exists(os.path.join(d, n)):
            return os.path.join(d, n)
    return None


def auto_summary(lines, dur):
    """What Auto heard, in words: tempo from the beats it acted on, its tiers, sections and talk, by time."""
    beats = [int(m.group(1)) for l in lines for m in [re.search(r"AUTO beat(?: bar)? t=(\d+)", l)] if m]
    gaps = sorted(b - a for a, b in zip(beats, beats[1:]) if 200 < b - a < 1100)
    out = [f"length {mmss(dur)}"]
    out.append(f"tempo: about {60000 / gaps[len(gaps) // 2]:.0f} BPM (from {len(beats)} beats Auto acted on)" if gaps
               else "tempo: none found (no steady beat)")
    for l in lines:
        m = re.search(r"(Auto colours .*)$", l)
        if m:
            out.append(m.group(1))
            break
    out.append("")
    out.append("what Auto heard, by time:")
    words = {"section": "a new part: a new colour", "talk on": "talk: one colour, steady", "talk off": "music again",
             "tier silence": "silence", "tier calm": "a quiet part (no drums): breathing",
             "tier groove": "a groove (a beat with drums): pulses", "tier peak": "a loud part: the biggest pulses"}
    talking = False
    for l in lines:
        m = re.search(r"AUTO (tier \w+|section|talk on|talk off) t=(\d+)", l)
        if m:
            k = m.group(1)
            talking = k == "talk on" or (talking and k != "talk off")
            if talking and k not in ("talk on",):
                continue                          # while it's talk, the light holds still whatever the level
            out.append(f"  {mmss(int(m.group(2)) / 1000)}  {words.get(k, k)}")
    return "\n".join(out) + "\n"


def mmss(sec):
    return f"{int(sec // 60)}:{int(sec % 60):02d}"


def make_page(song, out, a, cover=None):
    tmp = tempfile.mkdtemp()
    name = os.path.splitext(os.path.basename(song))[0]
    if song.endswith(".raw"):
        raw = song
        wav = os.path.join(tmp, "song.wav")   # for the page's audio: the raw samples in a WAV header
        import wave
        with wave.open(wav, "wb") as w:
            w.setnchannels(2); w.setsampwidth(2); w.setframerate(48000); w.writeframes(open(raw, "rb").read())
        src = wav
    else:
        raw = decode(song, tmp)
        src = song
        if cover is None:
            cover = find_cover(song, tmp)
    page_audio = os.path.join(tmp, "page." + a.audio)
    if a.audio == "m4a":
        cmd = ["afconvert", "-f", "m4af", "-d", "aac", "-b", "128000", src if not src.endswith(".m4p") else raw, page_audio]
    else:
        cmd = ["afconvert", "-f", "WAVE", "-d", "LEI16@22050", "-c", "1", src, page_audio]
    if subprocess.run(cmd, capture_output=True).returncode != 0:       # afconvert can't read it: from the raw samples
        wav = os.path.join(tmp, "song.wav")
        import wave
        with wave.open(wav, "wb") as w:
            w.setnchannels(2); w.setsampwidth(2); w.setframerate(48000); w.writeframes(open(raw, "rb").read())
        cmd[-2] = wav
        subprocess.run(cmd, check=True, capture_output=True)
    audio = base64.b64encode(open(page_audio, "rb").read()).decode()
    truth = song[:-4] + ".json" if song.endswith(".raw") else None
    sections = json.load(open(truth))["sections"] if truth and os.path.exists(truth) else []
    dur = os.path.getsize(raw) / 4 / 48000
    presets, log = [], []
    for p in [x.strip() for x in a.presets.split(",") if x.strip()]:
        c, l, pal = timeline(a.host, raw, preset_dir(p, tmp), cover, log if p == "auto" or (not log and p.startswith("auto")) else None,
                             park="0" if p == "auto_driving" else "1")
        presets.append({"id": p, "title": TITLES.get(p, p.capitalize()), "colours": c, "levels": l, "palette": pal,
                        "summary": summary(c, l, dur * 1000)})
    data = {"name": name, "version": engine_version(), "duration": dur, "sections": sections, "presets": presets,
            "cover": cover and os.path.basename(cover), "cover_img": cover and thumbnail(cover, tmp)}
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    html = PAGE.replace("__TITLE__", "Ambient+ preview: " + name).replace("__DATA__", json.dumps(data)).replace("__AUDIO__", audio).replace("__MIME__", "audio/mp4" if a.audio == "m4a" else "audio/wav")
    open(out, "w").write(html)
    text = auto_summary(log, dur) if log else ""
    if text:
        open(out[:-5] + ".auto.txt", "w").write(name + "\n" + text)
    shutil.rmtree(tmp, ignore_errors=True)
    talk = next((l.strip().split()[0] for l in text.splitlines() if "talk: one colour" in l), None)
    line = f"talk from {talk}: one colour, steady" if talk else (text.splitlines()[1] if text else "")
    return {"name": name, "page": os.path.basename(out), "cover": data["cover_img"], "summary": line}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("song", nargs="?")
    ap.add_argument("--folder", help="a page for every song in this folder, and an index.html")
    ap.add_argument("--cover")
    ap.add_argument("--presets", default="auto,auto_driving,auto_lively")
    ap.add_argument("--out")
    ap.add_argument("--host", default=os.path.join(ROOT, "build", "ambientd-host"))
    ap.add_argument("--audio", choices=["m4a", "wav"], default="m4a",
                    help="the page's audio: m4a (small) or wav (mono 22 kHz: plays and shares everywhere)")
    a = ap.parse_args()
    if not os.path.exists(a.host):
        sys.exit(f"no {a.host}: run ./build.sh test first (it builds the Mac copy of ambientd)")
    if a.folder:
        songs = sorted(f for f in os.listdir(a.folder) if f.lower().endswith(AUDIO_EXT) and not f.startswith("."))
        if not songs:
            sys.exit(f"no songs in {a.folder} (looked for {', '.join(AUDIO_EXT)})")
        outdir = a.out or os.path.join(ROOT, "build", "preview", os.path.basename(os.path.abspath(a.folder)))
        rows = []
        for k, f in enumerate(songs, 1):
            name = os.path.splitext(f)[0]
            safe = re.sub(r"[^A-Za-z0-9._-]+", "_", name).strip("_") or f"song{k}"
            print(f"[{k}/{len(songs)}] {f}", flush=True)
            try:
                rows.append(make_page(os.path.join(a.folder, f), os.path.join(outdir, safe + ".html"), a))
            except (SongError, subprocess.CalledProcessError) as e:
                print(f"    skipped: {e}")
                rows.append({"name": name, "page": None, "cover": None, "summary": f"skipped: {e}"})
        open(os.path.join(outdir, "index.html"), "w").write(index_page(os.path.basename(os.path.abspath(a.folder)), rows))
        print(os.path.join(outdir, "index.html"))
        return
    if not a.song:
        ap.error("a song, or --folder")
    name = os.path.splitext(os.path.basename(a.song))[0]
    out = a.out or os.path.join(ROOT, "build", "preview", name + ".html")
    try:
        make_page(a.song, out, a, a.cover)
    except SongError as e:
        sys.exit(f"{a.song}: {e}")
    print(out)


def index_page(title, rows):
    esc = lambda x: (x or "").replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;").replace('"', "&quot;")
    items = []
    for r in rows:
        img = f'<img src="{r["cover"]}" alt="">' if r["cover"] else '<span class="none">no art</span>'
        link = f'<a href="{esc(r["page"])}">{esc(r["name"])}</a>' if r["page"] else f'<span>{esc(r["name"])}</span>'
        items.append(f'<li>{img}<div>{link}<small>{esc(r["summary"])}</small></div></li>')
    return INDEX.replace("__TITLE__", esc(title)).replace("__ITEMS__", "\n".join(items))


INDEX = r"""<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>Ambient+: __TITLE__</title>
<style>
:root { color-scheme: dark; }
body { margin: 0; background: #0a0c0f; color: #d9dee4; font: 16px/1.5 -apple-system, system-ui, sans-serif; }
main { max-width: 900px; margin: 0 auto; padding: 28px 24px 48px; }
h1 { font-size: 24px; margin: 0 0 6px; }
p { color: #aab3bd; }
ol { padding: 0; list-style: none; }
li { display: flex; gap: 14px; align-items: center; padding: 10px 0; border-bottom: 1px solid #1d2228; }
li img, .none { width: 56px; height: 56px; border-radius: 6px; object-fit: cover; flex: none; }
.none { display: grid; place-items: center; background: #15181d; color: #6e7781; font-size: 11px; }
li div { display: flex; flex-direction: column; }
a { color: #7cc4ff; font-weight: 600; text-decoration: none; }
small { color: #8b949e; }
</style></head><body><main>
<h1>Ambient+: __TITLE__</h1>
<p>One page per song. On each: press play and watch the three Auto settings side by side. When something looks
wrong, press <b>Mark this moment</b> and say what. When you're done with a song, press <b>Copy notes</b> to
keep them.</p>
<ol>
__ITEMS__
</ol>
</main></body></html>
"""


PAGE = r"""<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>__TITLE__</title>
<style>
:root { color-scheme: dark; }
body { margin: 0; background: #0a0c0f; color: #d9dee4; font: 15px/1.45 -apple-system, system-ui, sans-serif; }
main { max-width: 1100px; margin: 0 auto; padding: 28px 24px 48px; }
h1 { font-size: 22px; font-weight: 600; margin: 0 0 4px; }
.sub { color: #8b949e; margin: 0 0 18px; }
audio { width: 100%; margin: 6px 0 22px; }
.preset { margin: 0 0 26px; }
.head { display: flex; align-items: baseline; gap: 12px; margin-bottom: 8px; }
.head b { font-size: 17px; }
.head span { color: #8b949e; font-size: 13px; }
.cabin { position: relative; height: 150px; border-radius: 16px; overflow: hidden;
         background: linear-gradient(180deg, #15181d 0%, #0d0f12 70%); border: 1px solid #1d2228; }
.dash { position: absolute; left: 3%; right: 3%; top: 62px; height: 5px; border-radius: 3px; }
.door { position: absolute; top: 96px; width: 22%; height: 4px; border-radius: 2px; }
.door.l { left: 3%; } .door.r { right: 3%; }
.wash { position: absolute; inset: 0; pointer-events: none; }
.lamp { transition: background-color 110ms linear, box-shadow 110ms linear, opacity 110ms linear; }
canvas { display: block; width: 100%; height: 86px; margin-top: 8px; border-radius: 8px; background: #12151a; cursor: pointer; }
.top { display: flex; gap: 16px; align-items: center; }
.top img { width: 72px; height: 72px; border-radius: 8px; object-fit: cover; }
.howto { background: #12151a; border: 1px solid #1d2228; border-radius: 10px; padding: 10px 14px; font-size: 13px; color: #aab3bd; margin: 0 0 22px; }
.howto b { color: #d9dee4; font-weight: 600; }
.facts { display: flex; flex-wrap: wrap; align-items: center; gap: 6px 14px; font-size: 13px; color: #8b949e; margin: -2px 0 8px; }
.sw { display: inline-flex; align-items: center; gap: 4px; }
.sw i { width: 14px; height: 14px; border-radius: 3px; display: inline-block; border: 1px solid #ffffff22; }
.note { color: #8b949e; font-size: 13px; margin-top: 28px; }
.notes { display: grid; gap: 8px; margin: -10px 0 22px; }
.notes .row { display: flex; gap: 10px; align-items: center; flex-wrap: wrap; }
.notes button { font: inherit; font-size: 15px; color: #0a0c0f; background: #7cc4ff; border: 0; border-radius: 8px; padding: 9px 14px; cursor: pointer; }
.notes button.quiet { background: #1d2228; color: #d9dee4; }
.notes textarea { font: 15px/1.45 ui-monospace, Menlo, monospace; background: #12151a; color: #d9dee4; border: 1px solid #2a3038; border-radius: 8px; padding: 8px 10px; min-height: 84px; }
.notes span { color: #8b949e; font-size: 13px; }
</style></head>
<body><main>
<div class="top"><img id="cover" alt="" hidden><div><h1 id="title"></h1><p class="sub" id="sub"></p></div></div>
<audio id="audio" controls preload="auto" src="data:__MIME__;base64,__AUDIO__"></audio>
<div class="notes"><div class="row"><button id="mark">Mark this moment</button><button id="copy" class="quiet">Copy notes</button>
<span id="said">Notes stay in this browser.</span></div>
<textarea id="notes" spellcheck="true" placeholder="Press Mark this moment when something looks wrong, then say what and which one, for example: 1:12 Balanced: the chorus started but the colour didn't change"></textarea></div>
<div class="howto"><b>How to read this.</b> Press play: each dark box is the car's cabin, lit the way that
preset would light it at this moment in the song. Under each box is the whole song as a timeline, left to right
(the numbers under it are minutes:seconds). <b>Bar colour</b> = the colour the lamp shows then. <b>Bar height</b> =
brightness, from level 1 (shortest) to 10 (full height). <b>Grey lines and words</b> = the song's parts (intro, verse,
chorus...), when known. <b>White line</b> = where the song is now; click a timeline to jump there. <b>Mark this moment</b> writes the
time into the notes, for saying what looked wrong. <b>Colours used</b> =
each colour's share of the song's time; <b>colour changes</b> counts every switch of colour.</div>
<div id="presets"></div>
<p class="note">Simulated from the commands ambientd would send the car, as it would send them (Mac build, analysis
mode). The lamp's own fade, delay and brightness curve aren't known off the car: colours fade over 110 ms here, and
brightness levels 1&ndash;10 are equal steps.</p>
</main>
<script>
const D = __DATA__;
document.getElementById('title').textContent = 'Ambient+ preview: ' + D.name;
document.title = 'Ambient+ ' + D.version + ': ' + D.name;
document.getElementById('sub').textContent = 'Ambient+ ' + D.version + ' · ' + D.presets.map(p => p.title).join(' · ') + (D.cover ? ' · album art: ' + D.cover : ' · no album art');
if (D.cover_img) { const im = document.getElementById('cover'); im.src = D.cover_img; im.hidden = false; }
const mmss = s => Math.floor(s / 60) + ':' + String(Math.floor(s % 60)).padStart(2, '0');
const box = document.getElementById('presets');
function at(arr, t) {           // last entry with time <= t
  let lo = 0, hi = arr.length - 1, r = -1;
  while (lo <= hi) { const m = (lo + hi) >> 1; if (arr[m][0] <= t) { r = m; lo = m + 1; } else hi = m - 1; }
  return r < 0 ? null : arr[r];
}
const views = D.presets.map(p => {
  const el = document.createElement('div'); el.className = 'preset';
  const S = p.summary || {swatches: []};
  const sw = S.swatches.map(c => `<span class="sw"><i style="background:rgb(${c[0]},${c[1]},${c[2]})"></i>${c[3]}%</span>`).join('');
  const lv = S.lv_min == null ? '' : ` · brightness levels ${S.lv_min}&ndash;${S.lv_max} of 10`;
  el.innerHTML = `<div class="head"><b>${p.title}</b><span>${S.changes} colour changes (${S.per_min} a minute)${lv}</span></div>
    <div class="facts">Colours used: ${sw}</div>
    <div class="cabin"><div class="wash lamp"></div><div class="dash lamp"></div><div class="door l lamp"></div><div class="door r lamp"></div></div>
    <canvas></canvas>`;
  box.appendChild(el);
  const cv = el.querySelector('canvas');
  return { p, lamps: el.querySelectorAll('.dash, .door'), wash: el.querySelector('.wash'), cv, last: '' };
});
function drawTimeline(v) {
  const cv = v.cv, dpr = window.devicePixelRatio || 1, w = cv.clientWidth, h = cv.clientHeight;
  cv.width = w * dpr; cv.height = h * dpr;
  const g = cv.getContext('2d'); g.scale(dpr, dpr);
  const dur = D.duration * 1000, top = D.sections.length ? 14 : 2, axis = 14;
  const ts = [...new Set(v.p.colours.map(c => c[0]).concat(v.p.levels.map(l => l[0])))].sort((a, b) => a - b);
  ts.push(dur);
  for (let i = 0; i < ts.length - 1; i++) {
    const c = at(v.p.colours, ts[i]), l = at(v.p.levels, ts[i]);
    if (!c) continue;
    const lv = l ? l[1] : 5, x0 = ts[i] / dur * w, x1 = ts[i + 1] / dur * w, bh = (h - top - axis) * Math.max(0.08, lv / 10);
    g.fillStyle = `rgb(${c[1]},${c[2]},${c[3]})`;
    g.fillRect(x0, h - axis - bh, Math.max(0.6, x1 - x0), bh);
  }
  g.font = '10px -apple-system, system-ui'; g.fillStyle = '#8b949e';
  for (const s of D.sections) {
    const x = s.start * 1000 / dur * w;
    g.fillRect(x, 0, 1, h - axis);
    g.fillText(s.label, x + 3, 10);
  }
  g.fillStyle = '#2a3038'; g.fillRect(0, h - axis, w, 1);
  const step = D.duration > 240 ? 30 : D.duration > 90 ? 15 : 10;
  g.fillStyle = '#6e7781';
  for (let s = 0; s <= D.duration; s += step) {
    const x = s / D.duration * w;
    g.fillRect(x, h - axis, 1, 4);
    if (x < w - 24) g.fillText(mmss(s), x + 2, h - 2);
  }
  v.bg = g.getImageData(0, 0, cv.width, cv.height);
}
function frame() {
  const t = audio.currentTime * 1000;
  for (const v of views) {
    const c = at(v.p.colours, t), l = at(v.p.levels, t);
    const f = l ? Math.max(0.05, l[1] / 10) : 0.5;
    const rgb = c ? `${c[1]},${c[2]},${c[3]}` : '40,40,40';
    const key = rgb + f;
    if (key !== v.last) {
      v.last = key;
      for (const el of v.lamps) {
        el.style.backgroundColor = `rgba(${rgb},${0.35 + 0.65 * f})`;
        el.style.boxShadow = `0 0 ${10 + 26 * f}px ${2 + 8 * f}px rgba(${rgb},${0.55 * f})`;
      }
      v.wash.style.background = `radial-gradient(120% 90% at 50% 45%, rgba(${rgb},${0.16 * f}) 0%, rgba(0,0,0,0) 70%)`;
    }
    if (v.bg) {
      const g = v.cv.getContext('2d');
      g.putImageData(v.bg, 0, 0);
      g.fillStyle = '#ffffff'; g.fillRect(t / (D.duration * 1000) * v.cv.clientWidth, 0, 2, v.cv.clientHeight);
    }
  }
  requestAnimationFrame(frame);
}
const audio = document.getElementById('audio');
function redraw() { views.forEach(drawTimeline); }
{
  const notes = document.getElementById('notes'), said = document.getElementById('said'), key = 'ap-notes:' + D.version + ':' + D.name;   /* each version's pages keep their own notes */
  try { notes.value = localStorage.getItem(key) || ''; } catch (e) {}
  const keep = () => { try { localStorage.setItem(key, notes.value); } catch (e) {} };
  notes.addEventListener('input', keep);
  document.getElementById('mark').addEventListener('click', () => {
    const line = mmss(audio.currentTime) + '  ';
    notes.value = notes.value + (notes.value && !notes.value.endsWith('\n') ? '\n' : '') + line;
    keep(); notes.focus(); notes.selectionStart = notes.selectionEnd = notes.value.length;
  });
  document.getElementById('copy').addEventListener('click', async () => {
    const text = 'Song: ' + D.name + ' (Ambient+ ' + D.version + ')' + (D.cover ? ' (album art: ' + D.cover + ')' : ' (no album art)') + '\n' + notes.value.trim() + '\n';
    try { await navigator.clipboard.writeText(text); said.textContent = 'Copied.'; }
    catch (e) {
      const t = document.createElement('textarea'); t.value = text; document.body.appendChild(t); t.select();
      try { document.execCommand('copy'); said.textContent = 'Copied.'; } catch (e2) { said.textContent = 'Select the notes and copy them.'; }
      t.remove();
    }
  });
}
views.forEach(v => v.cv.addEventListener('click', e => {
  const r = v.cv.getBoundingClientRect();
  audio.currentTime = Math.max(0, Math.min(1, (e.clientX - r.left) / r.width)) * D.duration;
}));
window.addEventListener('resize', redraw);
redraw();
requestAnimationFrame(frame);
</script>
</body></html>
"""

if __name__ == "__main__":
    main()
