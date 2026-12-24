#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Draws Ambient+'s pictures at build time, with no image library: the HMG-API launcher tile and the app icon.
   make_icons.py --tiles DIR     DIR/tile.png (on; day and night) and DIR/tile_disabled.png (the mod turned off)
   make_icons.py --app FILE      the app's icon (the tile's on picture)
All are 99 x 99 px, 8-bit RGBA on a transparent background, like the car's own tiles. The shape: five level bars
standing on a strip of light, with a plus at the top right; warm amber at the foot to rose at the top. Off: the same
shape in flat grey. Edges are smoothed with 4 x 4 samples a pixel."""
import os
import struct
import sys
import zlib

N = 99
SUB = 4
FOOT, TOP = (255, 178, 52), (226, 62, 132)   # colour at the strip, and at the plus
GREY = (118, 122, 128)


def rounded(x0, y0, x1, y1, r):
    """A rectangle with round corners, as a test of one point."""
    def inside(x, y):
        dx = max(x0 + r - x, 0, x - (x1 - r))
        dy = max(y0 + r - y, 0, y - (y1 - r))
        return x0 <= x <= x1 and y0 <= y <= y1 and dx * dx + dy * dy <= r * r
    return inside


def shapes():
    out = [rounded(13, 74, 86, 81, 3.5)]                        # the strip of light
    tops = (47, 34, 22, 40, 54)
    for i, top in enumerate(tops):                               # the bars, 9 px wide, 5 px apart
        x = 17 + i * 14
        out.append(rounded(x, top, x + 9, 69, 4.5))
    out.append(rounded(73, 17.5, 89, 22.5, 2.5))                 # the plus
    out.append(rounded(78.5, 12, 83.5, 28, 2.5))
    return out


def coverage():
    parts = shapes()
    cov = []
    for py in range(N):
        row = []
        for px in range(N):
            hits = 0
            for sy in range(SUB):
                for sx in range(SUB):
                    x, y = px + (sx + 0.5) / SUB, py + (sy + 0.5) / SUB
                    if any(p(x, y) for p in parts):
                        hits += 1
            row.append(hits / (SUB * SUB))
        cov.append(row)
    return cov


def colour_at(y, on):
    if not on:
        return GREY
    t = min(max((81 - y) / (81 - 12), 0), 1)
    return tuple(round(a + (b - a) * t) for a, b in zip(FOOT, TOP))


def png(cov, on):
    raw = bytearray()
    for y in range(N):
        raw.append(0)
        r, g, b = colour_at(y + 0.5, on)
        for x in range(N):
            raw += bytes((r, g, b, round(cov[y][x] * 255)))

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", N, N, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))


def main(argv):
    if len(argv) != 3 or argv[1] not in ("--tiles", "--app"):
        sys.exit(__doc__)
    cov = coverage()
    if argv[1] == "--tiles":
        os.makedirs(argv[2], exist_ok=True)
        files = {"tile.png": True, "tile_disabled.png": False}
    else:
        os.makedirs(os.path.dirname(argv[2]) or ".", exist_ok=True)
        files = {argv[2]: True}
    for name, on in files.items():
        path = os.path.join(argv[2], name) if argv[1] == "--tiles" else name
        with open(path, "wb") as f:
            f.write(png(cov, on))


if __name__ == "__main__":
    main(sys.argv)
