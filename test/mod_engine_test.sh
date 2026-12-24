#!/bin/sh
# The built mod (build/mod) through HMG-API's own engine, off the car, on a fake EV6 (US, 260507) with HMG-API's
# hook map for it: the plan accepts it and loads its hooks (observe only, on the four points it declares), apply
# publishes it, a settings change applies, and removing it leaves the fake head unit's /system as it was.
# Needs the HMG-API mod SDK (HMGAPI_SDK, unpacked; HMG-API's ./build.sh sdk) and HMG-API's maps (HMGAPI_DIR).
#   HMGAPI_SDK=<sdk> HMGAPI_DIR=<HMG-API checkout> test/mod_engine_test.sh
set -e
B=$(cd "${1:-build/mod}" && pwd)
HMGAPI_DIR=$(cd "${HMGAPI_DIR:?set HMGAPI_DIR to an HMG-API checkout}" && pwd)
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
R=$T/root
. "${HMGAPI_SDK:?set HMGAPI_SDK to the unpacked HMG-API mod SDK}/test/lib.sh"
export HMGAPI_PRODUCT=CVEV.USA.0000.V015.012.260507 HMGAPI_TEST_ANY_CAR=0   # this car, with its map
mkdir -p $R/system/app $R/data/hmgapi/settings $R/data/hmgapi/maps
printf 'ro.build.product=%s\nro.board.platform=tcc803x\nro.build.version.release=4.4.2\n' "$HMGAPI_PRODUCT" > $R/props.txt
printf 'ro.build.product=%s\n' "$HMGAPI_PRODUCT" > $R/system/build.prop
echo "stock" > $R/system/app/Stock.apk
# as HMG-API's installer puts them: every build's full maps, expanded from the repo's base map and differences
(cd "$HMGAPI_DIR" && python3 tools/maplib.py expand "$R/data/hmgapi/maps") >/dev/null
# the EV6 map's points as they are; its stock files (the car's own, not here) as stand-ins, their md5s in its car.json
# (as HMG-API's own tests do: tools/cars-test.sh)
python3 - "$R" <<'PY'
import hashlib, json, os, sys
root = sys.argv[1]
p = os.path.join(root, "data/hmgapi/maps/kia/ev6/usa/260507/car.json")
car = json.load(open(p))
for f in car["files"]:
    path = os.path.join(root, f.lstrip("/"))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    data = ("stand-in for " + f + "\n").encode()
    open(path, "wb").write(data)
    car["files"][f] = hashlib.md5(data).hexdigest()
json.dump(car, open(p, "w"))
PY
cp "$HMGAPI_SDK/points.txt" $R/data/hmgapi/maps/points.txt
mkdir -p $T/ambient-plus && cp -r "$B/." $T/ambient-plus/
install_mod $T/ambient-plus
BEFORE=$(tree)

eng plan; check "plan" 0 $rc
[ $rc = 0 ] || echo "$out"
check "the car's hook map is used" "" "$(echo "$out" | grep 'hooks are off')"
check "its hooks load (none refused)" "" "$(echo "$out" | grep "won't load")"
# beside the wireless CarPlay mod (its mod.json: WIRELESS_MOD_JSON), which replaces DiPO's iAP2 notifications and
# observes a session's end: both load, Ambient+ observing
if [ -f "${WIRELESS_MOD_JSON:-}" ]; then
    mkdir -p $R/data/hmgapi/mods/wireless-carplay-aa && cp "$WIRELESS_MOD_JSON" $R/data/hmgapi/mods/wireless-carplay-aa/mod.json
    eng plan
    check "with the wireless mod: no hooks refused" "" "$(echo "$out" | grep "won't load")"
    has "with the wireless mod: notify shared, Ambient+ observing" "dipo.iap2_listener.notify: ambient-plus (observe), wireless-carplay-aa (replace) share it" "$out"
    has "with the wireless mod: a session's end shared" "dipo.iap2_listener.disconnected: ambient-plus (observe)," "$out"
    for p in gpm.receiver.destroy dipo.iap2_listener.disconnected; do
        check "with the wireless mod: $p only observed by Ambient+" "" "$(echo "$out" | grep "$p" | grep -v 'ambient-plus (observe)')"
    done
    echo "$out" | grep "^hooks"
    rm -rf $R/data/hmgapi/mods/wireless-carplay-aa
else
    echo "(no WIRELESS_MOD_JSON: not checked beside the wireless CarPlay mod)"
fi
eng apply; check "apply" 0 $rc
[ $rc = 0 ] || echo "$out"
has "published as on" '"ambient-plus"' "$(cat $R/data/hmgapi/public/state.json)"
printf '{"carplay_art": false}\n' > $R/data/hmgapi/settings/ambient-plus.json
eng apply; check "album art from CarPlay turned off: applies" 0 $rc
has "... and the apps see it" '"carplay_art":false' "$(tr -d ' ' < $R/data/hmgapi/public/state.json)"
printf '{"carplay_art": true, "androidauto_art": false, "players_art": true}\n' > $R/data/hmgapi/settings/ambient-plus.json
eng apply; check "album art from Android Auto turned off, from other players on: applies" 0 $rc
has "... and the apps see it" '"androidauto_art":false' "$(tr -d ' ' < $R/data/hmgapi/public/state.json)"
check "/system untouched" "$BEFORE" "$(tree)"
eng remove ambient-plus; check "remove" 0 $rc
eng apply; check "... and apply after it" 0 $rc
check "gone from the mods folder" "" "$(ls $R/data/hmgapi/mods)"
check "/system as it was" "$BEFORE" "$(tree)"
exit $fail
