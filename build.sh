#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Builds Ambient+ on a Mac.
#   ./build.sh         the service for the car, the app, the album-art hooks, the HMG-API mod with its signed install
#                      packages, the NEMESIS package, and the source package, in dist/
#   ./build.sh test    all of that, then the Mac build of the service and every test
# AP_DIST=<folder> puts the packages there instead of dist/ (to test a build without replacing the ones in dist/).
# The toolchain this checkout is tested with: source tools/dev-env.sh first.
# Needs: zig (or Python's ziglang package), git, python3, openssl, zip, unzip, a JDK, the Android SDK (build-tools
# and platforms;android-19), an HMG-API checkout (HMGAPI_DIR) and the author key (HMGAPI_KEY). The tests need numpy.
set -euo pipefail
cd "$(cd "$(dirname "$0")" && pwd)"
MODE=${1:-build}
case $MODE in build|test) ;; *) echo "usage: ./build.sh [test]"; exit 2 ;; esac
VERSION=$(tr -d ' \n' < VERSION)
say() { printf '%s\n' "$*"; }
size() { say "  $1: $(wc -c < "$1" | tr -d ' ') bytes"; }

# ---------- tools and inputs ----------
if command -v zig >/dev/null; then ZIG=(zig cc)
elif python3 -c 'import ziglang' 2>/dev/null; then ZIG=(python3 -m ziglang cc)
else say "build: needs zig (brew install zig, or pip install ziglang; tools/dev-env.sh sets one up)"; exit 1
fi
if [ -z "${ANDROID_HOME:-}" ]; then
    for d in "$HOME/Library/Android/sdk" /opt/homebrew/share/android-commandlinetools; do
        [ -d "$d/build-tools" ] && { ANDROID_HOME=$d; break; }
    done
fi
SDK=${ANDROID_HOME:?set ANDROID_HOME to the Android SDK}
BT=$SDK/build-tools/$(ls "$SDK/build-tools" | sort -V | tail -1)
JAR=$SDK/platforms/android-19/android.jar
[ -f "$JAR" ] || { say "build: no $JAR (sdkmanager 'platforms;android-19')"; exit 1; }
if [ -z "${HMGAPI_DIR:-}" ]; then
    if [ -d third_party/HMG-API ]; then HMGAPI_DIR=third_party/HMG-API; else HMGAPI_DIR=../HMG-API; fi
fi
[ -d "$HMGAPI_DIR/core/runtime" ] || { say "build: no HMG-API checkout at $HMGAPI_DIR (set HMGAPI_DIR)"; exit 1; }
KEY=${HMGAPI_KEY:-$HOME/.hmgapi/author.key}
KS=${AP_APP_KEYSTORE:-$HOME/.hmgapi/ambient-plus-app.keystore}
ID=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["id"])' mod/mod.json)

# third-party code, at the commits Ambient+ was built and tested with
fetch() {   # fetch <folder> <url> <commit>
    # unpacked from the source package: the folder holds that commit's files, without git
    if [ -d "third_party/$1" ] && [ ! -d "third_party/$1/.git" ]; then say "third_party/$1: as shipped ($3)"; return; fi
    if [ ! -d "third_party/$1/.git" ]; then mkdir -p third_party && git clone -q "$2" "third_party/$1"; fi
    if [ "$(git -C "third_party/$1" rev-parse HEAD)" != "$3" ]; then
        git -C "third_party/$1" fetch -q origin && git -C "third_party/$1" -c advice.detachedHead=false checkout -q "$3"
    fi
}
fetch tinyalsa https://github.com/tinyalsa/tinyalsa a7cd26a17fe2add2ff38d2f281ed0b919187a068
fetch stb https://github.com/nothings/stb 21866938dc8288aec83f31bb02e655a0d3847cd7
STB_SHA=dfc2aadda6295f67f677587773f25e5bf8c8ad427ed0db7c518525c91e72e020
[ "$(shasum -a 256 third_party/stb/stb_image.h | cut -d' ' -f1)" = "$STB_SHA" ] \
    || { say "build: third_party/stb/stb_image.h isn't stb_image v2.34 as tested (SHA-256 differs)"; exit 1; }

DIST=${AP_DIST:-dist}
mkdir -p build "$DIST"

