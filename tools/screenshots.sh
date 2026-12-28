#!/bin/bash
# The README's screenshots (docs/screenshots/*.png), taken on the Android emulator at the head unit's screen size
# (1920x720 px, density 240) with sample data: a sample cover's colors, a sample drive, and the Now panel fed by
# tools/screenshot_feed.c. It only ever talks to an emulator, never to a car or any other device.
#
#   source tools/dev-env.sh && ./build.sh && tools/screenshots.sh
#
# Needs an AVD like the head unit: 1920x720, density 240, Android 6 (API 23) arm64, without Google Play (so adb can
# be root). AP_AVD names it (default ap_gen5w). If no emulator is running, the script starts that one headless and
# stops it afterwards. It writes docs/screenshots/*.png and docs/screenshots/shots.txt, the version and app sources
# they show, which test/readme_check.py compares to say when they need taking again.
set -euo pipefail
cd "$(dirname "$0")/.."
SDK=${ANDROID_HOME:-${ANDROID_SDK_ROOT:-$HOME/Library/Android/sdk}}
ADB=$SDK/platform-tools/adb
AVD=${AP_AVD:-ap_gen5w}
APK=build/app/AmbientPlus.apk
PKG=lightvibes.app
OUT=docs/screenshots
WORK=build/shots
PUB=/data/hmgapi/public/ambient-plus
[ -f "$APK" ] || { echo "no $APK: run ./build.sh first"; exit 1; }
mkdir -p "$OUT" "$WORK"

# ---- the emulator, and only the emulator
emulator_serial() { "$ADB" devices | awk 'NR > 1 && $2 == "device" && $1 ~ /^emulator-[0-9]+$/ { print $1; exit }'; }
SERIAL=$(emulator_serial); STARTED=0
if [ -z "$SERIAL" ]; then
    echo "== starting the $AVD emulator"
    "$SDK/emulator/emulator" -avd "$AVD" -no-snapshot -no-boot-anim -no-audio -no-window -gpu swiftshader_indirect \
        > "$WORK/emulator.log" 2>&1 &
    STARTED=1
    for _ in $(seq 90); do SERIAL=$(emulator_serial); [ -n "$SERIAL" ] && break; sleep 2; done
    [ -n "$SERIAL" ] || { echo "the emulator didn't start: see $WORK/emulator.log"; exit 1; }
fi
A() { "$ADB" -s "$SERIAL" "$@"; }
sh_() { A shell "$@" | tr -d '\r'; }
for _ in $(seq 90); do [ "$(sh_ getprop sys.boot_completed 2>/dev/null)" = 1 ] && break; sleep 2; done
[ "$(sh_ getprop ro.kernel.qemu)" = 1 ] || { echo "$SERIAL isn't an emulator: stopping"; exit 1; }
[ "$(sh_ wm size)" = "Physical size: 1920x720" ] && [ "$(sh_ wm density)" = "Physical density: 240" ] \
    || { echo "$SERIAL isn't 1920x720 at density 240 like the head unit: use an AVD that is (AP_AVD)"; exit 1; }
