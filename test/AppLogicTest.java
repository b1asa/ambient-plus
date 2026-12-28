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
        check(g.of(Dial.SPEED) == null && g.of(Dial.POWER) == null && g.of(Dial.PEDAL) == null && g.of(Dial.EFFICIENCY) == null, "readings start empty");
        check("42 mph".equals(g.take("speed 42.4", false)), "speed reading: " + g.of(Dial.SPEED));
        check(g.of(Dial.POWER) == null && g.of(Dial.EFFICIENCY) == null, "a speed reading shown under Power or Efficiency");
        check("-13 kW (regen)".equals(g.take("power -12.6", false)) && "-13 kW".equals(g.of(Dial.POWER)),
                "regen reading: " + g.of(Dial.POWER));
        check("0 kW".equals(g.take("power -0.4", false)), "near zero is not regen");
        check("3.8 km/kWh".equals(g.take("eff 3.84", true)) && "42 mph".equals(g.of(Dial.SPEED)),
                "efficiency reading: " + g.of(Dial.EFFICIENCY));
        check("23%".equals(g.take("pedal 23.4 40", true)) && "23%".equals(g.of(Dial.PEDAL)) && "3.8 km/kWh".equals(g.of(Dial.EFFICIENCY)),
                "pedal reading: " + g.of(Dial.PEDAL));
        check(Dial.of("pedal") == Dial.PEDAL && Modes.placeOf("pedal") == Modes.DRIVING && "Pedal".equals(Modes.presetName("b:pedal")), "Pedal's place and preset");
        check("0.39".equals(CarReadings.pedalText(0.392f)) && "255.0".equals(CarReadings.pedalText(255f)) && "-".equals(CarReadings.pedalText(-1f))
                && "-".equals(CarReadings.pedalText(null)) && "-".equals(CarReadings.pedalText(Float.NaN)), "the pedal as the helper gives it");
        // the speed limit: on the Now line, on the range, and the number out of the car's frame
        check("42 mph".equals(g.take("speed 42.00 30 45", false)) && ", limit 45".equals(GaugeReadings.limit("speed 42.00 30 45"))
                && ", no speed limit shown".equals(GaugeReadings.limit("speed 42.00 30 0")), "the limit on the Now line");
        check("".equals(GaugeReadings.limit("speed 42.00 30")) && "".equals(GaugeReadings.limit("power 5 30 45")) && "".equals(GaugeReadings.limit("eff wait")),
                "no limit on other lines");
        java.util.Map<String, String> over = new java.util.HashMap<String, String>();
        check(Dial.SPEED.over(over, false) == -1, "off unless chosen");
        over.put("speed_limit", "0");
        check(Dial.SPEED.over(over, false) == 0 && Dial.SPEED.over(over, true) == 0, "at the limit");
        over.put("speed_limit", "5");
        check(Dial.SPEED.over(over, false) == 5 && Dial.SPEED.over(over, true) == 10 && Dial.POWER.over(over, false) == -1, "5 mph is 10 km/h, and only Speed's");
        byte[] sign = new byte[24];
        check("-".equals(SpeedSign.text(sign)) && "-".equals(SpeedSign.text(new byte[14])) && "-".equals(SpeedSign.text(new byte[0])), "no sign, or a short frame");
        sign[14] = 65;
        check("65".equals(SpeedSign.text(sign)), "a sign of 65: " + SpeedSign.text(sign));
        sign[14] = (byte) 130;
        check("130".equals(SpeedSign.text(sign)), "a sign of 130: " + SpeedSign.text(sign));
        for (int v : new int[] {255, 254, 47, 165, 1}) {
            sign[14] = (byte) v;
            check("-".equals(SpeedSign.text(sign)), v + " isn't a sign: " + SpeedSign.text(sign));
        }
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

        // fast light changes: the modes that wait for them are the service's (mode_waits; test_lamp.c has the same list)
        String quick = " spectrum pulse beat power pedal drivepulse alternate breathe rainbow ";
        for (String[][] place : Modes.TABLE) for (String[] m : place) {
            check(Modes.quick(m[0]) == quick.contains(" " + m[0] + " "), "waits for fast light changes: " + m[0]);
            check(Modes.about(m[0], true).length() > 10 && Modes.about(m[0], false).length() > 10, "about " + m[0]);
        }
        check(Modes.about("auto", true).equals(Modes.TABLE[Modes.MUSIC][0][2]) && !Modes.about("auto", false).equals(Modes.about("auto", true)),
                "Auto's two descriptions");
        for (String q : quick.trim().split(" ")) check(Modes.about(q, false).equals(Modes.about(q, true)), "one description: " + q);
        check(LightsActivity.waitText(1).equals("10 s") && LightsActivity.waitText(41).equals("50 s") && LightsActivity.waitText(90).equals("90 s")
                && LightsActivity.waitText(91).equals("2 min") && LightsActivity.waitText(600).equals("10 min"), "waits");
        String off = LightsActivity.updateNote(false, null), waits = LightsActivity.updateNote(false, "Pulse"), on = LightsActivity.updateNote(true, null);
        check(off.contains("It's off") && !off.contains("still on") && waits.startsWith(off) && waits.contains("Pulse, the mode you're using"), "after an update, off");
        check(on.contains("it's still on") && !on.contains("It's off"), "after an update, on");
        for (String s : new String[] {off, waits, on}) check(s.contains("This isn't confirmed") && s.contains("Settings > Fast light changes"), "after an update: " + s);
        int[] ends = {44, 22};
        Dial.steps = true;
        java.util.TreeSet<Integer> four = new java.util.TreeSet<Integer>();
        for (int i = 0; i <= 200; i++) four.add(Dial.SPEED.colourAt(i / 200.0, 0, 120, ends));
        check(four.size() == 4 && Dial.SPEED.colourAt(0, 0, 120, ends) == 44 && Dial.SPEED.colourAt(1, 0, 120, ends) == 22
                && Dial.SPEED.colourAt(0.24, 0, 120, ends) == 44 && Dial.SPEED.colourAt(0.76, 0, 120, ends) == 22, "Speed in four steps: " + four);
        Dial.steps = false;
        check(Dial.SPEED.colourAt(0.24, 0, 120, ends) != 44, "and in every colour");

        Season s = new Season();
        boolean early = false;
        for (int i = 0; i < 4; i++) early |= s.tap(1000 + i * 300);
        check(!early && s.tap(2200), "the fifth quick tap");
        check(!s.tap(2300) && !s.tap(2400) && !s.tap(2500) && !s.tap(2600) && s.tap(2700), "then five more");
        for (int i = 0; i < 12; i++) check(!s.tap(10000 + i * 900), "slow taps don't count: " + i);

        driveLine();

        System.out.println(fails == 0 ? "AppLogicTest: " + checks + " checks passed" : "AppLogicTest: " + fails + " of "
                + checks + " checks FAILED");
        if (fails > 0) System.exit(1);
    }

    /** the graph's line at a drive's second `rows`: the points, as "second reading" */
    private static List<String> points(final double[] kw, int rows, int most, DriveLine line) {
        long[] time = new long[kw.length];
        for (int i = 0; i < kw.length; i++) time[i] = 1700000000L + i;
        line.fill(time, new DriveLine.Readings() {
            @Override public double at(int i) { return kw[i]; }
        }, rows, most);
        List<String> out = new java.util.ArrayList<String>();
        for (int k = 0; k < line.n; k++) out.add(line.row[k] + " " + kw[line.row[k]]);
        return out;
    }

    /** a drive keeps its shape while it goes on: what was drawn stays, and a peak never shrinks */
    private static void driveLine() {
        final double[] kw = new double[2 * 3600];
        java.util.Random random = new java.util.Random(7);
        for (int i = 0; i < kw.length; i++) kw[i] = i > 400 && i < 900 ? 0 : 20 * random.nextGaussian() + 15;
        kw[130] = 95;                                  // one-second peaks, then parked from 400 s on, as in a real drive
        kw[131] = -60;
        kw[300] = 88;
        for (int i = 2000; i < 2100; i++) kw[i] = Double.NaN;
        DriveLine line = new DriveLine();
        int most = 300, moved = 0, lost = 0, dropped = 0, many = 0, order = 0;
        List<String> before = points(kw, 2, most, line);
        for (int rows = 3; rows <= kw.length; rows++) {
            List<String> now = points(kw, rows, most, line);
            java.util.Set<String> set = new java.util.HashSet<String>(now), was = new java.util.HashSet<String>(before);
            boolean same = DriveLine.stretch(rows - 1, most) == DriveLine.stretch(rows - 2, most);
            // but for the last stretch, still under way, every point is one that was there, and none is gone
            long s = DriveLine.stretch(rows - 1, most), whole = (rows - 2) / s * s;
            for (String p : now) if (Integer.parseInt(p.split(" ")[0]) < whole && !was.contains(p)) moved++;
            if (same) for (String p : before) if (Integer.parseInt(p.split(" ")[0]) < whole && !set.contains(p)) dropped++;
            if (rows > 300 && !(set.contains("130 95.0") && set.contains("131 -60.0"))) lost++;
            if (now.size() > 2 * most) many++;
            for (int k = 1; k < line.n; k++) if (line.row[k] <= line.row[k - 1]) order++;
            before = now;
        }
        check(moved == 0, "points of the drive so far that came out of nowhere: " + moved);
        check(dropped == 0, "points gone while the stretches stayed the same: " + dropped);
        check(lost == 0, "seconds at which a peak was missing: " + lost);
        check(many == 0 && order == 0, "too many points " + many + ", or out of order " + order);
        points(kw, 250, most, line);
        check(line.n == 250 && line.fresh[0] && !line.fresh[1], "a short drive: every reading, in one line");
        points(kw, 2400, 5000, line);
        int starts = 0;
        for (int k = 0; k < line.n; k++) if (line.fresh[k]) { starts++; check(line.row[k] == 0 || line.row[k] == 2100, "a new line at " + line.row[k]); }
        check(starts == 2, "a gap of 100 s breaks the line: " + starts);
        points(kw, 7200, most, line);
        starts = 0;
        for (int k = 0; k < line.n; k++) if (line.fresh[k]) starts++;
        check(starts == 2, "and in a long drive's stretches of 32 s: " + starts);
        check(points(new double[] {Double.NaN, Double.NaN}, 2, most, line).isEmpty() && points(kw, 0, most, line).isEmpty(), "no readings, no points");
        check(points(kw, 1, most, line).size() == 1 && DriveLine.stretch(0, 2) == 1, "one reading");
    }
}
