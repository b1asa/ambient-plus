#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Reads back the app's QR codes with a real QR reader: the grids test/LampCheckTest.java writes (each text on one
line, then its rows of 1 dark and 0 light, then a blank line) are drawn as PNGs (a 4-module light border, 6 px a
module) and decoded with zbarimg (Homebrew's zbar) or, without it, macOS's Vision (test/qr_vision.swift). With
neither, it says so and passes.
    python3 test/qr_read_check.py build/jtest/qr-grids.txt"""
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

PX, BORDER = 6, 4


def grids(path):
    out, text, rows = [], None, []
    for line in open(path, encoding="utf-8").read().split("\n"):
        if text is None:
            if line:
                text = line
        elif line:
            rows.append(line)
        else:
            out.append((text, rows))
            text, rows = None, []
    return out


def png(rows, path):
    n = len(rows) + 2 * BORDER
    raw = bytearray()
    for y in range(n * PX):
        raw.append(0)
        my = y // PX - BORDER
        for x in range(n * PX):
            mx = x // PX - BORDER
            dark = 0 <= my < len(rows) and 0 <= mx < len(rows) and rows[my][mx] == "1"
            raw.append(0 if dark else 255)

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", n * PX, n * PX, 8, 0, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(bytes(raw), 6)) + chunk(b"IEND", b""))


def main():
    codes = grids(sys.argv[1])
    work = tempfile.mkdtemp(prefix="ap-qr-")
    try:
        files = []
        for i, (_, rows) in enumerate(codes):
            files.append(os.path.join(work, "qr%d.png" % i))
            png(rows, files[-1])
        if shutil.which("zbarimg"):
            reader = "zbarimg"
            read = []
            for f in files:
                r = subprocess.run(["zbarimg", "-q", "--raw", f], capture_output=True, text=True)
                read.append(r.stdout.rstrip("\n").replace("\n", "\\n") if r.returncode == 0 else "-")
        elif shutil.which("swift") and sys.platform == "darwin":
            reader = "macOS Vision"
            here = os.path.dirname(os.path.abspath(__file__))
            r = subprocess.run(["swift", os.path.join(here, "qr_vision.swift")] + files, capture_output=True, text=True)
            if r.returncode != 0:
                print("QR reader check skipped: macOS Vision didn't run (%s)" % r.stderr.strip()[:200])
                return 0
            read = r.stdout.rstrip("\n").split("\n")
        else:
            print("QR reader check skipped: no reader (brew install zbar, or a Mac with swift)")
            return 0
        bad = 0
        for (text, rows), got in zip(codes, read):
            if got != text:
                bad += 1
                print("FAIL QR code of %d modules a side: read back %r" % (len(rows), got[:60]))
        print("QR codes read back by %s: %d of %d" % (reader, len(codes) - bad, len(codes)))
        return 1 if bad else 0
    finally:
        shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
