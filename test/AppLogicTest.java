// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import java.util.List;

/** Off-car test of the app's plain logic: the band editor (Bands), the gauges' colour walk (Dial.walk), preset
 *  names made safe as file names (Store.clean), what a preset may set (Store.presetValues), the Now panel's gauge
 *  readings (GaugeReadings) and when Christmas is offered (Season). ./build.sh test runs it. */
public class AppLogicTest {
    static int fails, checks;

    static void check(boolean ok, String what) {
        checks++;
        if (!ok) { fails++; System.out.println("FAIL: " + what); }
    }

    public static void main(String[] a) {
        // Bands: the default parses and joins back unchanged; bad tokens are skipped
        List<Bands.Band> b = Bands.parse(null);
        check(b.size() == 5 && Bands.join(b).equals(Bands.DEFAULT), "default bands round trip: " + Bands.join(b));
        check(Bands.parse("30-150:22 x 150-oops:3 200-400:#ff8800:2.5 500-900:").size() == 2, "bad tokens skipped");
        check(Bands.join(Bands.parse("30-150:22,150-500:#ff0000:3")).equals("30-150:22 150-500:#ff0000:3"),
                "commas read as separators");
        String[] t = Bands.titles(Bands.parse("30-100:1 100-140:2 500-2000:3"));
        check(t[0].equals("Bass 1") && t[1].equals("Bass 2") && t[2].equals("Mids"), "titles: " + String.join(",", t));
        check(Bands.hz(440).equals("440 Hz") && Bands.hz(2000).equals("2 kHz") && Bands.hz(2500).equals("2.5 kHz"),
                "Hz labels");
        // split: at the geometric middle (rounded to 10 Hz), the new upper band in a colour no other band uses
        b = Bands.parse("100-1000:20:2");
        int sel = Bands.split(b, 0);
        check(sel == 1 && b.get(0).hi == 320 && b.get(1).lo == 320 && b.get(1).hi == 1000, "split at 320 Hz: "
                + Bands.join(b));
        check(!b.get(1).colour.equals("20") && "2".equals(b.get(1).boost), "split: new colour, same boost: "
                + Bands.join(b));
        check(!Bands.canSplit(Bands.parse("100-150:1"), 0), "a band under 60 Hz wide can't be split");
        List<Bands.Band> eight = Bands.parse("1-100:1 100-200:2 200-300:3 300-400:4 400-500:5 500-600:6 600-700:7 700-800:9");
        check(!Bands.canSplit(eight, 0), "at most 8 bands");
        // remove: the neighbour below takes the range; the first band's range goes to the next
        b = Bands.parse("30-150:1 150-500:2 500-2000:3");
        check(Bands.remove(b, 1) == 0 && b.get(0).hi == 500, "remove the middle band: " + Bands.join(b));
        check(Bands.remove(b, 0) == 0 && b.get(0).lo == 30 && b.get(0).hi == 2000, "remove the first band: "
                + Bands.join(b));
        // the sensitivity slider: 0-60 for x0.1 to x100, and back
        check(Bands.boostPosition("0.1") == 0 && Bands.boostPosition("1") == 20 && Bands.boostPosition("100") == 60
                && Bands.boostPosition(null) == 20 && Bands.boostPosition("junk") == 20, "boost positions");
        check(Bands.boostAt(20).equals("1.0") && Bands.boostAt(40).equals("10") && Bands.boostAt(60).equals("100"),
                "boost values: " + Bands.boostAt(20) + " " + Bands.boostAt(40) + " " + Bands.boostAt(60));

        // Dial.walk: the short way round, ends kept, never a pale colour on the way, never moving back
        check(Dial.walk(44, 22, 0) == 44 && Dial.walk(44, 22, 1) == 22, "walk 44 to 22: ends");
        int prev = 44;
        for (int i = 0; i <= 100; i++) {
            int c = Dial.walk(44, 22, i / 100.0);
            check(c <= prev && c >= 22 && c <= 44, "walk 44 to 22 at " + i + "%: " + c);
            check(!Wheel.pale(c) || c == 44 || c == 22, "walk 44 to 22 at " + i + "%: pale " + c);
            prev = c;
        }
        for (int i = 0; i <= 100; i++) {   // 60 to 4: over the top of the wheel
            int c = Dial.walk(60, 4, i / 100.0);
            check(c >= 60 || c <= 4, "walk 60 to 4 the short way at " + i + "%: " + c);
        }
        check(Dial.walk(0, 32, 0.5) > 0 && Dial.walk(0, 32, 0.5) < 32, "a difference of exactly 32 goes up");

        // Store.clean: no slashes, control characters, leading dots or trailing stars; at most 40 characters
        check(Store.clean("../My/pre\\set*").equals("Mypreset"), "clean: " + Store.clean("../My/pre\\set*"));
        check(Store.clean(" .hidden ").equals("hidden") && Store.clean("a\nb\u007f").equals("ab"), "clean: dots, controls");
        check(Store.clean(new String(new char[50]).replace((char) 0, (char) 120)).length() == 40, "clean: at most 40 characters");
        check(Store.clean("Night *  *").equals("Night"), "clean: trailing stars");

        // Store.presetValues: a preset never carries the on/off switch, debug, the wheel or the car's own settings
        java.util.Map<String, String> pv = Store.presetValues("# a comment=1\nenabled=0\ndebug=1\npalette=pastel\n"
                + "auto_lead_ms=90\nauto_intensity=2\nauto_drive_calm=0\nlamp_test=on\n  mode=beat \nno equals sign\n"
                + "=5\nbrightness_max=7\n");
        check(pv.size() == 2 && "beat".equals(pv.get("mode")) && "7".equals(pv.get("brightness_max")),
                "presetValues keeps only preset keys: " + pv);

        // GaugeReadings: each gauge keeps its own reading (the old Now panel showed the last speed under Power)
        GaugeReadings g = new GaugeReadings();
        check(g.of(Dial.SPEED) == null && g.of(Dial.POWER) == null && g.of(Dial.EFFICIENCY) == null, "readings start empty");
        check("42 mph".equals(g.take("speed 42.4", false)), "speed reading: " + g.of(Dial.SPEED));
        check(g.of(Dial.POWER) == null && g.of(Dial.EFFICIENCY) == null, "a speed reading shown under Power or Efficiency");
        check("-13 kW (regen)".equals(g.take("power -12.6", false)) && "-13 kW".equals(g.of(Dial.POWER)),
                "regen reading: " + g.of(Dial.POWER));
        check("0 kW".equals(g.take("power -0.4", false)), "near zero is not regen");
        check("3.8 km/kWh".equals(g.take("eff 3.84", true)) && "42 mph".equals(g.of(Dial.SPEED)),
                "efficiency reading: " + g.of(Dial.EFFICIENCY));
        check(g.take("eff wait", true) == null && GaugeReadings.waiting("eff wait") && "3.8 km/kWh".equals(g.of(Dial.EFFICIENCY)),
                "a wait keeps the last efficiency reading");
        check(g.take("power x", false) == null && "0 kW".equals(g.of(Dial.POWER)), "a bad value is ignored");
        check(GaugeReadings.dialOf("beat 1") == null && GaugeReadings.dialOf("speed") == null
                && GaugeReadings.dialOf("eff 1") == Dial.EFFICIENCY, "dialOf");

        // Season: Christmas shows from 1 December to 6 January, once unpacked by hand, and whenever it's in use
        int[][] days = {{11, 1, 1}, {11, 25, 1}, {11, 31, 1}, {0, 1, 1}, {0, 6, 1}, {0, 7, 0}, {10, 30, 0}, {5, 25, 0}};   // month - 1, day, open
        for (int[] d : days) {
            java.util.Calendar c = new java.util.GregorianCalendar(2026, d[0], d[1], 23, 59);
            check(Season.open(c) == (d[2] == 1), "season on " + d[1] + "." + (d[0] + 1) + ".: " + Season.open(c));
            check(Season.offered(c, true, "auto") && Season.offered(c, false, "christmas"), "offered once unpacked, or in use");
            check(Season.offered(c, false, "auto") == (d[2] == 1), "offered on " + d[1] + "." + (d[0] + 1) + ".");
        }
        int all = Modes.TABLE[Modes.MUSIC].length;
        check(Modes.listed(Modes.MUSIC, true).length == all && Modes.listed(Modes.MUSIC, false).length == all - 1, "listed: Music");
        for (String[] m : Modes.listed(Modes.MUSIC, false)) check(!m[0].equals(Season.MODE), "listed out of season: " + m[0]);
        check(Modes.listed(Modes.EFFECTS, false) == Modes.TABLE[Modes.EFFECTS], "listed: the other places as they are");
        check(Modes.placeOf(Season.MODE) == Modes.MUSIC && Modes.presetName("b:christmas").equals("Christmas"), "Christmas's place and preset");
        Season s = new Season();
        boolean early = false;
        for (int i = 0; i < 4; i++) early |= s.tap(1000 + i * 300);
        check(!early && s.tap(2200), "the fifth quick tap");
        check(!s.tap(2300) && !s.tap(2400) && !s.tap(2500) && !s.tap(2600) && s.tap(2700), "then five more");
        for (int i = 0; i < 12; i++) check(!s.tap(10000 + i * 900), "slow taps don't count: " + i);

        System.out.println(fails == 0 ? "AppLogicTest: " + checks + " checks passed" : "AppLogicTest: " + fails + " of "
                + checks + " checks FAILED");
        if (fails > 0) System.exit(1);
    }
}
