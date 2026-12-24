#!/system/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# The Ambient+ service on NEMESIS, which starts this early while the head unit starts. Nothing is touched until Android is
# up. The output goes nowhere: Ambient+ keeps a log of its own, of limited size, and NEMESIS before 1.17.4 never trims one.
D=${0%/svc/*}
while [ "$(getprop sys.boot_completed)" != "1" ]; do sleep 2; done
umask 022
# settings from the app's folder; until the app has made it, the shipped defaults
exec "$D/ambientd" /data/data/lightvibes.app/files/settings "$D/defaults" < /dev/null > /dev/null 2>&1
