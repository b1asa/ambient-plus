#!/system/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# NEMESIS runs this for an update too. Only when the package is removed for good does it run a copy with this name, and
# then there is no new version waiting either: Ambient+'s own folder (settings kept over updates, log, drive history) goes.
# AP_ROOT is empty on the car (the tests set it).
case "$0" in
    */postun-ambient.plus.sh) ;;
    *) exit 0 ;;
esac
for s in /data/local/tmp/nemesis/stage /data/nemesis/stage; do
    [ -d "$AP_ROOT$s/ambient.plus" ] && exit 0
done
[ -d "$AP_ROOT/data/ambient-plus" ] && rm -r "$AP_ROOT/data/ambient-plus"
exit 0
