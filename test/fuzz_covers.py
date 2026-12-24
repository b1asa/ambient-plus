# SPDX-License-Identifier: GPL-3.0-or-later
# Damaged album covers for the decoder (test/safety_check.sh): bit flips, overwritten runs, truncations, and headers that claim huge sizes.
#   fuzz_covers.py COVER... OUT_DIR
import os, random, struct, sys, zlib
src, out = sys.argv[1:-1], sys.argv[-1]
rnd = random.Random(20261222)
n = 0
def w(data):
    global n
    open(os.path.join(out, "f%04d" % n), "wb").write(data); n += 1
for path in src:
    base = open(path, "rb").read()
    for i in range(400):
        b = bytearray(base)
        kind = i % 4
        if kind == 0:
            for _ in range(rnd.randint(1, 20)): b[rnd.randrange(len(b))] ^= 1 << rnd.randrange(8)
        elif kind == 1:
            p = rnd.randrange(len(b)); b[p:p + rnd.randint(1, 64)] = bytes(rnd.randrange(256) for _ in range(rnd.randint(1, 64)))
        elif kind == 2:
            b = b[:rnd.randrange(1, len(b))]
        else:
            p = rnd.randrange(min(len(b), 200)); b[p:p + 4] = rnd.choice([b"\xff\xff\xff\xff", b"\x00\x00\x00\x00", b"\x7f\xff\xff\xff", b"\x00\x01\x00\x00"])
        w(bytes(b))
def png(wd, ht, idat=b""):
    def chunk(t, d): return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", wd, ht, 8, 2, 0, 0, 0)) + chunk(b"IDAT", idat) + chunk(b"IEND", b"")
for wd, ht in [(30000, 30000), (1, 100000), (100000, 1), (3001, 3000), (2999, 3001), (0, 0), (65535, 65535), (2**31 - 1, 2), (3000, 3000)]:
    w(png(wd, ht, zlib.compress(b"\x00" * 64)))
w(b""); w(b"\xff\xd8"); w(b"\x89PNG\r\n\x1a\n"); w(rnd.randbytes(5000)); w(b"\xff\xd8\xff" + rnd.randbytes(100000))
print(n)
