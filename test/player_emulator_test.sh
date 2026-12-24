#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Album art from the head unit's other players, end to end on the Android emulator: the built app, its helper
# (PlayerArt) run as root the way ambientd runs it, and a pretend player (test/player) that tells Android its songs.
#   source tools/dev-env.sh && ./build.sh && test/player_emulator_test.sh
# It only ever talks to an emulator, never to a car. The emulator is Android 6 (as in tools/screenshots.sh); the car is
# Android 4.4.2, where the same public classes do this their own older way, and where root may listen without the
# detour in test/player's AsSystem.java: this can't stand in for a try in the car.
set -euo pipefail
cd "$(dirname "$0")/.."
SDK=${ANDROID_HOME:?source tools/dev-env.sh first}
ADB=$SDK/platform-tools/adb
APK=${1:-build/app/AmbientPlus.apk}
AVD=${AP_AVD:-ap_gen5w}
R=/data/local/tmp/ap-player; W=build/player; PKG=lightvibes.app; NP=/data/data/$PKG/files/nowplaying
[ -f "$APK" ] || { echo "no $APK: run ./build.sh first"; exit 1; }
fail=0
check() { if [ "$2" = "$3" ]; then echo "ok    $1"; else echo "FAIL  $1: wanted '$2', got '$3'"; fail=1; fi; }

# ---- the pretend player
rm -rf "$W"; mkdir -p "$W/classes" "$W/dex"
BT=$SDK/build-tools/$(ls "$SDK/build-tools" | sort -V | tail -1); JAR=$SDK/platforms/android-19/android.jar
javac -nowarn --release 8 -Xlint:-options -encoding UTF-8 -cp "$JAR" -d "$W/classes" test/player/src/ambientplus/testplayer/*.java 2>/dev/null
"$BT/d8" --release --min-api 19 --lib "$JAR" --output "$W/dex" "$W"/classes/ambientplus/testplayer/*.class
"$BT/aapt" package -f -M test/player/AndroidManifest.xml -I "$JAR" -F "$W/player.apk"
(cd "$W/dex" && zip -q ../player.apk classes.dex)
keytool -genkeypair -keystore "$W/test.keystore" -storepass test-player -keypass test-player -alias t -keyalg RSA \
    -keysize 2048 -validity 30 -dname "CN=Test player" >/dev/null 2>&1
"$BT/apksigner" sign --ks "$W/test.keystore" --ks-pass pass:test-player --min-sdk-version 19 "$W/player.apk" 2>/dev/null

# ---- the emulator, and only the emulator
serial() { "$ADB" devices | awk 'NR > 1 && $2 == "device" && $1 ~ /^emulator-[0-9]+$/ { print $1; exit }'; }
S=$(serial); STARTED=0
if [ -z "$S" ]; then
    "$SDK/emulator/emulator" -avd "$AVD" -no-snapshot -no-boot-anim -no-audio -no-window -gpu swiftshader_indirect > "$W/emulator.log" 2>&1 &
    STARTED=1
    for _ in $(seq 60); do S=$(serial); [ -n "$S" ] && break; sleep 1; done
    [ -n "$S" ] || { echo "the emulator didn't start: see $W/emulator.log"; exit 1; }
fi
A() { "$ADB" -s "$S" "$@"; }
sh_() { A shell "$@" | tr -d '\r'; }
for _ in $(seq 120); do [ "$(sh_ getprop sys.boot_completed 2>/dev/null || true)" = 1 ] && break; sleep 1; done
[ "$(sh_ getprop ro.kernel.qemu)" = 1 ] || { echo "$S isn't an emulator: stopping"; exit 1; }
A root >/dev/null; sleep 1; A wait-for-device
[ "$(sh_ id -u)" = 0 ] || { echo "adb can't be root on $S"; exit 1; }
HELPER=
cleanup() {
    if [ -n "$HELPER" ]; then kill "$HELPER" 2>/dev/null || true; fi
    sh_ "kill \$(cat $R/holder)" >/dev/null 2>&1 || true
    A uninstall ambientplus.testplayer >/dev/null 2>&1 || true
    if [ "$STARTED" = 1 ]; then A emu kill >/dev/null 2>&1 || true; fi
}
trap cleanup EXIT
A uninstall ambientplus.testplayer >/dev/null 2>&1 || true      # one left by a run that broke off has another key
for f in "$APK" "$W/player.apk"; do
    A install -r "$f" 2>&1 | grep -q '^Success' || { echo "$f doesn't install on $S"; exit 1; }
done
sh_ pm clear $PKG >/dev/null
for c in sunset.jpg photo.jpg two.png; do A push "test/art/$c" /data/local/tmp/ >/dev/null; done
sh_ "chmod 644 /data/local/tmp/*.jpg /data/local/tmp/*.png"

play() { sh_ am startservice -n ambientplus.testplayer/.Player "$@" >/dev/null; }
shown() { sh_ "cat $NP/info 2>/dev/null || echo none"; }
sum() { sh_ "md5sum $NP/$1 2>/dev/null" | cut -d' ' -f1; }
until_shown() { local i; for i in $(seq 40); do [ "$(shown)" = "$1" ] && break; sleep 0.25; done; shown; }

# ---- the helper, with its stdin held open as ambientd holds it
P=$(sh_ pm path $PKG); P=${P#package:}; MAIN=ambientplus.app.PlayerArt
if [ "$(sh_ getprop ro.build.version.sdk)" -ge 21 ]; then    # see AsSystem.java: root can't register here, as it can in the car
    T=$(sh_ pm path ambientplus.testplayer); P=$P:${T#package:}; MAIN=ambientplus.testplayer.AsSystem
fi
# (a pipe on the emulator: adb doesn't pass the end of its own input on to an Android this old)
start_helper() {
    sh_ "rm -rf $R; mkdir $R; mknod $R/in p"
    A shell "echo \$\$ > $R/holder; exec sleep 600 > $R/in" </dev/null >/dev/null 2>&1 &
    A shell "CLASSPATH=$P exec app_process /system/bin $MAIN < $R/in" </dev/null > "$W/helper.log" 2>&1 &
    HELPER=$!
    for _ in $(seq 80); do grep -q listening "$W/helper.log" && return; kill -0 "$HELPER" 2>/dev/null || break; sleep 0.25; done
    echo "FAIL  the helper doesn't listen:"; cat "$W/helper.log"; A logcat -d -s AndroidRuntime | tail -15; exit 1
}
start_helper
check "Android lets the helper listen" 1 "$(grep -c 'listening for the head unit' "$W/helper.log")"
play --ei state 3 --es art /data/local/tmp/sunset.jpg
check "a playing song's cover reaches the app" source=player "$(until_shown source=player)"
A pull "$NP/art" "$W/art.jpg" >/dev/null 2>&1 || : > "$W/art.jpg"
check "it is a JPEG" ffd8ff "$(xxd -l 3 -p "$W/art.jpg")"
# what ambientd makes of the player's copy and of the cover itself. sunset.jpg's two strongest colours are nearly tied
# (saving it again with any tool can swap them), so there the set counts, and as the picture is one long blend, a colour
# may land up to 2 of the wheel's 64 steps away; two.png (70% and 30%) has one main colour
near() { [ "$(wc -w <<< "$1")" = "$(wc -w <<< "$2")" ] && paste <(tr ' ' '\n' <<< "$1") <(tr ' ' '\n' <<< "$2") | awk '{ d = $1 - $2; if (d > 2 || d < -2) bad = 1 } END { exit bad }'; }
colours() { build/ambientd-host --art-decode "$1" kia 5 50 1 | tr ' ' '\n' | sed -n '4,$s/:.*//p'; }
[ -x build/ambientd-host ] || { echo "no build/ambientd-host: run ./build.sh test first"; exit 1; }
want=$(colours test/art/sunset.jpg | sort -n | xargs) got=$(colours "$W/art.jpg" | sort -n | xargs)
check "ambientd finds the same colours in it" "$want" "$(near "$want" "$got" && echo "$want" || echo "$got")"
one=$(sum art)
play --es art /data/local/tmp/photo.jpg; sleep 4
check "the next song's cover replaces it" "source=player yes" "$(shown) $([ "$(sum art)" != "$one" ] && echo yes)"
play --ei state 2
check "paused: no cover" none "$(until_shown none)"
play --ei state 3
check "playing again: back" source=player "$(until_shown source=player)"
play --es art none
check "a song without a cover: no cover" none "$(until_shown none)"

