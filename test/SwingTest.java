package ambientplus.app;

import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Paths;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/** Brightness changes (Swing) against the service's own rule in src/settings.c: the same shares and thresholds. */
public final class SwingTest {
    private static int failed = 0, checks = 0;

    private static void expect(boolean ok, String what) {
        checks++;
        if (!ok) { failed++; System.out.println("FAIL " + what); }
    }

    public static void main(String[] a) throws Exception {
        String c = new String(Files.readAllBytes(Paths.get(a.length > 0 ? a[0] : "src/settings.c")), StandardCharsets.UTF_8);
        Matcher m = Pattern.compile("SWING_SHARE\\[4\\] = \\{([^}]*)\\}").matcher(c);
        expect(m.find(), "settings.c has SWING_SHARE");
        String[] p = m.group(1).split(",");
        for (int i = 0; i < 4; i++) expect(Double.parseDouble(p[i].trim()) == Swing.SHARE[i], "share " + i + ": C " + p[i].trim() + ", app " + Swing.SHARE[i]);
        Matcher t = Pattern.compile("return v < ([0-9.]+) \\? AUTO_STEADY : v < ([0-9.]+) \\? AUTO_SMALL : v < ([0-9.]+) \\? AUTO_MEDIUM").matcher(c);
        expect(t.find(), "settings.c has swing_of's thresholds");
        double[] th = {Double.parseDouble(t.group(1)), Double.parseDouble(t.group(2)), Double.parseDouble(t.group(3))};
        // every stored pair maps to the step the C thresholds give, and a step's own low level maps back to it
        for (int max = 1; max <= 10; max++) {
            for (int min = 1; min <= max; min++) {
                double v = max > 1 ? (double) (max - min) / (max - 1) : 0;
                int want = v < th[0] ? 0 : v < th[1] ? 1 : v < th[2] ? 2 : 3;
                expect(Swing.of(max, min) == want, "of(" + max + ", " + min + ") = " + Swing.of(max, min) + ", C " + want);
            }
            for (int s = 0; s < 4; s++) {
                int lo = Swing.low(max, s);
                expect(lo >= 1 && lo <= max, "low(" + max + ", " + s + ") = " + lo);
                if (max >= 4) expect(Swing.of(max, lo) == s, "of(" + max + ", low " + lo + ") = " + Swing.of(max, lo) + ", not " + s);
            }
        }
        // Brightness 10: Steady 10, Small 6, Medium 4, Large 1; the old Variation 90% (2-10) reads as Large, 0% as Steady
        expect(Swing.low(10, 0) == 10 && Swing.low(10, 1) == 6 && Swing.low(10, 2) == 4 && Swing.low(10, 3) == 1,
                "Brightness 10 lows " + Swing.low(10, 0) + " " + Swing.low(10, 1) + " " + Swing.low(10, 2) + " " + Swing.low(10, 3));
        expect(Swing.of(10, 2) == 3 && Swing.of(10, 10) == 0 && Swing.of(10, 6) == 1 && Swing.of(10, 3) == 2, "old Variation values: 90% Large, 0% Steady, 40% Small, 80% Medium");
        System.out.println("swing tests: " + checks + " checks, " + failed + " failed");
        if (failed > 0) System.exit(1);
    }
}
