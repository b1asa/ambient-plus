#!/bin/bash
# READ-ONLY discovery: where does the head unit keep CarPlay's Now Playing (title, artist, album art)?
#
#   tools/discover-nowplaying.sh [--root] [out-dir]
#
# Runs on the Mac and talks to the unit over adb. It changes nothing on the unit: every command it runs there goes
# through unit() or unit_root() below and is a read (getprop, service list, pm list, dumpsys of package/audio/activity
# views, ps, ls, logcat without -c). test/discovery_readonly_test.sh checks this file for anything else. All output
# is written on the Mac, in out-dir (default: ../discovery/<date> beside this checkout, outside the repo).
#
# The logcat and dumpsys output can hold your phone's name and the songs you play; it stays on the Mac.
# --root also lists, as root through HMG-API's `hmgapid sh`, the data folders and open files of the CarPlay apps.
#
# What you do: plug in the iPhone (USB CarPlay), play music, and when asked, skip to the next track twice.
set -u
ROOT=0; [ "${1:-}" = --root ] && { ROOT=1; shift; }
here=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-$here/../discovery/$(date +%Y%m%d-%H%M%S)}
ADB=${ADB:-adb}
command -v "$ADB" >/dev/null || ADB=$HOME/Library/Android/sdk/platform-tools/adb
mkdir -p "$OUT" || exit 1
say() { echo "discover: $*" | tee -a "$OUT/discover.log"; }

# the only ways this script reaches the unit
unit() { "$ADB" shell "$@" 2>&1 | tr -d '\r'; }
unit_root() { "$ADB" shell "hmgapid sh '$1'" 2>&1 | tr -d '\r'; }

n=$("$ADB" devices | grep -c 'device$')
[ "$n" = 1 ] || { say "need exactly one adb device, found $n"; exit 1; }
product=$(unit getprop ro.build.product)
say "unit: ro.build.product=$product"
case "$product" in
    CVEV.*|cvev*) ;;
    *) [ "${AP_ANY_CAR:-0}" = 1 ] || { say "not an EV6 ($product): set AP_ANY_CAR=1 to go on anyway"; exit 1; } ;;
esac
unit getprop ro.build.display.id > "$OUT/build.txt"

say "static snapshot"
unit service list > "$OUT/services.txt"
unit pm list packages -f > "$OUT/packages.txt"
pkgs=$(grep -oiE 'package:[^=]*=[a-z0-9_.]+' "$OUT/packages.txt" | sed 's/.*=//' |
       grep -iE 'iap2|dipo|splitscreen|media|music|audio|bt|bluetooth|usb|launcher|cluster|projection|gpm|sink|mobis|hkmc' | sort -u)
echo "$pkgs" > "$OUT/candidates.txt"
for p in $pkgs; do unit dumpsys package "$p" > "$OUT/pkg-$p.txt"; done
unit dumpsys activity providers > "$OUT/providers.txt"
unit dumpsys audio > "$OUT/audio-before.txt"

say "play music over USB CarPlay now; press Enter, then skip to the next track twice in the next 60 seconds"
read -r _
"$ADB" logcat -v time > "$OUT/logcat.txt" 2>&1 &
lc=$!
sleep 20; unit dumpsys activity broadcasts > "$OUT/broadcasts-1.txt"; unit dumpsys audio > "$OUT/audio-during.txt"
unit ps > "$OUT/ps.txt"
sleep 30; unit dumpsys activity broadcasts > "$OUT/broadcasts-2.txt"
sleep 10; kill "$lc" 2>/dev/null; wait "$lc" 2>/dev/null
say "logcat: $(wc -l < "$OUT/logcat.txt") lines"

if [ $ROOT = 1 ]; then
    say "root listings through hmgapid sh"
    for d in /data/data/com.tcc.iap2server /data/data/com.daudio.app.dipo /data/data/com.mobis.splitscreen; do
        unit_root "ls -lR $d" > "$OUT/ls-$(basename $d).txt"
    done
    for p in com.tcc.iap2server com.daudio.app.dipo com.mobis.splitscreen; do
        pid=$(awk -v p="$p" '$NF == p { print $2 }' "$OUT/ps.txt" | sed -n 1p)
        [ -n "$pid" ] && unit_root "ls -l /proc/$pid/fd" > "$OUT/fd-$p.txt"
    done
fi

say "summary"
{
    echo "== services that may carry media or iAP2"; grep -iE 'media|music|iap|dipo|cluster|audio|meta' "$OUT/services.txt"
    echo; echo "== broadcast actions seen while playing (most frequent)"
    cat "$OUT"/broadcasts-*.txt | grep -oE 'act=[A-Za-z0-9_.]+' | sort | uniq -c | sort -rn | sed -n 1,60p
    echo; echo "== log lines that mention Now Playing, artwork or album (first 120)"
    grep -iE 'nowplay|now playing|artwork|album|cover|mediaitem|playbackattr|iap2.*(file|transfer)' "$OUT/logcat.txt" | sed -n 1,120p
    echo; echo "== log tags while playing (most frequent)"
    sed -nE 's/^[0-9-]+ [0-9:.]+ [VDIWEF]\/([^(]+)\(.*/\1/p' "$OUT/logcat.txt" | sort | uniq -c | sort -rn | sed -n 1,60p
    echo; echo "== remote control clients (dumpsys audio)"; grep -iA12 'remote control' "$OUT/audio-during.txt" | sed -n 1,60p
    echo; echo "== image files in the CarPlay apps' folders and open files"
    cat "$OUT"/ls-*.txt "$OUT"/fd-*.txt 2>/dev/null | grep -iE '\.(jpe?g|png|bmp|webp)|art|album|cover'
} > "$OUT/summary.txt"
say "done: $OUT (start with summary.txt)"
