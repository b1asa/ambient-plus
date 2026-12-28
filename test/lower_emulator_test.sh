#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# The lamp's helper with a car's lower light (LowerLight) and its speed-limit sign (SpeedSign), on the Android emulator: the
# helper from the built app, and pretend services (test/lower) whose calls have other numbers than any car's.
#   source tools/dev-env.sh && ./build.sh && test/lower_emulator_test.sh
# It only ever talks to an emulator, never to a car. The emulator is Android 6 and the car 4.4.2.
set -euo pipefail
cd "$(dirname "$0")/.."
SDK=${ANDROID_HOME:?source tools/dev-env.sh first}
ADB=$SDK/platform-tools/adb AVD=${AP_AVD:-ap_gen5w} W=build/lowemu R=/data/local/tmp/ap-low
APK=build/app/AmbientPlus.apk
[ -f "$APK" ] || { echo "no $APK: run ./build.sh first"; exit 1; }
fail=0
check() { if [ "$2" = "$3" ]; then echo "ok    $1"; else echo "FAIL  $1: wanted '$2', got '$3'"; fail=1; fi; }
rm -rf "$W"; mkdir -p "$W/classes" "$W/dex"
BT=$SDK/build-tools/$(ls "$SDK/build-tools" | sort -V | tail -1); JAR=$SDK/platforms/android-19/android.jar
find test/lower -name '*.java' | sed 's/.*/"&"/' > "$W/sources.txt"
javac -nowarn --release 8 -Xlint:-options -encoding UTF-8 -cp "$JAR" -d "$W/classes" @"$W/sources.txt"
"$BT/d8" --release --min-api 19 --lib "$JAR" --output "$W/dex" $(find "$W/classes" -name '*.class')
(cd "$W/dex" && zip -q ../car.jar classes.dex)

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
SE=$(sh_ getenforce)
car_stop() { sh_ "[ -f $R/pid ] && kill \$(cat $R/pid); rm -f $R/pid" >/dev/null 2>&1 || true; }
cleanup() {
    car_stop; sh_ "kill \$(cat $R/sign.pid $R/unasked.pid)" >/dev/null 2>&1 || true; sh_ "rm -rf $R" >/dev/null 2>&1 || true
    [ "$SE" != Enforcing ] || A shell setenforce 1 >/dev/null 2>&1 || true
    if [ "$STARTED" = 1 ]; then A emu kill >/dev/null 2>&1 || true; fi
}
trap cleanup EXIT
A shell setenforce 0        # Android 6 lets nobody add a service of its own
sh_ "mkdir -p $R/dalvik-cache"
A push "$APK" $R/app.apk >/dev/null 2>&1; A push "$W/car.jar" $R/car.jar >/dev/null 2>&1

car() {     # car MODE COLOURS SPEED R G B [slow]
    car_stop
    A shell "cd $R; rm -f car.log; CLASSPATH=$R/car.jar ANDROID_DATA=$R setsid app_process /system/bin ambientplus.testlower.PretendCar $* > car.log 2>&1 < /dev/null & echo \$! > $R/pid; sleep 1"
    for _ in $(seq 40); do sh_ "cat $R/car.log" | grep -q there && return; sleep 0.25; done
    echo "the pretend car didn't start: $(sh_ "cat $R/car.log")"; exit 1
}
# helper CLASSPATH, its lines on stdin; what it said, on one line
helper() {
    cat > "$W/in"; A push "$W/in" $R/in >/dev/null 2>&1
    sh_ "cd $R; (cat in; sleep 1) | CLASSPATH=$1 ANDROID_DATA=$R app_process /system/bin ambientplus.app.LampBridge com.hkmc.micom.system 2>&1" | tr '\n' ' ' | sed 's/ $//'
}
state() { sh_ "tail -n 1 $R/car.log"; }

