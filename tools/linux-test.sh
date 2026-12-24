#!/bin/bash
# The artwork tests on Linux, as root, in a container (Docker or colima): what the Mac can't show.
#   - the sandboxed decoder child really drops root to uid 9999 (Linux only), and the biggest allowed cover fits its
#     RLIMIT_AS;
#   - /proc/self/exe finds the daemon for the child;
#   - the shipped static ARMv7 build/ambientd decodes covers correctly (under qemu-arm, user mode).
#   - and runs Auto to the same lamp commands as the arm64 build, on two of the test songs.
# Needs: ./build.sh run first (for third_party/ and build/ambientd), docker, zig (tools/dev-env.sh).
#   tools/linux-test.sh
set -euo pipefail
cd "$(dirname "$0")/.."
TINY=third_party/tinyalsa; STB=third_party/stb
if command -v zig >/dev/null 2>&1; then ZIGCC="zig cc"; else ZIGCC="python3 -m ziglang cc"; fi
mkdir -p build/linux
A64="-target aarch64-linux-musl -static -O2 -I$TINY/include -I$STB"
PCM=$(for f in pcm pcm_hw limits snd_card_plugin mixer mixer_hw; do printf '%s ' "$TINY/src/$f.c"; done)
echo "== arm64 Linux builds"
$ZIGCC $A64 -o build/linux/ambientd src/ambientd.c src/artpal.c src/artimg.c src/auto.c $PCM -lm
$ZIGCC $A64 -DAP_TINYALSA -o build/linux/test_artsrc test/test_artsrc.c src/artpal.c src/artimg.c src/auto.c $PCM -lm
$ZIGCC $A64 -o build/linux/test_art test/test_art.c -lm

cat > build/linux/run.sh <<'EOF'
set -eu
cd /w
ulimit -c 0   # test_artsrc's fake decoder crashes on purpose: no core file in the checkout
apk add -q qemu-arm >/dev/null 2>&1 || { echo "no qemu-arm package"; exit 1; }
fails=0
ok() { echo "ok: $1"; }
bad() { echo "FAIL: $1"; fails=$((fails + 1)); }

echo "== as uid $(id -u) on $(uname -m)"
build/linux/test_art | tail -1
build/linux/test_artsrc build/linux/ambientd | grep -E 'FAIL|tests:'

# the child drops root: the decoder writes nothing, so watch it from outside while it runs on a big cover
build/linux/ambientd --art-decode test/art/big.png kia 5 50 1 >/tmp/out & pid=$!
uid=""; for i in $(seq 1 200); do u=$(awk '/^Uid:/ {print $2 "/" $3}' /proc/$pid/status 2>/dev/null || true); [ -n "$u" ] && uid=$u; [ "$u" = "9999/9999" ] && break; sleep 0.005; done
wait $pid || true
[ "$uid" = "9999/9999" ] && ok "decoder dropped root (uid $uid)" || bad "decoder uid seen: '$uid'"
grep -q '^ART 2 0' /tmp/out && ok "big cover decoded after the drop: $(cat /tmp/out)" || bad "big cover: $(cat /tmp/out)"

# RLIMIT_AS (160 MB) leaves room for the biggest cover allowed: a 2990x2990 one (~27 MB of pixels) still decodes.
# (Going over the limit isn't exercised here: ART_MAX_PIXELS refuses anything that could, before decoding.)
python3 -c 1 2>/dev/null || apk add -q python3 >/dev/null
python3 - <<'PY'
import struct, zlib
w = h = 2990
raw = b''.join(b'\x00' + bytes([200, 40, 40]) * w for _ in range(h))
def chunk(t, d): return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
open('/tmp/huge.png', 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))
PY
out=$(build/linux/ambientd --art-decode /tmp/huge.png kia 5 50 1 || true)
case "$out" in "ART 1 0 "*) ok "2990x2990 cover within the memory limit: $out" ;; *) bad "2990x2990 cover: $out" ;; esac

# the ARMv7 binary that ships, under qemu-arm: same answers as the arm64 build
for f in two.png sunset.jpg photo.jpg accent.png mono.jpg bad/truncated.jpg bad/toomany.png; do
    a=$(qemu-arm build/ambientd --art-decode test/art/$f kia 5 50 1 || true)
    b=$(build/linux/ambientd --art-decode test/art/$f kia 5 50 1 || true)
    [ "$a" = "$b" ] && ok "armv7 $f: $a" || bad "armv7 $f: '$a' vs arm64 '$b'"
done
# Auto (floating point throughout) on the ARMv7 binary that ships vs the arm64 build: the same lamp commands
for song in pop124 dnb174; do
    [ -f build/songs/$song.raw ] || { echo "skip Auto on $song: run ./build.sh test first (it makes build/songs)"; continue; }
    qemu-arm build/ambientd --analyze build/songs/$song.raw test/presets/auto 2>&1 | sed 's/^[0-9-]* [0-9:]* //' | grep -E '^(DRY|AUTO) ' > /tmp/a.txt || true
    build/linux/ambientd --analyze build/songs/$song.raw test/presets/auto 2>&1 | sed 's/^[0-9-]* [0-9:]* //' | grep -E '^(DRY|AUTO) ' > /tmp/b.txt || true
    n=$(wc -l < /tmp/a.txt)
    if [ "$n" -gt 50 ] && cmp -s /tmp/a.txt /tmp/b.txt; then ok "armv7 Auto on $song: $n identical lines"
    else bad "armv7 Auto on $song: $n lines, $(diff /tmp/a.txt /tmp/b.txt | grep -c '^[<>]') differ"; fi
done
echo "linux tests: $fails failed"
[ $fails = 0 ]
EOF
echo "== container (alpine arm64, root)"
# --mount, not -v: this checkout's path has a ':'
docker run --rm --platform linux/arm64 --mount "type=bind,source=$PWD,target=/w" alpine:3 sh /w/build/linux/run.sh
