#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# The NEMESIS package end to end on the Android emulator: its scripts, app and service, in the order NEMESIS runs them,
# with the car's announcements of CarPlay's and Android Auto's covers imitated (test/player's Announce).
#   source tools/dev-env.sh && ./build.sh && test/nemesis_emulator_test.sh
# It only ever talks to an emulator, never to a car. What it can't show: the emulator is Android 6 and the car 4.4.2;
# there is no NEMESIS, lamp, sound loopback or car service in it; and the service is built from the same source for the
# emulator's 64-bit processor, as it can't run the car's 32-bit one.
set -euo pipefail
cd "$(dirname "$0")/.."
SDK=${ANDROID_HOME:?source tools/dev-env.sh first}
ADB=$SDK/platform-tools/adb
AVD=${AP_AVD:-ap_gen5w}
PKG=lightvibes.app; W=build/nememu; N=build/nemesis
I=/data/nemesis/apps/ambient.plus; D=/data/ambient-plus; NP=/data/data/$PKG/files/nowplaying
[ -f "$N/app/AmbientPlus.apk" ] || { echo "no $N: run ./build.sh first"; exit 1; }
fail=0
check() { if [ "$2" = "$3" ]; then printf 'ok    %3d s  %s\n' $SECONDS "$1"; else echo "FAIL  $SECONDS s  $1: wanted '$2', got '$3'"; fail=1; fi; }
rm -rf "$W"; mkdir -p "$W/classes" "$W/dex"

# ---- the service for the emulator's processor, and the pretend car
if command -v zig >/dev/null; then ZIG=(zig cc); else ZIG=(python3 -m ziglang cc); fi
T=third_party/tinyalsa/src; SRC=()
for f in src/*.c; do [ "$f" = src/capture_host.c ] || SRC+=("$f"); done
"${ZIG[@]}" -target aarch64-linux-musl -static -Os -s -Ithird_party/tinyalsa/include -Ithird_party/stb -DAP_NEMESIS -DAP_VERSION='"emulator"' \
    -o "$W/ambientd" "${SRC[@]}" $T/pcm.c $T/pcm_hw.c $T/limits.c $T/snd_card_plugin.c $T/mixer.c $T/mixer_hw.c -lm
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
# this old adb can lose the output of a command: asked again until the end mark is there
pid() {
    local r
    for _ in 1 2 3 4 5; do
        r=$(sh_ "for p in /proc/[0-9]*; do read -r c < \$p/cmdline; case \"\$c\" in $1) echo \${p#/proc/};; esac; done 2>/dev/null; echo end")
        case "$r" in *end) echo "$r" | grep -v end | head -1; return 0;; esac
    done
    echo "adb lost it"
}
SVC="$I/ambientd*/files/settings*" LAMP="/system/bin/app_process*ambientplus.app.LampBridge*"
stop_all() { for x in "$SVC" "$LAMP"; do p=$(pid "$x"); [ -z "$p" ] || sh_ "kill -9 $p" || true; done; }
cleanup() {
    stop_all >/dev/null 2>&1 || true
    A uninstall ambientplus.testplayer >/dev/null 2>&1 || true; A uninstall $PKG >/dev/null 2>&1 || true
    sh_ "rm -rf $I $D /data/local/tmp/ap-nem" || true
    if [ "$STARTED" = 1 ]; then A emu kill >/dev/null 2>&1 || true; fi
}
trap cleanup EXIT
stop_all; A uninstall ambientplus.testplayer >/dev/null 2>&1 || true; A uninstall $PKG >/dev/null 2>&1 || true
sh_ "rm -rf $I $D /data/local/tmp/ap-nem; mkdir -p $I /data/local/tmp/ap-nem; chmod 755 /data/nemesis /data/nemesis/apps $I"
A shell setenforce 0        # Android 6 keeps apps out of a new folder in /data; the car's 4.4 lets them in (as HMG-API's there)
put_package() {             # as NEMESIS unpacks it: everything 0755
    A push "$N/." "$I/" >/dev/null 2>&1; A push "$W/ambientd" "$I/ambientd" >/dev/null 2>&1; sh_ "chmod -R 755 $I"
}
start() { A shell "cd $I; setsid sh $I/svc/ambientd.sh < /dev/null > /dev/null 2>&1 & sleep 1"; }      # a second to let go of adb's terminal
log() { sh_ "cat $D/ambientd.log 2>/dev/null" || true; }
until_log() { for _ in $(seq 80); do log | grep -q "$1" && { echo yes; return; }; sleep 0.25; done; echo no; }

