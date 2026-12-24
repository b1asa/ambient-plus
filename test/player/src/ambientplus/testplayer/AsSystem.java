// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.testplayer;

import android.os.Handler;
import android.os.Looper;

/**
 * Runs the helper on an Android newer than the car's. From Android 5 a listener has to come from an installed package,
 * and root has none; Android 4.4.2 (the car) asks only for a permission, which root has. So here the helper registers
 * as Android's own "system" user, and is root again before it hands over any cover. Only for the emulator test.
 */
public final class AsSystem {
    private static final int SYSTEM = 1000;

    public static void main(final String[] args) throws Exception {
        as(SYSTEM);
        Thread t = new Thread() {
            @Override
            public void run() {
                try {
                    while (Looper.getMainLooper() == null) Thread.sleep(10);
                } catch (InterruptedException e) {
                    return;
                }
                // runs once the helper has registered and its loop goes round, on the thread whose user Android looks at
                new Handler(Looper.getMainLooper()).post(new Runnable() {
                    @Override
                    public void run() {
                        try { as(0); } catch (Exception e) { System.out.println("test: not root again: " + e); }
                    }
                });
            }
        };
        t.setDaemon(true);
        t.start();
        Class.forName("ambientplus.app.PlayerArt").getMethod("main", String[].class).invoke(null, (Object) args);
    }

    private static void as(int uid) throws Exception {
        Class.forName("android.system.Os").getMethod("seteuid", int.class).invoke(null, uid);
    }
}
