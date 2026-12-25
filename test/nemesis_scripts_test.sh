#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# The NEMESIS package's scripts and descriptor, off the car: run as NEMESIS runs them (sh with the script's full path), on a
# pretend head unit in a temporary folder, with only the programs an Android 4.4 shell surely has.
#   test/nemesis_scripts_test.sh build/nemesis
set -u
cd "$(dirname "$0")/.."
PKG=$(cd "$1" && pwd)
W=$(mktemp -d "${TMPDIR:-/tmp}/ap-nemscripts.XXXXXX"); trap 'rm -rf "$W"' EXIT
fails=0 checks=0
ok() { checks=$((checks + 1)); if [ "$2" = "$3" ]; then :; else fails=$((fails + 1)); echo "FAIL $1: wanted '$2', got '$3'"; fi; }

# the only outside programs a script may use
mkdir -p "$W/bin"
for p in cat rm chmod sleep; do ln -s "$(command -v $p)" "$W/bin/$p"; done
printf '#!/bin/sh\nn=$(cat "%s/boots" 2>/dev/null || echo 0); echo $((n + 1)) > "%s/boots"; [ "$n" -ge 1 ] && echo 1\n' "$W" "$W" > "$W/bin/getprop"
chmod 755 "$W/bin/getprop"
run() { env -i PATH="$W/bin" AP_ROOT="$W/root" /bin/sh "$@"; }

# a pretend installed package, whose ambientd only notes how it was called
I=$W/root/data/nemesis/apps/ambient.plus
mkdir -p "$I"; cp -R "$PKG/." "$I/"
printf '#!/bin/sh\necho "$*" >> "%s/calls"\nexit 1\n' "$W" > "$I/ambientd"
chmod 755 "$I/ambientd"

# before the install: HMG-API's lighting mods, nothing else, stop it
M=$W/root/data/hmgapi/mods
out=$(run "$PKG/scripts/pre.sh"); ok "no HMG-API: installs" "0 " "$? $out"
mkdir -p "$M/other"; echo '{"id": "other"}' > "$M/other/mod.json"; mkdir "$M/empty"
out=$(run "$PKG/scripts/pre.sh"); ok "another kind of mod: installs" "0 " "$? $out"
mkdir -p "$M/ambient-plus"; cp build/mod/mod.json "$M/ambient-plus/mod.json"
out=$(run "$PKG/scripts/pre.sh"); ok "Ambient+ in HMG-API: refused" 1 "$?"
case "$out" in *"(ambient-plus)"*) ok "and says which" 1 1 ;; *) ok "and says which" "...(ambient-plus)..." "$out" ;; esac

# after it, and before it goes
run "$I/scripts/post.sh"; ok "postinstall never fails, whatever ambientd says" 0 $?
ok "it puts the settings back" "--put-back" "$(cat "$W/calls")"; rm "$W/calls"
run "$I/scripts/preun.sh"; ok "preuninstall never fails" 0 $?
ok "the light first, then the settings" "--give-back --keep" "$(tr '\n' ' ' < "$W/calls" | sed 's/ $//')"; rm "$W/calls"

# after it's gone: Ambient+'s own folder goes only when the package is removed for good
D=$W/root/data/ambient-plus
fresh() { mkdir -p "$D/kept/files" "$D/public" "$W/root/data/other"; echo x > "$D/kept/files/a"; }
fresh; run "$I/scripts/postun.sh"; ok "an update: kept" "0 yes" "$? $([ -f "$D/kept/files/a" ] && echo yes)"
cp "$I/scripts/postun.sh" "$W/postun-ambient.plus.sh"
mkdir -p "$W/root/data/local/tmp/nemesis/stage/ambient.plus"
run "$W/postun-ambient.plus.sh"; ok "a new version waiting: kept" "0 yes" "$? $([ -f "$D/kept/files/a" ] && echo yes)"
rm -r "$W/root/data/local/tmp/nemesis/stage/ambient.plus"
run "$W/postun-ambient.plus.sh"; ok "removed for good: gone, and nothing else" "0 no yes" "$? $([ -e "$D" ] && echo yes || echo no) $([ -d "$W/root/data/other" ] && echo yes)"
run "$W/postun-ambient.plus.sh"; ok "nothing there: fine" 0 $?

# the service: waits for Android, then becomes ambientd, silent
rm -f "$W/boots"
out=$(run "$I/svc/ambientd.sh" 2>&1); ok "the service says nothing and hands on ambientd's status" "1 " "$? $out"
ok "it asked until Android was up" 2 "$(cat "$W/boots")"
ok "ambientd's folders" "/data/data/lightvibes.app/files/settings $I/defaults" "$(cat "$W/calls")"
cat > "$I/ambientd" <<'X'
#!/bin/sh
echo $$ > "${0%/*}/pid"
X
env -i PATH="$W/bin" /bin/sh "$I/svc/ambientd.sh" & P=$!; wait $P
ok "ambientd takes the script's place (NEMESIS watches and stops that process)" "$P" "$(cat "$I/pid")"

# what tools/nemesis_package.py must refuse
try() {     # try <what> <sed on NEMESIS.data> [line for post.sh]
    rm -rf "$W/try"; cp -R "$PKG" "$W/try"
    sed -e "$2" nemesis/NEMESIS.data > "$W/try/NEMESIS.data"
    [ -z "${3:-}" ] || echo "$3" >> "$W/try/scripts/post.sh"
    python3 tools/nemesis_package.py "$W/try" "$W/out" "$(cat VERSION)" "$HMGAPI_DIR" > /dev/null 2>&1 && r=made || r=refused
    ok "$1" "${4:-refused}" "$r"
}
try "as it is" "" "" made
try "a [file] section" '$a\
[file.0]\
target=/system/etc/x\
source=icon.png'
try "a script that writes the system" "" "mount -o remount,rw /system"
try "a script that restarts the head unit" "" "/system/bin/reboot"
try "a script that isn't there" 's#scripts/post.sh#scripts/gone.sh#'
try "a description over 256 characters" "s/^detailed-desc=\"/&$(printf 'x%.0s' $(seq 260))/"
[ $fails = 0 ] && echo "nemesis_scripts_test: all $checks checks passed" || { echo "nemesis_scripts_test: $fails of $checks checks FAILED"; exit 1; }