# ---------- 1. the service and the field probes, for the head unit: static ARMv7 (musl), no bionic needed ----------
say "== ARM binaries"
TA=third_party/tinyalsa/src
PCM=("$TA/pcm.c" "$TA/pcm_hw.c" "$TA/limits.c" "$TA/snd_card_plugin.c")
MIX=("$TA/mixer.c" "$TA/mixer_hw.c")
ARM=("${ZIG[@]}" -target arm-linux-musleabihf -mcpu=cortex_a7 -static -Os -s -Ithird_party/tinyalsa/include -Ithird_party/stb)
DAEMON=()
for f in src/*.c; do [ "$f" = src/capture_host.c ] || DAEMON+=("$f"); done
"${ARM[@]}" -DAP_VERSION="\"$VERSION\"" -o build/ambientd "${DAEMON[@]}" "${PCM[@]}" "${MIX[@]}" -lm
"${ARM[@]}" -DAP_VERSION="\"$VERSION\"" -DAP_NEMESIS -o build/ambientd-nemesis "${DAEMON[@]}" "${PCM[@]}" "${MIX[@]}" -lm
"${ARM[@]}" -o build/ap-listen src/probe/listen.c "${PCM[@]}" -lm
"${ARM[@]}" -o build/ap-controls src/probe/controls.c "${MIX[@]}" "$TA/snd_card_plugin.c"
size build/ambientd; size build/ambientd-nemesis; size build/ap-listen; size build/ap-controls

# ---------- 2. the app, once for each of the two it runs under ----------
# what the app is built for: host <folder> <true|false: NEMESIS>
host() {
    local name=HMG-API public=/data/hmgapi/public/ambient-plus
    [ "$2" = false ] || { name=NEMESIS; public=/data/ambient-plus/public; }
    mkdir -p "$1/ambientplus/app"
    printf '%s\n' "// made by build.sh" "package ambientplus.app;" "" \
        "/** What runs this build of Ambient+, and where its service leaves things for the app. */" "final class Host {" \
        "    static final boolean NEMESIS = $2;" "    static final String NAME = \"$name\", PUBLIC = \"$public\";" "" \
        "    private Host() { }" "}" > "$1/ambientplus/app/Host.java"
}
app() {     # app <folder> <true|false: NEMESIS>
    local A=$1
    rm -rf "$A"
    mkdir -p "$A/gen/ambientplus/app" "$A/classes" "$A/dex" "$A/assets/presets" "$A/assets/licenses" "$A/res/drawable-hdpi"
    host "$A/gen" "$2"
    # the colour wheels: generated from the service's own tables, so the two always agree
    python3 tools/wheel_tables.py src/wheels.h "$A/gen/ambientplus/app/WheelTables.java"
    # the built-in presets the app lists, and the license texts of the code compiled into the service, word for word
    for p in $(sed -n 's/.*BUILT_IN = {\(.*\)};.*/\1/p' app/src/ambientplus/app/Modes.java | tr -d '" ' | tr ',' ' '); do
        cp "presets/$p.conf" "$A/assets/presets/" || { say "build: no presets/$p.conf for the app's built-in $p"; exit 1; }
    done
    cp third_party/tinyalsa/NOTICE "$A/assets/licenses/tinyalsa.txt"
    cp third_party/stb/LICENSE "$A/assets/licenses/stb_image.txt"
    python3 tools/make_icons.py --app "$A/res/drawable-hdpi/ic_app.png"
    # the manifest, with the version from VERSION; the version code counts up with it: Android refuses a
    # lower one as an update (1.2.3-alpha.4: 1020304, -beta.4: 1020334, -rc.4: 1020364, 1.2.3 itself: 1020399)
    CODE=$(python3 -c 'import re,sys
m = re.fullmatch(r"(\d+)\.(\d+)\.(\d+)(?:-(alpha|beta|rc)\.(\d+))?", sys.argv[1]) or sys.exit("VERSION: not x.y.z[-alpha.n|-beta.n|-rc.n]")
a, b, c, n = (int(m[i] or 0) for i in (1, 2, 3, 5)); n < 30 or sys.exit("VERSION: the number after the tag must be under 30")
print(a * 1000000 + b * 10000 + c * 100 + {"alpha": n, "beta": 30 + n, "rc": 60 + n}.get(m[4], 99))' "$VERSION")
    sed -e "s/@VERSION@/$VERSION/" -e "s/@CODE@/$CODE/" app/AndroidManifest.xml > "$A/AndroidManifest.xml"
    if [ "$2" = true ]; then    # no hooks hand covers in there: the provider is closed to other apps, and so is PhoneArt
        python3 - "$A/AndroidManifest.xml" <<'PY'
import re, sys
t = open(sys.argv[1]).read()
t, n = re.subn(r'(<provider\b[^>]*android:exported=)"true"( />)',
               r'\1"false"\2\n        <service android:name="ambientplus.app.PhoneArt" android:exported="false" />', t)
n == 1 and t.count('exported="true"') == 0 or sys.exit("build: the manifest should hold one exported <provider>, and nothing else exported")
open(sys.argv[1], "w").write(t)
PY
    fi
    find app/src "$A/gen" -name '*.java' | sed 's/.*/"&"/' > "$A/sources.txt"
    javac -nowarn --release 8 -Xlint:-options -encoding UTF-8 -cp "$JAR" -d "$A/classes" @"$A/sources.txt"
    "$BT/d8" --release --min-api 19 --lib "$JAR" --output "$A/dex" $(find "$A/classes" -name '*.class')
    "$BT/aapt" package -f -M "$A/AndroidManifest.xml" -S "$A/res" -A "$A/assets" -I "$JAR" -F "$A/unsigned.apk"
    (cd "$A/dex" && zip -q ../unsigned.apk classes.dex)
    "$BT/zipalign" -f 4 "$A/unsigned.apk" "$A/aligned.apk"
    # Android 4.4 reads only v1 signatures
    "$BT/apksigner" sign --ks "$KS" --ks-pass pass:ambient-plus-app --key-pass pass:ambient-plus-app --ks-key-alias app \
        --min-sdk-version 19 --v1-signing-enabled true --v2-signing-enabled false --out "$A/AmbientPlus.apk" "$A/aligned.apk"
}
say "== app"
if [ ! -f "$KS" ]; then   # first build: the app's own key. Keep it: an update must carry the first install's key
    say "build: making the app's signing key at $KS"
    mkdir -p "$(dirname "$KS")"
    keytool -genkeypair -keystore "$KS" -storepass ambient-plus-app -keypass ambient-plus-app -alias app \
        -keyalg RSA -keysize 2048 -validity 15000 -dname "CN=Ambient Plus" >/dev/null
fi
A=build/app AN=build/app-nemesis
app "$A" false & APP1=$!
app "$AN" true & APP2=$!
wait $APP1 || { say "build: the app failed"; exit 1; }
wait $APP2 || { say "build: the app for NEMESIS failed"; exit 1; }
size "$A/AmbientPlus.apk"; size "$AN/AmbientPlus.apk"

# ---------- 3. the album-art hooks, against HMG-API's hook runtime (not shipped: the car has its own) ----------
say "== hooks"
H=build/hooks
rm -rf "$H"
mkdir -p "$H/stubs" "$H/runtime" "$H/classes" "$H/dex"
# HMG-API's path may hold spaces or a ':', so sources go to javac in argument files of quoted names, and the
# classpaths below are relative
quoted() { find "$@" -name '*.java' | sed 's/.*/"&"/'; }
quoted "$HMGAPI_DIR/core/runtime/stubs" > "$H/stubs.txt"
quoted "$HMGAPI_DIR/core/runtime/java" > "$H/runtime.txt"
quoted hooks/src > "$H/hooks.txt"
JC=(javac -nowarn --release 8 -Xlint:-options -encoding UTF-8)
"${JC[@]}" -cp "$JAR" -d "$H/stubs" @"$H/stubs.txt"
"${JC[@]}" -cp "$JAR:$H/stubs" -d "$H/runtime" @"$H/runtime.txt"
"${JC[@]}" -cp "$JAR:$H/stubs:$H/runtime" -d "$H/classes" @"$H/hooks.txt"
"$BT/d8" --release --min-api 19 --lib "$JAR" --classpath "$H/stubs" --classpath "$H/runtime" --output "$H/dex" \
    $(find "$H/classes" -name '*.class')
(cd "$H/dex" && rm -f ../hooks.jar && zip -q ../hooks.jar classes.dex)
size "$H/hooks.jar"

# ---------- 4. the mod folder ----------
say "== mod"
M=build/mod
rm -rf "$M"
mkdir -p "$M/app" "$M/icons" "$M/defaults"
# mod.json gets its version from VERSION (the one place it is set)
python3 - mod/mod.json "$M/mod.json" "$VERSION" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
out = {}
for k, v in d.items():
    out[k] = v
    if k == "name":
        out["version"] = sys.argv[3]
open(sys.argv[2], "w").write(json.dumps(out, indent=2, ensure_ascii=False) + "\n")
PY
cp mod/settings.json mod/lights.sh mod/open.sh build/ambientd "$H/hooks.jar" "$M/"
# the license and the notices go with the binaries
cp LICENSE NOTICE "$M/"
chmod 755 "$M/lights.sh" "$M/open.sh" "$M/ambientd"
cp "$A/AmbientPlus.apk" "$M/app/"
python3 tools/make_icons.py --tiles "$M/icons"
# the service's settings until the app is first opened: the Auto preset, one file a key
while IFS= read -r line || [ -n "$line" ]; do
    case $line in ''|'#'*) continue ;; esac
    printf '%s\n' "${line#*=}" > "$M/defaults/${line%%=*}"
