// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.testplayer;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;

/** Android wants a player to have one; these buttons do nothing. */
public final class Buttons extends BroadcastReceiver {
    @Override
    public void onReceive(Context c, Intent i) { }
}
