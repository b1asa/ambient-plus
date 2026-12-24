package ambientplus.app;

import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Paths;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * The highlight color (Accent): every choice, and every color of both lamp wheels (src/wheels.h, as Match light can take
 * any of them) plus white and black, reads in both themes: the accent at 4.5:1 on the night background and 3:1 on the day
 * one, and a selected button's text at 4.5:1 (night) and 3:1 (day). The car's teal keeps the stock values.
 */
public final class AccentTest {
    private static int failed = 0, checks = 0;

    private static void expect(boolean ok, String what) {
        checks++;
        if (!ok) { failed++; System.out.println("FAIL " + what); }
    }

    private static int[] table(String src, String name) {
        Matcher m = Pattern.compile(name + "\\[64\\] = \\{([^}]*)\\}").matcher(src);
        if (!m.find()) throw new IllegalStateException("no " + name);
        String[] p = m.group(1).split(",");
        int[] out = new int[p.length];
        for (int i = 0; i < p.length; i++) out[i] = Integer.parseInt(p[i].trim());
        return out;
    }

    private static void check(int rgb, String what) {
        int[] n = Accent.derive(rgb, true), d = Accent.derive(rgb, false);
        expect(Accent.contrast(n[0], Accent.NIGHT_BG) >= 4.5, what + ": night accent " + Accent.contrast(n[0], Accent.NIGHT_BG));
        expect(Accent.contrast(n[2], n[1]) >= 4.5, what + ": night button text " + Accent.contrast(n[2], n[1]));
        expect(Accent.contrast(d[0], Accent.DAY_BG) >= 3.0, what + ": day accent " + Accent.contrast(d[0], Accent.DAY_BG));
        expect(Accent.contrast(d[2], d[1]) >= 3.0, what + ": day button text " + Accent.contrast(d[2], d[1]));
    }

    public static void main(String[] a) throws Exception {
        String src = new String(Files.readAllBytes(Paths.get(a.length > 0 ? a[0] : "src/wheels.h")), StandardCharsets.UTF_8);
        for (String w : new String[] {"KIA", "HYUNDAI"}) {
            int[] r = table(src, w + "_R"), g = table(src, w + "_G"), b = table(src, w + "_B");
            for (int i = 0; i < 64; i++) check(r[i] << 16 | g[i] << 8 | b[i], w + " #" + i);
        }
        for (String[] c : Accent.CHOICES) if (!c[0].equals(Accent.CAR) && !c[0].equals(Accent.LIGHT)) check(Integer.parseInt(c[0], 16), c[1]);
        check(0xFFFFFF, "white");
        check(0x000000, "black");
        int[] n = Accent.derive(-1, true), d = Accent.derive(-1, false);
        expect(n[0] == 0xFF17BEB0 && n[1] == 0xFF15757E && n[3] == 0xFF1D4A4E && d[0] == 0xFF17BEB0 && d[3] == 0xFFC5ECE8, "the car's teal is the stock one");
        expect(Accent.clean(null).equals(Accent.CAR) && Accent.clean("light").equals(Accent.LIGHT) && Accent.clean("3d8bff").equals("3D8BFF")
                && Accent.clean("red").equals(Accent.CAR) && Accent.clean("12345").equals(Accent.CAR), "stored choices cleaned");
        System.out.println("accent tests: " + checks + " checks, " + failed + " failed");
        if (failed > 0) System.exit(1);
    }
}
