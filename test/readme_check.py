#!/usr/bin/env python3
"""Keeps README.md, the project's GitHub front page, true to the code. ./build.sh test and the git pre-commit hook
(.githooks/pre-commit) run it. It checks the links in docs/ too.

  python3 test/readme_check.py              check; exit 1 on a problem
  python3 test/readme_check.py --strict     also fail when the screenshots are out of date
  python3 test/readme_check.py --app-hash   the app-source hash that tools/screenshots.sh records

Fails when:
  - README.md names another version than VERSION: the version badge, or an install file's name;
  - README.md's mode table differs from the modes the app offers (Modes.TABLE in the app: its places in order,
    Music, Driving, Hybrid and Effects, each a list of {key, name, what it does});
  - README.md or a page in docs/ links to a file, image or heading that isn't there (README.md's links to the project's own
    GitHub pages, ../../releases and ../../issues, aren't files: they work once it's on GitHub, and aren't checked).
Warns when the screenshots were taken from other app source than this (docs/screenshots/shots.txt), or when a
screenshot isn't shown.
"""
import hashlib
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DOCS = ["README.md", "docs/GUIDE.md", "docs/BUILDING.md"]
KINDS = ["Music", "Driving", "Hybrid", "Effects"]   # Modes.TABLE's places, in its order


def read(rel):
    with open(os.path.join(ROOT, rel), encoding="utf-8") as f:
        return f.read()


def app_hash():
    """What the screenshots show: the app's source and the built-in presets (not its version number)."""
    h = hashlib.sha256()
    files = []
    for top in ("app/src", "presets"):
        for d, _, names in os.walk(os.path.join(ROOT, top)):
            files += [os.path.join(d, n) for n in names if n.endswith((".java", ".conf"))]
    for p in sorted(files):
        h.update(os.path.relpath(p, ROOT).encode() + b"\0")
        with open(p, "rb") as f:
            h.update(f.read())
    return h.hexdigest()[:16]


def app_modes():
    src = read("app/src/ambientplus/app/Modes.java")
    m = re.search(r"TABLE\s*=\s*\{(.*?)\};", src, re.S)
    if not m:
        raise SystemExit("readme_check: no TABLE in Modes.java")
    # each place is a brace holding rows {"key", "Name", "what it does"}; no row's text holds a brace
    places = re.findall(r"\{\s*((?:\{[^{}]*\}\s*,?\s*)+)\}", m.group(1))
    if len(places) != len(KINDS):
        raise SystemExit(f"readme_check: Modes.TABLE has {len(places)} places, not {len(KINDS)}")
    modes = set()
    for kind, rows in zip(KINDS, places):
        modes |= {(kind, name) for name in re.findall(r'\{\s*"[^"]+"\s*,\s*"([^"]+)"', rows)}
    return modes


def slug(heading):
    """GitHub's anchor for a heading."""
    s = re.sub(r"[`*_]", "", heading.strip().lower())
    s = re.sub(r"[^\w\- ]", "", s)
    return s.replace(" ", "-")


def anchors(text):
    seen, out = {}, set()
    in_code = False
    for line in text.splitlines():
        if line.startswith("```"):
            in_code = not in_code
        m = None if in_code else re.match(r"#{1,6}\s+(.*)", line)
        if m:
            s = slug(m.group(1))
            n = seen.get(s, 0)
            seen[s] = n + 1
            out.add(s if n == 0 else f"{s}-{n}")
    return out


def links(text):
    text = re.sub(r"```.*?```", "", text, flags=re.S)
    out = re.findall(r"\]\(([^)\s]+)(?:\s+\"[^\"]*\")?\)", text)
    out += re.findall(r"<img[^>]*\ssrc=\"([^\"]+)\"", text)
    out += re.findall(r"<a[^>]*\shref=\"([^\"]+)\"", text)
    return [u for u in out if not re.match(r"[a-z]+:|\.\./\.\./(releases|issues)\b", u)]


def main(argv):
    if "--app-hash" in argv:
        print(app_hash())
        return 0
    problems, warnings = [], []
    version = read("VERSION").strip()
    readme = read("README.md")

    badge = version.replace("-", "--")
    if f"badge/version-{badge}-" not in readme:
        problems.append(f"README.md: the version badge isn't {version} (img.shields.io/badge/version-{badge}-...)")
    for rel in DOCS:
        for v in sorted(set(re.findall(r"ambient-plus-v([0-9][^\s/`)]*?)(?:-hmgapi-usb|-nemesis-usb|-nemesis-package|\.hmgapi)?\.zip", read(rel)))):
            if v != version:
                problems.append(f"{rel}: an install file of version {v}, not {version}")

    rows = set(re.findall(r"^\|\s*(Music|Driving|Hybrid|Effects)\s*\|\s*\*\*([^*]+)\*\*", readme, re.M))
    want = app_modes()
    for kind, name in sorted(want - rows):
        problems.append(f"README.md: the mode table leaves out {kind} · {name}")
    for kind, name in sorted(rows - want):
        problems.append(f"README.md: the mode table has {kind} · {name}, which the app doesn't offer")

    for rel in DOCS:
        text = read(rel)
        base = os.path.dirname(rel)
        for url in links(text):
            path, _, frag = url.partition("#")
            target = os.path.normpath(os.path.join(base, path)) if path else rel
            if not os.path.exists(os.path.join(ROOT, target)):
                problems.append(f"{rel}: links to {url}, which isn't there")
            elif frag and target.endswith(".md") and frag not in anchors(read(target)):
                problems.append(f"{rel}: links to {url}, a heading {target} doesn't have")

    shots_dir = os.path.join(ROOT, "docs/screenshots")
    shown = set(re.findall(r"docs/screenshots/([\w.-]+\.png)", readme))
    if os.path.isdir(shots_dir):
        for png in sorted(set(os.listdir(shots_dir)) - shown):
            if png.endswith(".png"):
                warnings.append(f"docs/screenshots/{png} isn't shown in README.md")
    info = {}
    try:
        for line in read("docs/screenshots/shots.txt").splitlines():
            k, _, v = line.partition("=")
            info[k.strip()] = v.strip()
    except OSError:
        pass
    if shown and info.get("app") != app_hash():
        warnings.append(f"the screenshots show the app as it was in {info.get('version', 'an older version')}; "
                        "it has changed since: retake them with tools/screenshots.sh")

    for w in warnings:
        print("readme_check: warning:", w)
    if "--strict" in argv:
        problems += warnings
    for p in problems:
        print("readme_check: FAIL:", p)
    print(f"readme_check: {len(problems)} failed, {len(warnings)} warnings")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
