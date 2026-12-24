#!/system/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# NEMESIS Manager's Launch for Ambient+: opens the app, installing it first if it isn't on the unit. It uses no hooks,
# so it works on firmware that HMG-API has no hook map for. ROOT is empty on the car (the tests set it).
MOD=${ROOT}/data/hmgapi/mods/ambient-plus
APK=$MOD/app/AmbientPlus.apk
APP=lightvibes.app
if [ "$(getprop sys.boot_completed)" != "1" ]; then
    echo "Ambient+: Android hasn't finished starting. Try again in a minute."
    exit 1
fi
case "$(pm path $APP 2>/dev/null)" in
    package:*) ;;
    *)
        if [ ! -f "$APK" ]; then
            echo "Ambient+: the app isn't on this head unit. Install the Ambient+ mod again."
            exit 1
        fi
        # while sys.boot_completed is 1, this unit's pm install takes only the maker's own signatures
        setprop sys.boot_completed 0
        OUT=$(pm install -r "$APK" 2>&1)
        setprop sys.boot_completed 1
        case "$OUT" in
            *Success*) echo "Ambient+: the app is installed." ;;
            *) echo "Ambient+: the app didn't install:" $OUT; exit 1 ;;
        esac
        ;;
esac
OUT=$(am start -n $APP/ambientplus.app.LightsActivity 2>&1)
# am start can exit 0 and still print an error (no such activity)
case "$?:$OUT" in
    0:*Error*|[1-9]*) echo "Ambient+: the app couldn't be opened."; exit 1 ;;
esac