# CarPlay's cover is there (as its hook leaves it), and the player tells Android the same picture, then another
U=$(sh_ stat -c %u /data/data/$PKG)
sh_ "cp /data/local/tmp/sunset.jpg $NP/art && cp $NP/art $NP/phone && echo source=carplay > $NP/info && cp $NP/info $NP/phone.info && chown $U:$U $NP/* && chmod 600 $NP/*"
L=$(sh_ "ls -dZ /data/data/$PKG/files" | grep -o 'u:object_r:[^ ]*'); sh_ "chcon $L $NP/*"     # the label the app's own files have
A logcat -c
one=$(sum art)
play --es art /data/local/tmp/sunset.jpg; sleep 4
check "the same picture as CarPlay's: CarPlay's stays" "source=carplay yes yes" "$(shown) $([ "$(sum art)" = "$one" ] && echo yes) $([ -n "$(sum player)" ] && echo yes)"
play --es art /data/local/tmp/two.png
check "another picture: the player's shows" source=player "$(until_shown source=player)"
A pull "$NP/art" "$W/art2.jpg" >/dev/null 2>&1 || : > "$W/art2.jpg"
check "... with the same main colour" "$(colours test/art/two.png | head -1)" "$(colours "$W/art2.jpg" | head -1)"
play --ei state 2
check "the player pauses: CarPlay's comes back" "source=carplay $one" "$(until_shown source=carplay) $(sum art)"

check "the app could open every file (no security label in the way)" 0 "$(A logcat -d | grep -c 'avc.*denied.*nowplaying' || true)"

# who may call the provider
A logcat -c
for s in carplay androidauto player; do play --es intrude $s; done; sleep 2
check "another app can't touch the covers" "3 0" "$(A logcat -d -s TestPlayer:I | grep -c refused) $(A logcat -d -s TestPlayer:I | grep -c ANSWERED || true)"
check "... and didn't" source=carplay "$(shown)"

# the end
play --ei state 3 --es art /data/local/tmp/two.png; until_shown source=player >/dev/null
sh_ "kill \$(cat $R/holder)"
for _ in $(seq 40); do kill -0 "$HELPER" 2>/dev/null || break; sleep 0.25; done
check "its stdin closes: it ends" gone "$(kill -0 "$HELPER" 2>/dev/null && echo there || echo gone)"
HELPER=
check "... and takes its cover back" source=carplay "$(until_shown source=carplay)"
check "no title or artist in what it printed" 0 "$(grep -c Secret "$W/helper.log" || true)"
sed 's/^/      helper: /' "$W/helper.log"
[ $fail = 0 ] && echo "players on the emulator: all passed" || echo "players on the emulator: FAILED"
exit $fail
