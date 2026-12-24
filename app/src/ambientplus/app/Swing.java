package ambientplus.app;

/**
 * Brightness changes in Auto and Night Drive: four steps, stored as the low level (brightness_min) below Brightness
 * (brightness_max), as the Variation slider stored them. A low level saved before (that slider, a preset) is read as the
 * nearest step. The same rule as ambientd's auto_swing_of and auto_swing_low, which also make Large swing deeper.
 * Plain Java, so test/SwingTest.java runs it on the Mac.
 */
final class Swing {
    static final String[] NAMES = {"Steady", "Small", "Medium", "Large"};
    /** the share of the range below Brightness each step may dim to */
    static final double[] SHARE = {0, 0.4, 0.7, 1.0};

    /** the step nearest a stored low and high level */
    static int of(int max, int min) {
        double v = max > 1 ? (double) (max - min) / (max - 1) : 0;
        return v < 0.2 ? 0 : v < 0.55 ? 1 : v < 0.85 ? 2 : 3;
    }

    /** the low level a step gives under a Brightness */
    static int low(int max, int step) {
        int lo = max - (int) Math.round(SHARE[Math.max(0, Math.min(3, step))] * (max - 1));
        return Math.max(1, Math.min(max, lo));
    }

    private Swing() { }
}