# the speed-limit sign's part, further down: questions on file 3, answers on file 4, as ambientd has it
cat > "$W/ask.sh" <<'EOF'
# ask.sh NAME CLASSPATH [seconds]: asks for the limit, twice, and for the frame; with seconds, once, and then for something else
cd ${0%/*}; rm -f $1.q $1.in $1.ans; mknod $1.q p; mknod $1.in p
CLASSPATH=$2 ANDROID_DATA=$PWD app_process /system/bin ambientplus.app.LampBridge com.hkmc.micom.system ask 3< $1.q 0< $1.in 4> $1.ans > /dev/null 2>&1 &
exec 8> $1.q 9> $1.in
till() { n=0; while [ $(grep -c . $1.ans) -lt $2 ] && [ $n -lt 40 ]; do sleep 0.25; n=$((n + 1)); done; }
echo "1 speed.limit" >&8; till $1 1
if [ -n "$3" ]; then sleep $3; echo "2 hev.71" >&8; till $1 2; else sleep 1; echo "2 speed.limit" >&8; echo "3 speed.sign" >&8; till $1 3; fi
exec 8>&- 9>&-; wait; cat $1.ans
EOF
A push "$W/ask.sh" $R/ask.sh >/dev/null 2>&1
ask() { sh_ "sh $R/ask.sh one $1" | tr '\n' ' ' | sed 's/ $//'; }
sign() {    # sign LIMIT|refuse|quiet [NAME]
    local n=${2:-sign}
    sh_ "[ -f $R/$n.pid ] && kill \$(cat $R/$n.pid)" >/dev/null 2>&1 || true
    A shell "cd $R; rm -f $n.log; CLASSPATH=$R/car.jar ANDROID_DATA=$R setsid app_process /system/bin ambientplus.testlower.PretendSign $1 > $n.log 2>&1 < /dev/null & echo \$! > $R/$n.pid; sleep 1"
    for _ in $(seq 40); do sh_ "cat $R/$n.log" | grep -q there && return; sleep 0.25; done
    echo "the pretend sign didn't start: $(sh_ "cat $R/$n.log")"; exit 1
}
NONE=$(ask $R/app.apk:$R/car.jar)
sign quiet unasked      # a minute's wait, meanwhile the rest
sh_ "sh $R/ask.sh two $R/app.apk:$R/car.jar 62" > "$W/unasked.txt" & UNASKED=$!

check "no such service, and nothing breaks" "ready lower - ok ok" "$(printf 'low? sync\nlow 1 2 3 sync\n' | helper $R/app.apk:$R/car.jar)"
car 1 1 2 64 28 239
check "what the owner has, and the calls' numbers" "ready lower 1 1 2 64 28 239 57 34 21 ok" "$(printf 'low? sync\n' | helper $R/app.apk:$R/car.jar)"
check "a colour of its own" "ready ok" "$(printf 'lowspeed 1\nlowcolours 2\nlow 1 2 3\nlow 300 20 10 sync\n' | helper $R/app.apk:$R/car.jar)"
check "the car has it" "2 2 1 300 20 10" "$(state)"
check "and as it was" "ready ok lower 1 1 2 64 28 239 57 34 21 ok" "$(printf 'low 64 28 239\nlowcolours 1\nlowspeed 2 sync\nlow? sync\n' | helper $R/app.apk:$R/car.jar)"
check "nothing else was called" 0 "$(sh_ "grep -c nobody $R/car.log" || true)"
check "a car whose software lacks the calls: none" "ready lower - ok" "$(printf 'low? sync\n' | helper $R/app.apk)"
check "and it's sent nothing" "1 1 2 64 28 239" "$(printf 'low 9 9 9 sync\n' | helper $R/app.apk >/dev/null; state)"
car 0 0 0 0 0 0
check "a car with one light" "ready lower 0 0 ok" "$(printf 'low? sync\n' | helper $R/app.apk:$R/car.jar)"
car 1 1 2 64 28 239 slow
t0=$(python3 -c 'import time; print(time.time())')
r=$(printf 'low? sync\nlow 1 2 3 sync\n' | helper $R/app.apk:$R/car.jar)
check "a service that takes 5 s holds nobody up" "ready lower - ok ok yes" "$r $(python3 -c "import time; print('yes' if time.time() - $t0 < 6 else 'no')")"

# ---- the speed-limit sign, asked for as ambientd does: questions on file 3, answers on file 4
car_stop
check "a car without the service: no limit, and why" "1 speed.limit - 2 speed.limit - 3 speed.sign none (java.lang.IllegalStateException: no ap.test.frames)" "$NONE"
check "a car whose software lacks it" "1 speed.limit - 2 speed.limit - 3 speed.sign none (java.lang.ClassNotFoundException: Didn't find class \"com.hkmc.micom.IMicomDataCallback\")" "$(ask $R/app.apk | sed 's/" on* *p*a*t*h*)$/")/')"
sign 45
check "the sign, and the frame it's from" "2 speed.limit 45 3 speed.sign 45 00000000000000000000000000002d000000000000000000" "$(ask $R/app.apk:$R/car.jar | sed 's/^1 speed.limit [-45]* //')"
check "it registered once, for the cluster, and nothing else was called" "came ambient-plus 143" "$(sh_ "cat $R/sign.log" | grep -v -e there -e 'listener is gone')"
sign 255
check "the car shows none" "2 speed.limit - 3 speed.sign - 0000000000000000000000000000ff000000000000000000" "$(ask $R/app.apk:$R/car.jar | sed 's/^1 speed.limit - //')"
sign refuse
check "a service that takes nobody" "1 speed.limit - 2 speed.limit - 3 speed.sign none (java.lang.IllegalStateException: refused)" "$(ask $R/app.apk:$R/car.jar)"
sign quiet
check "a service that says nothing" "1 speed.limit - 2 speed.limit - 3 speed.sign none (registered, no frame)" "$(ask $R/app.apk:$R/car.jar)"
wait $UNASKED
check "not asked for a minute, it's gone again" "came ambient-plus 143 went ambient-plus 143 true" "$(sh_ "cat $R/unasked.log" | grep -v there | tr '\n' ' ' | sed 's/ $//')"
[ $fail = 0 ] && echo "lower light and speed-limit sign on the emulator: all passed"
exit $fail