done < presets/auto.conf

say "== NEMESIS package"
N=build/nemesis
rm -rf "$N"
mkdir -p "$N/app"
cp -R nemesis/NEMESIS.data nemesis/scripts nemesis/svc LICENSE NOTICE "$M/defaults" "$N/"
cp build/ambientd-nemesis "$N/ambientd"
cp "$AN/AmbientPlus.apk" "$N/app/"
python3 tools/make_icons.py --app "$N/icon.png"
chmod 755 "$N/ambientd" "$N"/scripts/*.sh "$N"/svc/*.sh

# the one version: the service, the app, the mod and the package names must all say it
apk_version() { "$BT/aapt" dump badging "$1" | sed -n "s/.*versionName='\([^']*\)'.*/\1/p"; }
APKV=$(apk_version "$A/AmbientPlus.apk") APKN=$(apk_version "$AN/AmbientPlus.apk")
MODV=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["version"])' "$M/mod.json")
for d in build/ambientd build/ambientd-nemesis; do
    grep -qF "$VERSION" $d || { say "build: $d doesn't hold version $VERSION"; exit 1; }
done
[ "$APKV $APKN" = "$VERSION $VERSION" ] || { say "build: the app says version $APKV (NEMESIS: $APKN), VERSION says $VERSION"; exit 1; }
# each service must be its own kind: the folder it writes to is only in that one
[ "$(grep -c /data/ambient-plus/public build/ambientd-nemesis build/ambientd | tr '\n' ' ')" = "build/ambientd-nemesis:1 build/ambientd:0 " ] \
    || { say "build: the two services are mixed up"; exit 1; }
