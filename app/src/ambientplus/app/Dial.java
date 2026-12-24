// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import java.io.File;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;

/**
 * The three gauges (Speed, Power, Efficiency): one reading from the car between a low and a high value, each end with
 * a colour (Power has a third, at zero). Values are stored as whole numbers: mph or km/h, kW, and tenths of mi/kWh or
 * km/kWh. Colours are picked as the daemon picks them, so the page shows what the lamp will.
 */
final class Dial {
    final String mode, lowKey, highKey, unitKey, rangeTitle;
    final int lowDefault, highDefault, min, max, step, divisor;
    final String[] colourKeys, colourNames;
    final int[] colourDefaults;

    static final Dial SPEED = new Dial("speed", "speed_low", 0, "speed_high", 80, 0, 160, 5, 1, "speed_unit",
            "Speed range", new String[] {"speed_color_low", "speed_color_high"}, new int[] {44, 22},
            new String[] {"Low speed", "High speed"});
    static final Dial POWER = new Dial("power", "power_low", -50, "power_high", 150, -150, 350, 10, 1, null,
            "Power range", new String[] {"power_color_low", "power_color_zero", "power_color_high"},
            new int[] {0, 44, 22}, new String[] {"Regen", "Zero", "Full power"});
    static final Dial EFFICIENCY = new Dial("efficiency", "eff_low", 20, "eff_high", 45, 0, 100, 1, 10, "eff_unit",
            "Efficiency range", new String[] {"eff_color_low", "eff_color_high"}, new int[] {22, 44},
            new String[] {"Low efficiency", "High efficiency"});

    private Dial(String mode, String lowKey, int lowDefault, String highKey, int highDefault, int min, int max,
                 int step, int divisor, String unitKey, String rangeTitle, String[] colourKeys, int[] colourDefaults,
                 String[] colourNames) {
        this.mode = mode;
        this.lowKey = lowKey;
        this.lowDefault = lowDefault;
        this.highKey = highKey;
        this.highDefault = highDefault;
        this.min = min;
        this.max = max;
        this.step = step;
        this.divisor = divisor;
        this.unitKey = unitKey;
        this.rangeTitle = rangeTitle;
        this.colourKeys = colourKeys;
        this.colourDefaults = colourDefaults;
        this.colourNames = colourNames;
    }

    static Dial of(String mode) {
        if ("speed".equals(mode)) return SPEED;
        if ("power".equals(mode)) return POWER;
        if ("efficiency".equals(mode)) return EFFICIENCY;
        return null;
    }

    /** the car's units, as the daemon last read them: "km" for kilometres, anything else (or none yet) miles */
    static boolean carKm() {
        return "km".equals(Store.firstLine(new File(Store.PUBLIC, "units")));
    }

    String unit(boolean km) {
        if (this == POWER) return "kW";
        if (this == SPEED) return km ? "km/h" : "mph";
        return km ? "km/kWh" : "mi/kWh";
    }

    /** a stored value as shown: tenths as a decimal */
    String show(int stored) {
        if (divisor == 1) return String.valueOf(stored);
        return (stored < 0 ? "-" : "") + Math.abs(stored) / divisor + "." + Math.abs(stored) % divisor;
    }

    int low(Map<String, String> cfg) { return Store.num(cfg.get(lowKey), lowDefault); }

    int high(Map<String, String> cfg) { return Store.num(cfg.get(highKey), highDefault); }

    int[] colours(Map<String, String> cfg) {
        int[] c = new int[colourKeys.length];
        for (int i = 0; i < c.length; i++) c[i] = Math.max(0, Math.min(63, Store.num(cfg.get(colourKeys[i]), colourDefaults[i])));
        return c;
    }

    /** the wheel index at x (0 at the low value, 1 at the high one) */
    int colourAt(double x, int low, int high, int[] colours) {
        x = Math.max(0, Math.min(1, x));
        if (this != POWER) return walk(colours[0], colours[1], x);
        double v = low + (high - low) * x, zero = Math.max(low, Math.min(high, 0));
        if (v <= zero) return walk(colours[0], colours[1], zero == low ? 1 : (v - low) / (zero - low));
        return walk(colours[1], colours[2], high == zero ? 1 : (v - zero) / (high - zero));
    }

    /** the light's colours (rgb) from the low value to the high one, in n equal steps */
    int[] shades(int n, int low, int high, int[] colours) {
        int[] out = new int[n];
        for (int i = 0; i < n; i++) out[i] = Wheel.rgb(colourAt(i / (double) (n - 1), low, high, colours));
        return out;
    }

    /**
     * The short way round the wheel from a to b (a difference of exactly 32 goes up), keeping b and every colour on
     * the way that isn't pale, and the one at x along that path.
     */
    static int walk(int a, int b, double x) {
        int d = ((b - a) % 64 + 64) % 64;
        if (d > 32) d -= 64;
        int dir = d >= 0 ? 1 : -1;
        List<Integer> path = new ArrayList<Integer>();
        path.add(a);
        for (int k = 1; k <= Math.abs(d); k++) {
            int i = ((a + dir * k) % 64 + 64) % 64;
            if (i == b || !Wheel.pale(i)) path.add(i);
        }
        return path.get((int) Math.round(x * (path.size() - 1)));
    }
}