# ---- install, as NEMESIS does it: preinstall, the files, the app, postinstall, the service
put_package
check "preinstall lets it in" "0" "$(sh_ "cd $I; sh $I/scripts/pre.sh; echo \$?" | tail -1)"
A install -r "$N/app/AmbientPlus.apk" 2>&1 | grep -q '^Success' || { echo "the app doesn't install"; exit 1; }
check "postinstall: nothing kept yet" "0" "$(sh_ "cd $I; sh $I/scripts/post.sh; echo \$?" | tail -1)"
A install -r "$W/player.apk" 2>&1 | grep -q '^Success' || { echo "the pretend player doesn't install"; exit 1; }
for c in sunset.jpg photo.jpg; do A push "test/art/$c" /data/local/tmp/ap-nem/ >/dev/null 2>&1; done
sh_ "chmod 755 /data/local/tmp/ap-nem; chmod 644 /data/local/tmp/ap-nem/*"
start
check "the lamp's helper starts" yes "$(until_log 'lamp helper ready')"
check "it has the app listen for covers" yes "$(for _ in $(seq 40); do sh_ "cat $NP/heard" | grep -q listening && { echo yes; break; }; sleep 0.25; done)"
check "this start is counted until it has run well" 1 "$(sh_ "cat $D/starts" | cut -d' ' -f2)"