[ "$MODV" = "$VERSION" ] || { say "build: mod.json says version $MODV, VERSION says $VERSION"; exit 1; }

# ---------- 5. install packages: signed ones for HMG-API, one for NEMESIS ----------
say "== packages"
rm -f "$DIST/$ID"-v*.zip "$DIST/$ID"-v*-source.tar.gz
python3 tools/sign.py "$M" "$DIST" "$KEY"
python3 tools/nemesis_package.py "$N" "$DIST" "$VERSION" "$HMGAPI_DIR"
for z in .hmgapi.zip -hmgapi-usb.zip -nemesis-usb.zip -nemesis-package.zip; do
    [ -f "$DIST/$ID-v$VERSION$z" ] || { say "build: no $DIST/$ID-v$VERSION$z"; exit 1; }
done

# ---------- 6. the source package (the license asks for the source beside what was built from it) ----------
SRC=$DIST/$ID-v$VERSION-source.tar.gz
python3 - "$SRC" "$ID-v$VERSION" <<'PY'
import os, subprocess, sys, tarfile
out, top = sys.argv[1], sys.argv[2]
git = subprocess.run(["git", "ls-files", "-co", "--exclude-standard", "-z"], capture_output=True)
if git.returncode == 0:
    listed = git.stdout.decode().split("\0")
else:   # built from an unpacked source package: its own files again, as .gitignore would (third_party/ is added below)
    import fnmatch
    top_dirs = {"build", "dist", "third_party", "research", "archive", ".git"}
    ignored = [".DS_Store", "CLAUDE.md", "*.keystore", "*.key", "*.raw", "core"]
    listed = []
    for root, dirs, names in os.walk("."):
        dirs[:] = [d for d in dirs if not (root == "." and d in top_dirs) and d != "__pycache__"]
        listed += [os.path.relpath(os.path.join(root, n)) for n in names
                   if not any(fnmatch.fnmatch(n, g) for g in ignored)]
paths = sorted(p for p in listed if p and os.path.isfile(p) and not os.path.islink(p))
for root, dirs, names in os.walk("third_party/tinyalsa"):
    dirs[:] = [d for d in dirs if d != ".git"]
    paths += sorted(os.path.join(root, n) for n in names if os.path.isfile(os.path.join(root, n)))
