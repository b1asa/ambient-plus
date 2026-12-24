#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# For tuning: replaces the head unit's Ambient+ settings with presets/<name>.conf, over adb. The service rereads its
# settings, so it takes effect at once; the app shows the new values the next time it opens. The app must have been
# opened once, so that its settings folder exists and is its own. It writes only the app's settings files (the
# master switch, `enabled`, stays as it is), as root through HMG-API.
#   tools/loadpreset.sh <name> [debug level, default 0]
set -e
cd "$(dirname "$0")/.."
NAME=${1:-}
DEBUG=${2:-0}
DIR=/data/data/lightvibes.app/files/settings
if [ -z "$NAME" ] || [ ! -f "presets/$NAME.conf" ]; then
    echo "loadpreset: no preset \"$NAME\". The presets: $(ls presets | sed -n 's/\.conf$//p' | tr '\n' ' ')"
    exit 1
fi
case $DEBUG in *[!0-9]*|'') echo "loadpreset: the debug level is a number"; exit 1 ;; esac
# the commands go to the unit as a script file, never as a shell string built from the values; values are still
# kept to the characters settings use, so nothing in one can act as shell syntax
T=$(mktemp "${TMPDIR:-/tmp}/ap-preset.XXXXXX"); trap 'rm -f "$T"' EXIT
{
    echo "cd $DIR || exit 1"
    echo 'for f in *; do [ "$f" = enabled ] || rm -f "$f"; done'
    echo "echo $DEBUG > debug"
    grep -v '^[[:space:]]*#' "presets/$NAME.conf" | grep '=' | while IFS= read -r line; do
        key=${line%%=*}; value=${line#*=}
        case $key in ''|*[!a-z0-9_]*) echo "loadpreset: bad key \"$key\"" >&2; exit 1 ;; esac
        case $value in *[!A-Za-z0-9\ .,:#+_-]*) echo "loadpreset: $key: a value with characters settings don't use" >&2; exit 1 ;; esac
        printf "echo '%s' > %s\n" "$value" "$key"
    done
} > "$T"
adb push "$T" /data/local/tmp/ap-preset.sh >/dev/null
adb shell "hmgapid sh 'sh /data/local/tmp/ap-preset.sh; rm -f /data/local/tmp/ap-preset.sh'"
echo "loadpreset: $NAME is on the head unit (debug $DEBUG)"
