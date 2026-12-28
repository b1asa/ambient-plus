#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# The head-unit safety check, run before each release (about 3 minutes, on the Mac; see docs/BUILDING.md, "Releasing").
# Off the car, under strain:
#   1. the service and the C tests built with the address and undefined-behaviour sanitizers: the tests, and every
#      song with every test preset, must finish with no sanitizer report;
#   2. a long run: 16 passes of the test songs (about 110 minutes of music) must use no more memory than one pass,
#      and keep within 10 lamp commands in any second (the default, and HMG-API's own limit for the light);
#   3. damaged album covers through the sandboxed decoder: each decoded or refused, none crashing;
#   4. nonsense settings folders through the service;
#   5. lamp commands through the service-call fallback and a pretend lamp helper that works, dies, hangs or never
#      starts: no stray processes, no open files left, no command waiting past the reply time.
# Needs what ./build.sh test needs (source tools/dev-env.sh), and the test songs that it makes (build/songs).
#   test/safety_check.sh
set -euo pipefail
cd "$(dirname "$0")/.."
say() { printf '%s\n' "$*"; }
VERSION=$(cat VERSION)
W=build/safety
rm -rf "$W"; mkdir -p "$W/covers" "$W/settings"
[ -f build/songs/pop124.raw ] || python3 test/make_songs.py build/songs
[ -f build/song.raw ] || python3 test/make_test_audio.py build/song.raw
SONGS=(build/songs/*.raw)

# the sanitizers' reports go to a folder whose path has no ":" (their options are split on it; this one's path has one)
SAN=$(mktemp -d)
export ASAN_OPTIONS="halt_on_error=1:allocator_may_return_null=1:detect_stack_use_after_return=1:log_path=$SAN/asan"
export UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1:log_path=$SAN/ubsan"
no_reports() { if ls "$SAN" | grep -q .; then say "FAIL sanitizer reports in $SAN:"; ls "$SAN"; exit 1; fi; }

say "== 1. sanitizers"
CC=(cc -O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra
    -DAP_VERSION="\"$VERSION\"" -Ithird_party/stb)
MODULES=(); NOART=(); NOPL=(); NONEM=()
for f in src/*.c; do case $f in src/capture_alsa.c|src/main.c) ;; *) MODULES+=("$f") ;; esac; done
for f in "${MODULES[@]}"; do [ "$f" = src/art.c ] || NOART+=("$f"); [ "$f" = src/players.c ] || NOPL+=("$f"); [ "$f" = src/nemesis.c ] || NONEM+=("$f"); done
"${CC[@]}" -o "$W/ambientd" src/main.c "${MODULES[@]}" -lm -lpthread
"${CC[@]}" -o "$W/test_lamp" test/test_lamp.c "${MODULES[@]}" -lm -lpthread
"${CC[@]}" -o "$W/test_art" test/test_art.c -lm
"${CC[@]}" -o "$W/test_artsrc" test/test_artsrc.c "${NOART[@]}" -lm -lpthread
"${CC[@]}" -o "$W/test_players" test/test_players.c "${NOPL[@]}" -lm -lpthread
"${CC[@]}" -o "$W/test_auto" test/test_auto.c -lm
"${CC[@]}" -o "$W/test_nemesis" test/test_nemesis.c "${NONEM[@]}" -lm -lpthread
"${CC[@]}" -o "$W/stress_lamp" test/stress_lamp.c "${MODULES[@]}" -lm -lpthread
bash test/lamp_parts.sh "$W/test_lamp"
"$W/test_art" | tail -1
"$W/test_auto" | tail -1
"$W/test_players"
"$W/test_nemesis" test/nemesis_standin.py | tail -1
"$W/test_artsrc" "$W/ambientd" | grep -v '^[0-9][0-9]-[0-9][0-9] ' | tail -1
one() {     # one <AP_FAST or nothing> <song> <settings>
    local out; out=$(mktemp "$W/run.XXXXXX")
    env ${1:+AP_FAST=$1} "$W/ambientd" --analyze "$2" "$3" test/art/sunset.jpg > "$out" 2>&1 \
        || { say "FAIL $2 with $3, AP_FAST=$1:"; tail -5 "$out"; return 1; }
    rm -f "$out"
}
export -f one say; export W
n=0; runs=()
for fast in "" 2 25; do     # fast light changes off, on, and on without their pacing
    for song in "${SONGS[@]}"; do for set in test/presets/*/; do runs+=("$fast" "$song" "$set"); n=$((n + 1)); done; done
done
printf '%s\0' "${runs[@]}" | xargs -0 -n 3 -P 4 bash -c 'one "$@"' one || exit 1
no_reports
say "songs with every test preset: $n runs, no sanitizer reports"

say "== 2. a long run"
PEAK='/ DRY / { if (match($0, /t=[0-9]+/)) { t = substr($0, RSTART+2, RLENGTH-2) + 0; n++; q[n] = t;
      while (q[h+1] <= t - 1000) { delete q[h+1]; h++ } if (n - h > peak) peak = n - h } }
      END { print n + 0, peak + 0 }'
long() {   # long <passes> <settings>: prints "commands peak-per-second max-RSS-bytes"
    rm -f "$W/fifo"; mkfifo "$W/fifo"
    ( for _ in $(seq "$1"); do cat "${SONGS[@]}"; done > "$W/fifo" ) &
    local r
    r=$(AP_PARK=1 AP_FAST=25 /usr/bin/time -l build/ambientd-host --analyze "$W/fifo" "$2" test/art/sunset.jpg 2> "$W/time.txt" | awk "$PEAK")
    wait
    echo "$r $(awk '/maximum resident/ {print $1}' "$W/time.txt")"
}
[ -x build/ambientd-host ] || { say "no build/ambientd-host: run ./build.sh test first"; exit 1; }
for set in test/presets/auto test/presets/spectrum test/presets/pulse; do
    read -r c1 p1 m1 <<< "$(long 1 "$set")"
    read -r c16 p16 m16 <<< "$(long 16 "$set")"
    say "$(basename "$set"): 1 pass $c1 commands, $((m1 / 1024)) KB; 16 passes $c16 commands, $((m16 / 1024)) KB; most in a second $p16"
    [ "$m16" -le $((m1 + m1 / 10)) ] || { say "FAIL memory grew over the long run"; exit 1; }
    [ "$p1" -le 10 ] && [ "$p16" -le 10 ] || { say "FAIL more than 10 lamp commands in a second"; exit 1; }
done

say "== 3. damaged album covers"
python3 test/fuzz_covers.py test/art/mono.jpg test/art/sunset.jpg test/art/two.png "$W/covers" > /dev/null
ok=0; refused=0
for f in "$W"/covers/f*; do
    set +e; out=$("$W/ambientd" --art-decode "$f" kia 5 50 1 2> /dev/null); rc=$?; set -e
    case "$rc:$out" in
        0:*) ok=$((ok + 1)) ;;
        1:ERR*) refused=$((refused + 1)) ;;
        *) say "FAIL the decoder crashed on $f (exit $rc)"; exit 1 ;;
    esac
done
no_reports
say "covers: $ok decoded, $refused refused, none crashed"

say "== 4. nonsense settings"
python3 test/fuzz_settings.py "$W/ambientd" build/song.raw test/art/sunset.jpg "$W/settings" 300
no_reports

say "== 5. lamp commands under strain"
"$W/stress_lamp"
no_reports
rm -rf "$SAN"
say "safety check passed"
