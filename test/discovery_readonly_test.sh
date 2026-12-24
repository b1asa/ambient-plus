#!/bin/bash
# tools/discover-nowplaying.sh must only read from the unit. Every adb call must go through unit() / unit_root() or
# be `adb devices` / `adb logcat` (without -c), and every command sent through them must be on the read list.
set -u
S=${1:-tools/discover-nowplaying.sh}
fails=0
CODE=$(mktemp "${TMPDIR:-/tmp}/ap-disc.XXXXXX"); trap 'rm -f "$CODE"' EXIT
grep -vE '^[[:space:]]*#' "$S" > "$CODE"     # comments may say anything
bad() { echo "FAIL: $*"; fails=$((fails + 1)); }

# raw adb uses outside the two helpers
while IFS= read -r l; do bad "adb used directly: $l"; done < <(grep -nE '"\$ADB"|\$ADB ' "$CODE" |
    grep -vE '^[0-9]+:(unit|unit_root)\(\)' | grep -vE '"\$ADB" (devices|logcat -v time)' | grep -vE 'command -v "\$ADB"')

# what goes through unit / unit_root: first word must be a read
allowed='^(getprop|service list|pm list packages|dumpsys (package|audio|activity (providers|broadcasts))|ps|ls)( |$)'
while IFS= read -r l; do
    cmd=$(echo "$l" | sed -E 's/.*unit(_root)? +"?//; s/"? *>.*//')
    echo "$cmd" | grep -qE "$allowed" || bad "not a read: $cmd"
done < <(grep -oE '(unit|unit_root) +[^|;&)]*' "$CODE" | grep -vE '^unit(_root)?\(\)')

# words that must never reach the unit, whatever the quoting
if grep -nE '(unit|unit_root|ADB).*\b(rm|mv|cp|chmod|chown|setprop|am |pm (install|uninstall|disable|enable|clear|hide)|mount|remount|reboot|kill|svc|settings put|input|dd|service call|logcat -c|touch|mkdir|echo)\b' "$CODE" |
   grep -vE 'kill "\$lc"'; then
    bad "a write command near an adb call (above)"
fi
grep -qE 'logcat[^|]*-c' "$CODE" && bad "logcat -c clears the unit's log"

# the helpers themselves
grep -qE "^unit\(\) \{ \"\\\$ADB\" shell \"\\\$@\"" "$S" || bad "unit() changed"
grep -qE "^unit_root\(\) \{ \"\\\$ADB\" shell \"hmgapid sh '\\\$1'\"" "$S" || bad "unit_root() changed"

[ $fails = 0 ] && echo "discovery script: read-only checks passed" || echo "discovery script: $fails problems"
[ $fails = 0 ]
