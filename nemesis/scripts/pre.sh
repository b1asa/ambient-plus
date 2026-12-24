#!/system/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Before anything is installed: two programs must not drive one lamp, and both would bring the same app.
# AP_ROOT is empty on the car (the tests set it).
for m in "$AP_ROOT"/data/hmgapi/mods/*/mod.json; do
    [ -f "$m" ] || continue
    case "$(cat "$m")" in
        *lightvibes.app*)
            m=${m%/mod.json}
            echo "Ambient+: HMG-API has a lighting mod installed (${m##*/}). Remove it there, restart the head unit, then install this."
            exit 1
            ;;
    esac
done
exit 0
