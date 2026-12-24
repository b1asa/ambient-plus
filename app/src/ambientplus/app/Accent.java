package ambientplus.app;

/**
 * The highlight color (Settings > Highlight color): the car's own teal, one of a few others, or the light's color as it
 * changes. From one color it makes the four the app uses, each legible in the day and night themes: the accent (sliders,
 * the open place's icon), the fill of a selected button and the text on it, and the tint behind the open place. Words
 * that can be tapped take the accent too, darkened by day until they read well (Look.link). Contrast is
 * WCAG 2's: the accent reads at 4.5:1 or more on the night background and 3:1 on the day one; text on a selected button
 * at 4.5:1. The car's teal keeps the stock apps' exact values. Plain Java, so test/AccentTest.java runs it on the Mac.
 */
final class Accent {
    static final String CAR = "car", LIGHT = "light";
    /** the choices, in order: {key, name, rgb}; LIGHT's rgb is only its swatch's first color */
    static final String[][] CHOICES = {
            {CAR, "Teal", "17BEB0"}, {"3D8BFF", "Blue", "3D8BFF"}, {"9B6BFF", "Violet", "9B6BFF"},
            {"FF5FA2", "Pink", "FF5FA2"}, {"FF6B57", "Coral", "FF6B57"}, {"FFB238", "Amber", "FFB238"},
            {"4CD07D", "Green", "4CD07D"}, {LIGHT, "Match light", "FFFFFF"}};
    static final int NIGHT_BG = 0xFF161618, NIGHT_RAIL = 0xFF1C1E21, NIGHT_ON_TEXT = 0xFFE6ECEF;
    static final int DAY_BG = 0xFFF0F0F0, DAY_RAIL = 0xFFE4E8EA, WHITE = 0xFFFFFFFF, DARK_TEXT = 0xFF1F2326;

    /** {ACCENT, CARD_ON, ON_TEXT, NAV_ON} for a color (rgb, no alpha) or -1 (the car's teal) */
    static int[] derive(int rgb, boolean night) {
        if (rgb < 0) return night ? new int[] {0xFF17BEB0, 0xFF15757E, NIGHT_ON_TEXT, 0xFF1D4A4E}
                                  : new int[] {0xFF17BEB0, 0xFF17BEB0, WHITE, 0xFFC5ECE8};
        int c = 0xFF000000 | rgb;
        if (night) {
            int accent = readable(c, NIGHT_BG, 4.5, WHITE);
            int on = accent;
            for (int i = 0; i < 40 && contrast(NIGHT_ON_TEXT, on) < 4.5; i++) on = mix(on, 0xFF000000, 0.06);
            return new int[] {accent, on, NIGHT_ON_TEXT, mix(NIGHT_RAIL, accent, 0.28)};
        }
        int accent = readable(c, DAY_BG, 3.0, 0xFF000000);
        int onText = contrast(WHITE, accent) >= 3.0 ? WHITE : DARK_TEXT;
        return new int[] {accent, accent, onText, mix(WHITE, accent, 0.25)};
    }

    /** the color moved toward `toward` (white at night, black by day) until it reads at `min` on `bg` */
    static int readable(int c, int bg, double min, int toward) {
        int out = c;
        for (int i = 0; i < 60 && contrast(out, bg) < min; i++) out = mix(out, toward, 0.05);
        return out;
    }

    static int mix(int a, int b, double t) {
        int r = (int) Math.round(((a >> 16) & 255) + (((b >> 16) & 255) - ((a >> 16) & 255)) * t);
        int g = (int) Math.round(((a >> 8) & 255) + (((b >> 8) & 255) - ((a >> 8) & 255)) * t);
        int bl = (int) Math.round((a & 255) + ((b & 255) - (a & 255)) * t);
        return 0xFF000000 | r << 16 | g << 8 | bl;
    }

    static double contrast(int a, int b) {
        double la = luminance(a), lb = luminance(b);
        return (Math.max(la, lb) + 0.05) / (Math.min(la, lb) + 0.05);
    }

    static double luminance(int c) {
        return 0.2126 * lin((c >> 16) & 255) + 0.7152 * lin((c >> 8) & 255) + 0.0722 * lin(c & 255);
    }

    private static double lin(int v) {
        double s = v / 255.0;
        return s <= 0.04045 ? s / 12.92 : Math.pow((s + 0.055) / 1.055, 2.4);
    }

    /** a stored choice: CAR, LIGHT or six hex digits; anything else is CAR */
    static String clean(String v) {
        if (v == null) return CAR;
        if (v.equals(LIGHT)) return LIGHT;
        return v.matches("[0-9A-Fa-f]{6}") ? v.toUpperCase(java.util.Locale.ROOT) : CAR;
    }

    private Accent() { }
}
