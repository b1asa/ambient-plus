#!/system/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# The service has been stopped; the app is about to be removed, for good or for an update. The owner's light comes back if
# the service had no time for it, and the app's settings are kept for an update. Never in the way: always 0.
D=${0%/scripts/*}
"$D/ambientd" --give-back
"$D/ambientd" --keep
exit 0