paths += ["third_party/stb/stb_image.h", "third_party/stb/LICENSE"]
def no_owner(entry):   # the package is public: leave out the account name of whoever built it
    entry.uid = entry.gid = 0
    entry.uname = entry.gname = ""
    return entry
with tarfile.open(out, "w:gz") as t:
    for p in paths:
        t.add(p, arcname=top + "/" + p, recursive=False, filter=no_owner)
PY
size "$SRC"

[ "$MODE" = test ] || exit 0

# =====================================================================================================================
# ./build.sh test
# =====================================================================================================================
say "== Mac build of the service"
HOST=(cc -O2 -Wall -Wextra -DAP_VERSION="\"$VERSION\"" -Ithird_party/stb)
MODULES=()
for f in src/*.c; do case $f in src/capture_alsa.c|src/main.c) ;; *) MODULES+=("$f") ;; esac; done
"${HOST[@]}" -o build/ambientd-host src/main.c "${MODULES[@]}" -lm -lpthread
size build/ambientd-host

say "== lamp logic (test/test_lamp.c)"
cc -O1 -Wall -Wextra -DAP_VERSION="\"$VERSION\"" -Ithird_party/stb -o build/test_lamp test/test_lamp.c "${MODULES[@]}" -lm -lpthread
bash test/lamp_parts.sh build/test_lamp

say "== the service on NEMESIS (test/test_nemesis.c), and its package's scripts"
NONEM=()   # test_nemesis.c compiles main.c and nemesis.c in itself
for f in "${MODULES[@]}"; do [ "$f" = src/nemesis.c ] || NONEM+=("$f"); done
cc -O1 -Wall -Wextra -DAP_VERSION="\"$VERSION\"" -Ithird_party/stb -o build/test_nemesis test/test_nemesis.c "${NONEM[@]}" -lm -lpthread
build/test_nemesis test/nemesis_standin.py
bash test/nemesis_scripts_test.sh build/nemesis

say "== album art decoding (test/test_art.c)"
cc -O1 -Wall -Wextra -o build/test_art test/test_art.c -lm
build/test_art

say "== app logic (Java)"
J=build/jtest
rm -rf "$J"; mkdir -p "$J/gen/ambientplus/app"
host "$J/gen" false
python3 tools/wheel_tables.py src/wheels.h "$J/gen/ambientplus/app/WheelTables.java"
{ find app/src "$J/gen" -name '*.java'; ls test/*.java; } | sed 's/.*/"&"/' > "$J/sources.txt"
javac -nowarn --release 8 -Xlint:-options -encoding UTF-8 -cp "$JAR" -d "$J/classes" @"$J/sources.txt"
JR=(java -cp "$J/classes:$JAR")   # android.jar only so the classes load: the tests call no Android code
"${JR[@]}" ambientplus.app.LampCheckTest "$J/qr-grids.txt"
python3 test/qr_read_check.py "$J/qr-grids.txt"
"${JR[@]}" ambientplus.app.AppLogicTest
"${JR[@]}" ambientplus.app.NamedColoursTest src/wheels.h
"${JR[@]}" ambientplus.app.ArtStateTest
"${JR[@]}" ambientplus.app.SwingTest src/settings.c | tail -1
"${JR[@]}" ambientplus.app.AccentTest src/wheels.h | tail -1
"${JR[@]}" ambientplus.app.ArtStoreTest
"${JR[@]}" ambientplus.app.PlayerCoverTest test/art
"${JR[@]}" ambientplus.app.PhoneCoverTest
"${JR[@]}" ambientplus.app.DefaultsTest src/settings.c src/auto.h app/src/ambientplus/app

say "== album art from CarPlay and Android Auto, off the car (hooks)"
HT=build/htest
rm -rf "$HT"; mkdir -p "$HT/relay" "$HT/hook"
{ find hooks/test/stubs/com/tcc -name '*.java'
  ls hooks/src/ambientplus/hooks/{ArtScan,ArtRelay,ArtFiles}.java hooks/test/ArtRelayTest.java; } | sed 's/.*/"&"/' > "$HT/relay.txt"
