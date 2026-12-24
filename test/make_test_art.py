#!/usr/bin/env python3
"""Write the synthetic album covers the artwork tests use (no real artwork: covers are copyrighted).

    python3 test/make_test_art.py test/art      # PNGs in pure Python; JPEGs with macOS `sips`
The outputs are committed, so the tests need neither this script nor sips.
"""
import os, random, shutil, struct, subprocess, sys, zlib


def png(path, w, h, px, comp=3, claim=None):
    """px(x, y) -> (r, g, b[, a]). claim=(w, h) writes a header that lies about the size."""
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        for x in range(w):
            raw.extend(px(x, y)[:comp])
    cw, ch = claim or (w, h)
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    ihdr = struct.pack(">IIBBBBB", cw, ch, 8, 2 if comp == 3 else 6, 0, 0, 0)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))


def jpeg(png_path, jpg_path, quality=80):
    subprocess.run(["sips", "-s", "format", "jpeg", "-s", "formatOptions", str(quality), png_path, "--out", jpg_path],
                   check=True, capture_output=True)


def lerp(a, b, t):
    return tuple(int(round(a[i] + (b[i] - a[i]) * t)) for i in range(3))


def main(out):
    os.makedirs(os.path.join(out, "bad"), exist_ok=True)
    tmp = os.path.join(out, ".tmp")
    os.makedirs(tmp, exist_ok=True)
    blue, orange = (30, 60, 220), (250, 140, 20)
    png(os.path.join(out, "two.png"), 200, 200, lambda x, y: blue if y < 140 else orange)
    png(os.path.join(out, "accent.png"), 200, 200, lambda x, y: (220, 30, 200) if 80 <= x < 144 and 80 <= y < 144 else (0, 0, 0))
    png(os.path.join(out, "alpha.png"), 120, 120, lambda x, y: (0, 160, 60, 255) if y < 50 else (255, 0, 0, 0), comp=4)
    stops = [(70, 20, 120), (230, 60, 60), (250, 170, 40)]          # purple -> red -> amber sunset
    def sunset(x, y):
        t = y / 299
        return lerp(stops[0], stops[1], t * 2) if t < 0.5 else lerp(stops[1], stops[2], (t - 0.5) * 2)
    png(os.path.join(tmp, "sunset.png"), 300, 300, sunset)
    png(os.path.join(tmp, "mono.png"), 300, 300, lambda x, y: (x * 255 // 299,) * 3)
    rnd = random.Random(5)
    def photo(x, y):    # a green field under a blue sky, with noise, like a photo
        base = (90, 150, 235) if y < 180 else (60, 140, 50)
        return tuple(max(0, min(255, c + rnd.randint(-18, 18))) for c in base)
    png(os.path.join(tmp, "photo.png"), 400, 400, photo)
    for n in ("sunset", "mono", "photo"):
        jpeg(os.path.join(tmp, n + ".png"), os.path.join(out, n + ".jpg"))
    png(os.path.join(out, "big.png"), 2500, 2500, lambda x, y: (200, 40, 40) if x < 1250 else (40, 40, 200))

    data = open(os.path.join(out, "sunset.jpg"), "rb").read()
    open(os.path.join(out, "bad", "truncated.jpg"), "wb").write(data[: len(data) * 2 // 5])
    open(os.path.join(out, "bad", "notimage.jpg"), "w").write("this is not a picture\n")
    open(os.path.join(out, "bad", "fakemagic.jpg"), "wb").write(b"\xff\xd8\xff" + bytes(rnd.getrandbits(8) for _ in range(4000)))
    png(os.path.join(out, "bad", "bomb.png"), 8, 8, lambda x, y: (1, 2, 3), claim=(20000, 20000))   # past ART_MAX_DIM
    png(os.path.join(out, "bad", "toomany.png"), 8, 8, lambda x, y: (1, 2, 3), claim=(4000, 4000))  # past ART_MAX_PIXELS
    gif = b"GIF89a\x01\x00\x01\x00\x00\x00\x00;"
    open(os.path.join(out, "bad", "cover.gif"), "wb").write(gif)
    shutil.rmtree(tmp)
    print("wrote", sorted(os.listdir(out)), sorted(os.listdir(os.path.join(out, "bad"))))


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "test/art")