A root >/dev/null; sleep 2; A wait-for-device
[ "$(sh_ id -u)" = 0 ] || { echo "adb can't be root on $SERIAL: use an AVD without Google Play"; exit 1; }
NIGHT_WAS=$(sh_ service call uimode 5 | sed -n 's/.*Parcel(\([0-9a-f]*\) \([0-9a-f]*\).*/\2/p')
NIGHT_WAS=$((16#${NIGHT_WAS:-1}))                       # put back afterwards: 1 day, 2 night

cleanup() {
    A shell pkill screenshot_feed >/dev/null 2>&1 || true
    if [ "$STARTED" = 1 ]; then A emu kill >/dev/null 2>&1 || true; return; fi
    A shell settings delete global policy_control >/dev/null 2>&1 || true
    A shell service call uimode 4 i32 "${NIGHT_WAS:-1}" >/dev/null 2>&1 || true
    A shell setenforce 1 >/dev/null 2>&1 || true
}
trap cleanup EXIT

# ---- the app, fresh, with sample data
echo "== installing $APK on $SERIAL"
if command -v zig >/dev/null 2>&1; then ZIGCC="zig cc"; else ZIGCC="python3 -m ziglang cc"; fi
$ZIGCC -target aarch64-linux-musl -static -Os -Wall -Wextra -o "$WORK/screenshot_feed" tools/screenshot_feed.c
A shell setenforce 0                                   # the emulator's, so the app can read the samples below
A install -r "$APK" >/dev/null
A shell pm clear "$PKG" >/dev/null                     # every setting at its default, so the shots repeat
# the sample cover, where CarPlay's arrives (files/nowplaying/art, the app's own): the Colors card shows it
APPUID=$(sh_ stat -c %u "/data/data/$PKG")
A shell "mkdir -p /data/data/$PKG/files/nowplaying"
A push test/art/sunset.jpg "/data/data/$PKG/files/nowplaying/art" >/dev/null
A shell "chown -R $APPUID:$APPUID /data/data/$PKG/files && chmod 700 /data/data/$PKG/files /data/data/$PKG/files/nowplaying && chmod 600 /data/data/$PKG/files/nowplaying/art"
A shell settings put global policy_control "immersive.full=$PKG"   # no status bar: the head unit draws its own
# what ambientd says about test/art/sunset.jpg, and in Auto
printf 'state=on\npalette=ART 4 0 28:188:f7962c 23:501:e7483b 18:203:97285b 13:110:5f1a70\ninfo="Sunset" by Sample Artist\nauto=4 23:501 18:203 28:188 13:110\n' \
    > "$WORK/art_state"
python3 - "$WORK/drive_0.csv" <<'EOF'
import math, sys, time
start = int(time.time()) - 23 * 60                      # a 23-minute drive: town, a stop, the highway, then town
rows = [f"# drive sample 1000 {start}"]
was = 0
for s in range(0, 23 * 60, 5):
    m = s / 60
    if m < 2: mph = 30 * min(1, m / 0.6)
    elif m < 2.6: mph = 30 - 30 * min(1, (m - 2) / 0.3)
    elif m < 3: mph = 35 * (m - 2.6) / 0.4
    elif m < 5: mph = 35 + 30 * min(1, (m - 3) / 1.2)
    elif m < 17: mph = 65 + 6 * math.sin(m * 1.3) + 3 * math.sin(m * 3.1)
    elif m < 19: mph = 70 - 28 * min(1, (m - 17) / 1.5)
    else: mph = 42 + 4 * math.sin(m * 2.0)
    foot = max(0, 5 + mph * 0.3 + 6 * math.sin(m * 9) if mph > was - 0.5 else 0) if mph else 0     # percent; off when slowing
    was = mph
    rows.append(f"{start + s} {mph * 1.609:.1f} {2 + 0.006 * mph * mph:.1f} 3.6 3.4 {foot:.0f}")
open(sys.argv[1], "w").write("\n".join(rows) + "\n")
EOF
A shell "mkdir -p $PUB && chmod 755 /data/hmgapi /data/hmgapi/public $PUB"
A push "$WORK/art_state" "$WORK/drive_0.csv" "$PUB/" >/dev/null
A shell "chmod 644 $PUB/art_state $PUB/drive_0.csv"
A push "$WORK/screenshot_feed" /data/local/tmp/ >/dev/null
A shell chmod 755 /data/local/tmp/screenshot_feed

# ---- helpers
feed() {     # feed '<line>'...: what the Now panel shows, as ambientd would send it
    A shell pkill screenshot_feed >/dev/null 2>&1 || true
    local q=""; for l in "$@"; do q="$q '$l'"; done
    A shell "/data/local/tmp/screenshot_feed$q </dev/null >/dev/null 2>&1"
    sleep 2.5                                            # the Now panel looks every 2 s
}
night() { A shell service call uimode 4 i32 "$1" >/dev/null; sleep 3; }    # 2 night (dark), 1 day (light)
tap() { A shell input tap "$1" "$2"; sleep 1.5; }
tap_text() { # tap_text <text>: tap the middle of what shows that text on screen now
    local xy="" try
    A shell pkill screenshot_feed >/dev/null 2>&1 || true   # the dump waits for a still screen: feed() again after
    for try in 1 2 3 4 5; do
        A shell rm -f /data/local/tmp/ui.xml
        A shell uiautomator dump /data/local/tmp/ui.xml >/dev/null 2>&1 || true
        xy=$(A exec-out cat /data/local/tmp/ui.xml 2>/dev/null | python3 -c '
import re, sys
want = sys.argv[1]
for m in re.finditer(r"<node [^>]*>", sys.stdin.read()):
    n = m.group(0)
    if re.search(r" text=\"" + re.escape(want) + r"\"", n):
        x1, y1, x2, y2 = map(int, re.search(r"bounds=\"\[(\d+),(\d+)\]\[(\d+),(\d+)\]\"", n).groups())
        print((x1 + x2) // 2, (y1 + y2) // 2); break' "$1")
        [ -n "$xy" ] && break
        sleep 1
    done
    [ -n "$xy" ] || { echo "nothing on screen says \"$1\""; return 1; }
    tap $xy
}
scroll_end() { for _ in 1 2 3 4; do A shell input swipe 1100 700 1100 290 150; sleep 0.6; done; sleep 1; }
shot() { A exec-out screencap -p > "$OUT/$1.png"; echo "   $OUT/$1.png"; }

# ---- the shots (the README shows each one)
echo "== shots"
MUSIC_LINE='-14.0 -18.0 0.80 1 0 4 -8 -12 -16 -20'
night 2
feed 'lamp e7483b 9' "$MUSIC_LINE"
A shell am force-stop "$PKG"; A shell am start -n "$PKG/ambientplus.app.LightsActivity" >/dev/null; sleep 4
shot music-auto                                          # opens on Music, Auto, the default
if ! tap_text Christmas; then                            # packed away from 7 January to 30 November: five taps on
    A shell 'for i in 1 2 3 4 5; do input tap 90 52 & sleep 0.25; done; wait'   # the name Ambient+ unpack it
    sleep 2; tap_text Christmas
fi
feed 'lamp 51e176 9' "$MUSIC_LINE"
shot music-christmas                                     # its snow is falling, as it does all the while
tap_text Driving; tap_text Speed
feed 'lamp f7a531 8' 'speed 42 30'
scroll_end
shot driving-speed
tap_text Settings
feed 'lamp f7a531 8' 'speed 42 30'
shot settings
tap_text 'Match light'                                   # the highlight takes the light's color (Speed's orange)
feed 'lamp f7a531 8' 'speed 42 30'
shot settings-appearance
tap_text Teal                                            # back to the car's own, for the day shot
tap_text Effects; tap_text Rainbow
tap_text 'Turn on'; tap_text Continue; tap_text 'I accept the risk'    # fast light changes: the row's button, then its two questions
feed 'lamp 1a8cf0 10'
shot effects-rainbow
tap_text Breathe
tap_text 'Each breath takes the other color, swapped while the light is at its dimmest.'   # Two colors: on
feed 'lamp 12a0f5 6'
shot effects-breathe
night 1
tap_text Music; tap_text Auto
tap_text Discard || true                                 # the Two colors change above isn't kept
feed 'lamp e7483b 9' "$MUSIC_LINE"
shot music-auto-day

{
    echo "# Taken by tools/screenshots.sh from this version and app source; test/readme_check.py compares them."
    echo "version=$(tr -d ' \n' < VERSION)"
    echo "app=$(python3 test/readme_check.py --app-hash)"
} > "$OUT/shots.txt"
echo "== done: $OUT"