# ---- covers
TP=$(sh_ pm path ambientplus.testplayer); TP=${TP#package:}
say_() { sh_ "CLASSPATH=$TP app_process /system/bin ambientplus.testplayer.Announce $*"; }
shown() { sh_ "cat $NP/info 2>/dev/null || echo none"; }
until_shown() { for _ in $(seq 60); do [ "$(shown)" = "$1" ] && break; sleep 0.25; done; shown; }
sum() { sh_ "md5sum $1" | cut -d' ' -f1; }
X=/data/local/tmp/ap-nem
say_ carplay cover $X/sunset.jpg
check "CarPlay's cover arrives" "source=carplay $(sum $X/sunset.jpg)" "$(until_shown source=carplay) $(sum $NP/art)"
check "and the light takes its colours" yes "$(for _ in $(seq 20); do sh_ "cat $D/public/art_state" | grep -q state=on && { echo yes; break; }; sleep 0.25; done)"
stamp=$(sh_ "stat -c %y $NP/art"); say_ carplay time; say_ carplay cover $X/sunset.jpg; sleep 1
check "the time, and the same cover again: nothing is written" "$stamp" "$(sh_ "stat -c %y $NP/art")"
say_ androidauto cover $X/photo.jpg
check "Android Auto's cover arrives" "source=androidauto $(sum $X/photo.jpg)" "$(until_shown source=androidauto) $(sum $NP/art)"
say_ androidauto none; sleep 2; one=$(shown)
check "a song without one: it goes after 5 s, not at once" "source=androidauto none" "$one $(until_shown none)"
say_ carplay cover $X/sunset.jpg; until_shown source=carplay >/dev/null
A logcat -c
sh_ "am startservice -n ambientplus.testplayer/.Player --es announce carplay --es file $X/photo.jpg --es intrude carplay" >/dev/null; sleep 2
heard=$(A logcat -d -s TestPlayer:I)
check "another app's announcement isn't believed" "1 $(sum $X/sunset.jpg)" "$(echo "$heard" | grep -c announced) $(sum $NP/art)"
check "nor can it reach the covers or the listener itself" 2 "$(echo "$heard" | grep -c 'intruder.*: refused (java.lang.SecurityException')"
t0=$(python3 -c 'import time; print(time.time())')
r=$(sh_ "am broadcast -a com.hkmc.dipoaudio.dealermodeupdate --ez is_cp_connected false" | grep -c 'completed' || true)
check "a broadcast that waits for its receivers isn't held up" "1 yes" "$r $(python3 -c "import time; print('yes' if time.time() - $t0 < 4 else 'no')")"
check "the phone gone: the cover goes" none "$(until_shown none)"
check "no title or artist in the log" 0 "$(log | grep -ci 'secret' || true)"

# ---- what it costs
P1=$(pid "$SVC") P2=$(pid "$LAMP") P3=$(pid "$PKG*")
pss() { sh_ "cat /proc/$1/smaps" | awk '/^Pss:/ { p += $2 } /^Private_/ { u += $2 } END { printf "%.1f MB in proportion, %.1f MB its own", p / 1024, u / 1024 }'; }
ticks() { sh_ "cat /proc/$1/stat" | sed 's/.*) //' | awk '{ print $12 + $13 }'; }
A shell "CLASSPATH=$TP app_process /system/bin ambientplus.testplayer.Announce carplay time 7" < /dev/null > /dev/null 2>&1 & T7=$!
sleep 1; a1=$(ticks "$P1") a2=$(ticks "$P2") a3=$(ticks "$P3"); sleep 5      # 100 ticks a second
echo "      service: $(pss "$P1"), $((($(ticks "$P1") - a1) * 2)) ms of processor a second, without music"
echo "      helper:  $(pss "$P2"), $((($(ticks "$P2") - a2) * 2)) ms of processor a second (Android 6, 64 bit; the car's 4.4 differs)"
echo "      app:     $(pss "$P3"), $((($(ticks "$P3") - a3) * 2)) ms of processor a second, a song's time announced every second"
wait $T7 || true

# ---- the head unit's own players: the helper the service starts when that is switched on in Settings
HP=$(sh_ pm path $PKG); HP=${HP#package:}
sh_ "mknod $X/in p"
A shell "echo \$\$ > $X/holder; exec sleep 60 > $X/in" < /dev/null > /dev/null 2>&1 &
A shell "CLASSPATH=$HP:$TP exec app_process /system/bin ambientplus.testplayer.AsSystem < $X/in" < /dev/null > "$W/players.log" 2>&1 &
for _ in $(seq 40); do grep -q "listening for the head" "$W/players.log" && break; sleep 0.25; done
sh_ "am startservice -n ambientplus.testplayer/.Player --ei state 3 --es art $X/photo.jpg" > /dev/null
check "a cover of the head unit's own player arrives" source=player "$(until_shown source=player)"
say_ carplay cover $X/sunset.jpg; until_shown source=carplay > /dev/null
check "CarPlay takes over" "source=carplay" "$(shown)"
sh_ "kill \$(cat $X/holder)"; sleep 1
check "the players' helper ends, and CarPlay's cover stays" "source=carplay $(sum $X/sunset.jpg)" "$(shown) $(sum $NP/art)"

# ---- the app, then an update: NEMESIS stops the service (0.2 s), runs preuninstall, removes the app, and installs again
sh_ "am start -n $PKG/ambientplus.app.LightsActivity" >/dev/null; sleep 3
U=$(sh_ stat -c %u /data/data/$PKG)
sh_ "echo 70 > /data/data/$PKG/files/settings/auto_lead_ms; echo mode=beat > /data/data/$PKG/files/presets/Mine; mkdir -p /data/data/$PKG/shared_prefs; echo '<map><string name=\"accent\">dark</string></map>' > /data/data/$PKG/shared_prefs/ui.xml; chown $U:$U /data/data/$PKG/files/settings/auto_lead_ms /data/data/$PKG/files/presets/Mine /data/data/$PKG/shared_prefs /data/data/$PKG/shared_prefs/ui.xml"
A exec-out screencap -p > "$W/app.png" 2>/dev/null || true
sh_ "kill -TERM $P1; sleep 0.2; kill -9 $P1 2>/dev/null" || true; sleep 1
check "stopped: the service and its helper are gone" "" "$(pid "$SVC")$(pid "$LAMP")"
check "a stop that was asked for isn't counted against it" 0 "$(sh_ "ls $D/starts 2>/dev/null" | wc -l | tr -d ' ')"
check "preuninstall" 0 "$(sh_ "cd $I; sh $I/scripts/preun.sh > /dev/null; echo \$?" | tail -1)"
A uninstall $PKG >/dev/null; sh_ "cd $I; sh $I/scripts/postun.sh"; sh_ "rm -rf $I; mkdir -p $I"
put_package; A install -r "$N/app/AmbientPlus.apk" >/dev/null 2>&1; sh_ "cd $I; sh $I/scripts/post.sh" >/dev/null
U=$(sh_ stat -c %u /data/data/$PKG); F=/data/data/$PKG/files
check "after an update the settings and presets are back, and the app's own" "70 mode=beat $U $U 1" \
    "$(sh_ "cat $F/settings/auto_lead_ms $F/presets/Mine" | xargs) $(sh_ "stat -c %u $F/settings/auto_lead_ms $F/presets" | xargs) $(sh_ "grep -c dark /data/data/$PKG/shared_prefs/ui.xml")"
sh_ "am start -n $PKG/ambientplus.app.LightsActivity" >/dev/null; sleep 3
check "the app opens with them" 1 "$(sh_ "dumpsys activity activities" | grep -c 'mFocusedActivity.*LightsActivity' || true)"

# ---- the head unit restarted three times soon after Ambient+ started: it rests, and the app says so
sh_ "echo 'another-boot 3' > $D/starts"; start
for _ in $(seq 20); do [ -n "$(sh_ "cat $D/public/resting 2>/dev/null")" ] && break; sleep 0.25; done
sh_ "am force-stop $PKG; am start -n $PKG/ambientplus.app.LightsActivity" > /dev/null; sleep 3
check "it rests: no helper, nothing sent" "restarts " "$(sh_ "cat $D/public/resting") $(pid "$LAMP")"
A exec-out screencap -p > "$W/resting.png" 2>/dev/null || true
p=$(pid "$SVC"); sh_ "kill -TERM $p"; sleep 1
check "and still stops when told" "" "$(pid "$SVC")"

# ---- removed for good
sh_ "sh $I/scripts/preun.sh > /dev/null; cp $I/scripts/postun.sh /data/local/tmp/ap-nem/postun-ambient.plus.sh"; A uninstall $PKG > /dev/null
sh_ "sh /data/local/tmp/ap-nem/postun-ambient.plus.sh; rm -rf $I"
check "removed: nothing of it left" "" "$(sh_ "ls -d $D /data/data/$PKG 2>/dev/null")"
[ $fail = 0 ] && echo "the NEMESIS package on the emulator: all passed" || { echo "the NEMESIS package on the emulator: FAILED"; }
exit $fail
