#!/system/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# The Ambient+ service. HMG-API runs it as root once Android has started, and again if it stops.
ID=${HMGAPI_MOD:-ambient-plus}
MOD=/data/hmgapi/mods/$ID
LAUNCH=/data/nemesis/apps/hmgapi.$ID/bin
# NEMESIS Manager's Launch button: an HMG-API update writes its own opener there; put ours back
if [ -f "$MOD/open.sh" ] && [ -d "$LAUNCH" ]; then
    cat "$MOD/open.sh" > "$LAUNCH/open.sh" 2>/dev/null
    chmod 755 "$LAUNCH/open.sh" 2>/dev/null
fi
chmod 755 "$MOD/ambientd"
# settings from the app's folder; until the app has made it, the shipped defaults
exec "$MOD/ambientd" /data/data/lightvibes.app/files/settings "$MOD/defaults"
