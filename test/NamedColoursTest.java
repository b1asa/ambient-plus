package ambientplus.app;

import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Paths;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/** The named colors against both wheels, read from src/wheels.h (the daemon's own copy of the tables). */
public final class NamedColoursTest {
    private static int failed = 0;

    private static int[] table(String src, String name) {
        Matcher m = Pattern.compile(name + "\\[64\\] = \\{([^}]*)\\}").matcher(src);
        if (!m.find()) throw new IllegalStateException("no " + name);
        String[] p = m.group(1).split(",");
        int[] out = new int[p.length];
        for (int i = 0; i < p.length; i++) out[i] = Integer.parseInt(p[i].trim());
        return out;
    }

    private static void expect(String what, int[] got, int[] want) {
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < got.length; i++) sb.append(NamedColours.NAMES[i]).append('=').append(got[i]).append(' ');
        if (!java.util.Arrays.equals(got, want)) { failed++; System.out.println("FAIL " + what + ": " + sb); }
        else System.out.println("ok   " + what + ": " + sb);
    }

    public static void main(String[] a) throws Exception {
        String src = new String(Files.readAllBytes(Paths.get(a.length > 0 ? a[0] : "src/wheels.h")), StandardCharsets.UTF_8);
        int[] kia = NamedColours.match(table(src, "KIA_R"), table(src, "KIA_G"), table(src, "KIA_B"));
        //                   White Red Orange Yellow Green Teal Cyan Blue Purple Pink
        expect("Kia wheel", kia, new int[] {35, 23, 27, 29, 47, 53, 56, 2, 9, 18});
        int[] hy = NamedColours.match(table(src, "HYUNDAI_R"), table(src, "HYUNDAI_G"), table(src, "HYUNDAI_B"));
        // no true white, yellow or green on Hyundai's wheel; Teal and Cyan land on one color and Cyan is the closer
        expect("Hyundai wheel", hy, new int[] {-1, 22, 23, -1, -1, -1, 42, 52, 62, 6});
        // every match differs from the others
        for (int[] m : new int[][] {kia, hy})
            for (int i = 0; i < m.length; i++)
                for (int j = i + 1; j < m.length; j++)
                    if (m[i] >= 0 && m[i] == m[j]) { failed++; System.out.println("FAIL duplicate " + m[i]); }
        if (NamedColours.distance(255, 0, 0, 255, 0, 0) != 0) { failed++; System.out.println("FAIL distance to itself"); }
        System.out.println("named colors: " + failed + " failed");
        if (failed > 0) System.exit(1);
    }
}
