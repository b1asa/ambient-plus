package ambientplus.app;

/**
 * Named shortcuts into the lamp's 64 colors. Each name points at the car's own nearest wheel color, compared by hue
 * first, then saturation, then brightness. A name is offered only when its match is close and no closer name has the
 * same color, so the row never claims a color the car's wheel doesn't have (Hyundai's wheel has no true white or yellow,
 * so those names are left out there). Plain Java: tested on the host by test/NamedColoursTest.java.
 */
final class NamedColours {
    static final String[] NAMES = {"White", "Red", "Orange", "Yellow", "Green", "Teal", "Cyan", "Blue", "Purple", "Pink"};
    private static final int[] TARGET = {0xffffff, 0xff0000, 0xff8000, 0xffe600, 0x00ff00, 0x00c8a0, 0x00ffff, 0x0000ff,
            0x9600ff, 0xff00aa};
    static final double MAX_DISTANCE = 0.2;

    private NamedColours() { }

    /** The wheel index for each of NAMES, or -1 where the wheel has nothing close enough. */
    static int[] match(int[] r, int[] g, int[] b) {
        int n = NAMES.length;
        int[] idx = new int[n];
        double[] best = new double[n];
        for (int k = 0; k < n; k++) {
            idx[k] = -1;
            best[k] = MAX_DISTANCE;
            for (int i = 0; i < r.length; i++) {
                double d = distance(TARGET[k] >> 16 & 255, TARGET[k] >> 8 & 255, TARGET[k] & 255, r[i], g[i], b[i]);
                if (d < best[k]) { best[k] = d; idx[k] = i; }
            }
        }
        boolean[] drop = new boolean[n];      // two names on one color: the closer keeps it (the earlier on a tie)
        for (int k = 0; k < n; k++)
            for (int j = 0; j < n; j++)
                if (j != k && idx[k] >= 0 && idx[k] == idx[j] && (best[j] < best[k] || (best[j] == best[k] && j < k))) drop[k] = true;
        for (int k = 0; k < n; k++) if (drop[k]) idx[k] = -1;
        return idx;
    }

    static double distance(int r1, int g1, int b1, int r2, int g2, int b2) {
        double[] a = hsv(r1, g1, b1), c = hsv(r2, g2, b2);
        double dh = Math.abs(a[0] - c[0]);
        dh = Math.min(dh, 1 - dh);
        return sq(dh * 4) + sq(a[1] - c[1]) + 0.3 * sq(a[2] - c[2]);
    }

    private static double sq(double v) { return v * v; }

    /** hue, saturation and value, each 0..1 */
    private static double[] hsv(int r, int g, int b) {
        double R = r / 255.0, G = g / 255.0, B = b / 255.0;
        double mx = Math.max(R, Math.max(G, B)), mn = Math.min(R, Math.min(G, B)), d = mx - mn, h = 0;
        if (d > 0) {
            if (mx == R) h = (G - B) / d / 6;
            else if (mx == G) h = ((B - R) / d + 2) / 6;
            else h = ((R - G) / d + 4) / 6;
            if (h < 0) h += 1;
        }
        return new double[] {h, mx > 0 ? d / mx : 0, mx};
    }
}
