// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import java.util.Locale;

/**
 * The last reading of each gauge, from the meter stream's lines: "speed 42", "power -12.5", "pedal 23", "eff 3.8", or
 * "<gauge> wait" while Efficiency counts the trip's first stretch. Each gauge keeps its own reading, so the Now panel
 * under Power shows the power, never the last speed. While the colours follow the speed limit, a speed line ends in the
 * number on the car's sign, 0 for none. Plain Java: AppLogicTest runs it.
 */
final class GaugeReadings {
    private final String[] shown = new String[4];      // Speed, Power, Pedal, Efficiency

    private static int slot(Dial d) {
        return d == Dial.SPEED ? 0 : d == Dial.POWER ? 1 : d == Dial.PEDAL ? 2 : 3;
    }

    /** the gauge a meter line reports; null when the line isn't a gauge reading */
    static Dial dialOf(String line) {
        String[] p = line.split(" ");
        if (p.length < 2) return null;
        return p[0].equals("speed") ? Dial.SPEED : p[0].equals("power") ? Dial.POWER
                : p[0].equals("pedal") ? Dial.PEDAL : p[0].equals("eff") ? Dial.EFFICIENCY : null;
    }

    /** true for "<gauge> wait": Efficiency has no reading yet */
    static boolean waiting(String line) {
        String[] p = line.split(" ");
        return p.length >= 2 && p[1].equals("wait");
    }

    /** keeps the line's reading; returns what the Now line shows for it ("42 mph", "-13 kW (regen)"), or null for a
     *  wait, a line that isn't a gauge's, or a value that isn't a number */
    String take(String line, boolean km) {
        Dial d = dialOf(line);
        if (d == null || waiting(line)) return null;
        double v;
        try { v = Double.parseDouble(line.split(" ")[1]); } catch (NumberFormatException e) { return null; }
        String s = d.with(d == Dial.EFFICIENCY ? String.format(Locale.US, "%.1f", v) : String.valueOf(Math.round(v)), km);
        shown[slot(d)] = s;
        return d == Dial.POWER && v < -0.5 ? s + " (regen)" : s;
    }

    /** what the Now line adds to the speed: the limit in use, or that the car shows none; nothing on any other line */
    static String limit(String line) {
        String[] p = line.split(" ");
        if (p.length < 4 || dialOf(line) != Dial.SPEED) return "";
        return p[3].equals("0") ? ", no speed limit shown" : ", limit " + p[3];
    }

    /** the gauge's last reading, as shown; null before its first */
    String of(Dial d) {
        return shown[slot(d)];
    }
}