javac -nowarn --release 8 -Xlint:-options -encoding UTF-8 -d "$HT/relay" @"$HT/relay.txt"
java -cp "$HT/relay" ambientplus.hooks.ArtRelayTest
{ find hooks/test/jvm hooks/test/stubs hooks/src -name '*.java'; ls hooks/test/{NowPlaying,AndroidAuto}HookTest.java; } | sed 's/.*/"&"/' > "$HT/hook.txt"
javac -nowarn --release 8 -Xlint:-options -encoding UTF-8 -d "$HT/hook" @"$HT/hook.txt"
java -cp "$HT/hook" ambientplus.hooks.NowPlayingHookTest
java -cp "$HT/hook" ambientplus.hooks.AndroidAutoHookTest
# hooks.jar must hold the hook package and nothing else (HMG-API's runtime is the car's own)
CLASSES=$("$BT/dexdump" "$H/hooks.jar" | sed -n "s/^  Class descriptor  : 'L\(.*\);'/\1/p")
OUTSIDE=$(printf '%s\n' "$CLASSES" | grep -v '^ambientplus/hooks/' || true)
[ -z "$OUTSIDE" ] || { say "FAIL hooks.jar holds classes outside ambientplus/hooks/:"; say "$OUTSIDE"; exit 1; }
say "hooks.jar: $(printf '%s\n' "$CLASSES" | grep -c .) classes, all in ambientplus/hooks/"

say "== synthetic song"
[ -f build/song.raw ] || python3 test/make_test_audio.py build/song.raw
export AP_FAST=25   # what is heard, and when the light answers, without the pacing of fast light changes (rate_test.py has that)
say "beats: $(build/ambientd-host --analyze build/song.raw | grep -c BEAT) (expected about 24)"
for d in test/presets/*/; do
    say "$(basename "$d"): $(build/ambientd-host --analyze build/song.raw "$d" | grep -c DRY) lamp commands"
done

say "== album artwork"
NOART=()   # test_artsrc.c compiles art.c in itself
for f in "${MODULES[@]}"; do [ "$f" = src/art.c ] || NOART+=("$f"); done
cc -O1 -Wall -Wextra -DAP_VERSION="\"$VERSION\"" -Ithird_party/stb -o build/test_artsrc test/test_artsrc.c "${NOART[@]}" -lm -lpthread
build/test_artsrc build/ambientd-host | grep -v '^[0-9][0-9]-[0-9][0-9] '
NOPL=()    # test_players.c compiles players.c in itself
for f in "${MODULES[@]}"; do [ "$f" = src/players.c ] || NOPL+=("$f"); done
cc -O1 -Wall -Wextra -DAP_VERSION="\"$VERSION\"" -Ithird_party/stb -o build/test_players test/test_players.c "${NOPL[@]}" -lm -lpthread
build/test_players
bash test/art_cli_test.sh build/ambientd-host build/song.raw
bash test/discovery_readonly_test.sh

say "== Auto"
cc -O1 -Wall -Wextra -o build/test_auto test/test_auto.c -lm
build/test_auto
[ -f build/songs/talk.json ] || python3 test/make_songs.py build/songs
say "== lamp command rate, and fast light changes off and on"
python3 test/rate_test.py build/ambientd-host build/song.raw build/songs
python3 test/auto_eval.py build/ambientd-host build/songs --check | sed -n '/^talk (share/,$p'

say "== Night Drive"
python3 test/nightdrive_test.py build/ambientd-host build/songs/pop124.raw > build/nightdrive.log 2>&1 \
    || { cat build/nightdrive.log; exit 1; }
tail -1 build/nightdrive.log

say "== timing, and calmer while driving"
python3 test/timing_test.py build/ambientd-host

say "== light timing from a phone video"
python3 test/lamp_video_test.py > build/lamp_video.log 2>&1 || { cat build/lamp_video.log; exit 1; }
tail -1 build/lamp_video.log

say "== the mod through HMG-API's engine (EV6, US, 260507)"
if [ -n "${HMGAPI_SDK:-}" ] && [ -d "$HMGAPI_SDK" ]; then
    WIRELESS_MOD_JSON=${WIRELESS_MOD_JSON:-../ref/hmgapi-wireless-cp-aa/wireless-carplay-aa/mod.json} \
        HMGAPI_DIR="$HMGAPI_DIR" sh test/mod_engine_test.sh "$M" > build/mod_engine.log 2>&1 \
        && ok=1 || ok=0
    grep -v '^hooks' build/mod_engine.log || true
    [ $ok = 1 ] || { say "FAIL the mod through HMG-API's engine"; exit 1; }
else
    say "skipped: HMGAPI_SDK isn't set (tools/hmgapi-sdk.sh builds HMG-API's mod SDK; tools/dev-env.sh finds it)"
fi

say "== README"
if [ -f README.md ]; then python3 test/readme_check.py; else say "skipped: no README.md yet"; fi
say "all tests passed"
