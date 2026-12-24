// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.testplayer;

import android.content.Intent;
import android.os.Bundle;

import java.io.File;
import java.io.FileInputStream;
import java.lang.reflect.Method;

/**
 * Says what the car's CarPlay and Android Auto apps announce, as root, for the emulator test:
 *   app_process / ambientplus.testplayer.Announce carplay|androidauto cover FILE | none | time [TIMES]
 */
public final class Announce {
    public static void main(String[] a) throws Exception {
        if (a[1].equals("time")) {      // every second, as while a song plays
            for (int n = a.length > 2 ? Integer.parseInt(a[2]) : 1; n > 0; n--) {
                broadcast(news(a[0], a[1], null));
                if (n > 1) Thread.sleep(1000);
            }
        } else broadcast(news(a[0], a[1], a.length > 2 ? a[2] : null));
        System.exit(0);
    }

    static Intent news(String link, String what, String file) throws Exception {
        boolean carplay = link.equals("carplay");
        Intent i = new Intent(carplay ? "com.hkmc.dipoaudio.widgetupdate" : "com.hkmc.gpmaudio.widgetupdate");
        i.putExtra("update_key", what.equals("time") ? 8 : 5);
        if (carplay) i.putExtra("valid_media", true);
        if (what.equals("time")) return i;
        if (what.equals("cover")) i.putExtra("artwork_raw_image", bytes(file));
        else if (carplay) i.putExtra("artwork_raw_image", new byte[16]);
        else i.putExtra("artwork_raw_image", (String) null);
        return i;
    }

    private static byte[] bytes(String file) throws Exception {
        byte[] b = new byte[(int) new File(file).length()];
        FileInputStream in = new FileInputStream(file);
        for (int n = 0, k; n < b.length && (k = in.read(b, n, b.length - n)) > 0; ) n += k;
        in.close();
        return b;
    }

    /** the activity manager's own call, as a program that isn't an app makes it; each Android has its own list of arguments */
    private static void broadcast(Intent i) throws Exception {
        Object am = Class.forName("android.app.ActivityManagerNative").getMethod("getDefault").invoke(null);
        for (Method m : Class.forName("android.app.IActivityManager").getMethods()) {
            if (!m.getName().equals("broadcastIntent")) continue;
            Class<?>[] t = m.getParameterTypes();
            Object[] v = new Object[t.length];
            for (int k = 0; k < t.length; k++) {
                if (t[k] == Intent.class) v[k] = i;
                else if (t[k] == boolean.class) v[k] = false;
                else if (t[k] == int.class) v[k] = 0;
            }
            for (int k = 0; k < t.length; k++) if (t[k] == String[].class || t[k] == Bundle.class) v[k] = null;
            // the permission's number (app op): none
            for (int k = 1; k < t.length; k++) if (t[k] == int.class && (t[k - 1] == String.class || t[k - 1] == String[].class)) v[k] = t[k - 1] == String[].class ? -1 : v[k];
            m.invoke(am, v);
            return;
        }
    }
}
