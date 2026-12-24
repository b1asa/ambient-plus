// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import android.os.Build;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileReader;
import java.io.IOException;
import java.util.Locale;

/**
 * The car's 64-colour wheel: the factory colours the lamp reliably takes, Kia's or Hyundai's (WheelTables, generated
 * from the daemon's src/wheels.h). Which make: the `palette` setting if it names one, else the first of the build's
 * names, build.prop's product lines and HMG-API's settings that says Hyundai or Kia, else Kia. The daemon decides the
 * same way, so both show the same colours.
 */
final class Wheel {
    private static final String[] HYUNDAI_HINTS = {"neev", "ceev", "ioniq", "ecohmc", "hyundai"};
    private static final String[] KIA_HINTS = {"cvev", "sg2ev", "dl3", "ev6", "ecokia", "kia"};
    private static final String[] PROP_KEYS = {"ro.build.product=", "ro.product.device=", "ro.product.name=",
            "ro.product.model=", "ro.build.fingerprint=", "ro.mobis.onebindir="};

    static int[] red = WheelTables.KIA_R, green = WheelTables.KIA_G, blue = WheelTables.KIA_B;
    private static int[] xmas = WheelTables.KIA_XMAS;

    private Wheel() { }

    static void choose(File settings) {
        boolean h = hyundai(Store.firstLine(new File(settings, "palette")));
        red = h ? WheelTables.HYUNDAI_R : WheelTables.KIA_R;
        green = h ? WheelTables.HYUNDAI_G : WheelTables.KIA_G;
        blue = h ? WheelTables.HYUNDAI_B : WheelTables.KIA_B;
        xmas = h ? WheelTables.HYUNDAI_XMAS : WheelTables.KIA_XMAS;
    }

    private static boolean hyundai(String palette) {
        if ("hyundai".equals(palette)) return true;
        if ("kia".equals(palette)) return false;
        String[] texts = {Build.PRODUCT, Build.DEVICE, Build.MODEL, Build.FINGERPRINT};
        for (String t : texts) {
            int m = make(t);
            if (m != 0) return m > 0;
        }
        try {
            BufferedReader r = new BufferedReader(new FileReader("/system/build.prop"));
            try {
                for (String line; (line = r.readLine()) != null; ) {
                    for (String k : PROP_KEYS) {
                        if (!line.startsWith(k)) continue;
                        int m = make(line);
                        if (m != 0) return m > 0;
                    }
                }
            } finally {
                r.close();
            }
        } catch (IOException ignored) { }
        return make(whole(new File("/data/hmgapi/settings/hmgapi.json"))) > 0;
    }

    /** 1 Hyundai, -1 Kia, 0 neither */
    private static int make(String text) {
        if (text == null) return 0;
        String t = text.toLowerCase(Locale.ROOT);
        for (String h : HYUNDAI_HINTS) if (t.contains(h)) return 1;
        for (String k : KIA_HINTS) if (t.contains(k)) return -1;
        return 0;
    }

    private static String whole(File f) {
        try {
            BufferedReader r = new BufferedReader(new FileReader(f));
            try {
                StringBuilder b = new StringBuilder();
                for (String line; (line = r.readLine()) != null; ) b.append(line).append('\n');
                return b.toString();
            } finally {
                r.close();
            }
        } catch (IOException e) {
            return null;
        }
    }

    /** wheel colour i as opaque ARGB; an index outside 0-63 shows as 0 */
    static int rgb(int i) {
        if (i < 0 || i > 63) i = 0;
        return 0xFF000000 | red[i] << 16 | green[i] << 8 | blue[i];
    }

    /** Christmas's colours as this car's wheel has them: 0 red, 1 green, 2 gold, 3 snow white */
    static int christmas(int k) { return rgb(xmas[k & 3]); }

    /** the Kia wheel's colour i, whatever the car (the drive-mode strip) */
    static int kia(int i) {
        return 0xFF000000 | WheelTables.KIA_R[i] << 16 | WheelTables.KIA_G[i] << 8 | WheelTables.KIA_B[i];
    }

    /** a band colour: a wheel index or #RRGGBB (grey when the hex is bad) */
    static int band(String c) {
        if (c != null && c.startsWith("#")) {
            try {
                if (c.length() == 7) return 0xFF000000 | Integer.parseInt(c.substring(1), 16);
            } catch (NumberFormatException ignored) { }
            return 0xFF808080;
        }
        return rgb(Store.num(c, 0));
    }

    /** pale: its smallest channel is over 150 (near white) */
    static boolean pale(int i) {
        int c = rgb(i);
        return Math.min(c >> 16 & 255, Math.min(c >> 8 & 255, c & 255)) > 150;
    }

    static boolean paleColour(int c) {
        return Math.min(c >> 16 & 255, Math.min(c >> 8 & 255, c & 255)) > 150;
    }

    /** black or white text on a colour, by perceived brightness */
    static int inkOn(int c) {
        double y = 0.299 * (c >> 16 & 255) + 0.587 * (c >> 8 & 255) + 0.114 * (c & 255);
        return y > 150 ? 0xFF000000 : 0xFFFFFFFF;
    }
}
