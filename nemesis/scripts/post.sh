#!/system/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# After the app is installed, before the service starts: an update's kept settings go back (preun.sh kept them).
D=${0%/scripts/*}
"$D/ambientd" --put-back
exit 0
