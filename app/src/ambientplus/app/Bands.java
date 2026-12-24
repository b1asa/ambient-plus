// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import java.util.ArrayList;
import java.util.List;

/**
 * Frequencies' bands, as the `bands` setting holds them: "LO-HI:COLOUR[:BOOST]" tokens (COLOUR a wheel index or
 * #RRGGBB), separated by spaces. The editor keeps at most 8 (what fits on the page) and each at least 60 Hz wide.
 */
final class Bands {
    static final String DEFAULT = "30-150:22:1 150-500:28:2 500-2000:44:4 2000-6000:56:10 6000-16000:8:30";
    static final int MOST = 8, NARROWEST = 60;

    static final class Band {
        int lo, hi;
        String colour, boost;

        Band(int lo, int hi, String colour, String boost) {
            this.lo = lo;
            this.hi = hi;
            this.colour = colour;
            this.boost = boost;
        }
    }

    private Bands() { }

    static List<Band> parse(String s) {
        List<Band> out = new ArrayList<Band>();
        for (String t : (s == null ? DEFAULT : s).trim().split("[\\s,]+")) {
            String[] f = t.split(":");
            int dash = f[0].indexOf('-', 1);
            if (f.length < 2 || dash < 0 || f[1].isEmpty()) continue;
            try {
                int lo = Integer.parseInt(f[0].substring(0, dash)), hi = Integer.parseInt(f[0].substring(dash + 1));
                if (f.length > 2) Double.parseDouble(f[2]);
                out.add(new Band(lo, hi, f[1], f.length > 2 ? f[2] : null));
            } catch (NumberFormatException ignored) { }
        }
        return out;
    }

    static String join(List<Band> bands) {
        StringBuilder b = new StringBuilder();
        for (Band x : bands) {
            if (b.length() > 0) b.append(' ');
            b.append(x.lo).append('-').append(x.hi).append(':').append(x.colour);
            if (x.boost != null) b.append(':').append(x.boost);
        }
        return b.toString();
    }

    /** a name from the middle of the range; names shared by two or more bands get their place among them */
    static String[] titles(List<Band> bands) {
        String[] t = new String[bands.size()];
        for (int i = 0; i < t.length; i++) {
            double mid = Math.sqrt((double) bands.get(i).lo * bands.get(i).hi);
            t[i] = mid < 150 ? "Bass" : mid < 600 ? "Low mids" : mid < 2000 ? "Mids" : mid < 6000 ? "Highs" : "Air";
        }
        String[] out = t.clone();
        for (int i = 0; i < t.length; i++) {
            int same = 0, place = 0;
            for (int j = 0; j < t.length; j++) {
                if (!t[j].equals(t[i])) continue;
                same++;
                if (j <= i) place++;
            }
            if (same > 1) out[i] = t[i] + " " + place;
        }
        return out;
    }

    static String hz(int f) {
        if (f < 1000) return f + " Hz";
        if (f % 1000 == 0) return f / 1000 + " kHz";
        return f / 1000 + "." + f % 1000 / 100 + " kHz";
    }

    static String range(Band b) {
        return hz(b.lo) + "\u2013" + hz(b.hi);
    }

    static boolean canSplit(List<Band> bands, int sel) {
        return bands.size() < MOST && sel < bands.size() && bands.get(sel).hi - bands.get(sel).lo >= NARROWEST;
    }

    /** splits band sel at its geometric middle; the upper half gets a colour no other band uses. Returns it. */
    static int split(List<Band> bands, int sel) {
        Band b = bands.get(sel);
        int lo = Math.max(b.lo, 20);
        int mid = (int) (Math.round(Math.sqrt((double) lo * b.hi) / 10.0) * 10);
        mid = Math.max(lo + 30, Math.min(b.hi - 30, mid));
        bands.add(sel + 1, new Band(mid, b.hi, freeColour(bands, b.colour), b.boost));
        b.hi = mid;
        return sel + 1;
    }

    /** from c, steps of 8 round the wheel, past the white stretch (32-38) and colours in use; none free: c */
    private static String freeColour(List<Band> bands, String c) {
        int start = c.startsWith("#") ? 0 : Store.num(c, 0);
        for (int k = 1; k < 64; k++) {
            int i = (start + 8 * k) % 64;
            if (i >= 32 && i <= 38) continue;
            boolean used = false;
            for (Band x : bands) if (String.valueOf(i).equals(x.colour)) used = true;
            if (!used) return String.valueOf(i);
        }
        return c;
    }

    /** removes band sel; its neighbour takes its range. Returns the band to select. */
    static int remove(List<Band> bands, int sel) {
        Band gone = bands.remove(sel);
        if (sel > 0) {
            bands.get(sel - 1).hi = gone.hi;
            return sel - 1;
        }
        bands.get(0).lo = gone.lo;
        return 0;
    }

    /** sensitivity slider position 0-60 for a boost from x0.1 to x100 */
    static int boostPosition(String boost) {
        double v = 1;
        try { if (boost != null) v = Double.parseDouble(boost); } catch (NumberFormatException ignored) { }
        v = Math.max(0.1, Math.min(100, v));
        return (int) Math.round(20 * Math.log10(v / 0.1));
    }

    static String boostAt(int position) {
        double v = 0.1 * Math.pow(10, position / 20.0);
        if (v >= 10) return String.valueOf(Math.round(v));
        return String.format(java.util.Locale.ROOT, "%.1f", v);
    }
}
