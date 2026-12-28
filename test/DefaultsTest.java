// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.HashMap;
import java.util.Map;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * The app shows a setting's default when its file is missing; the service then uses its own default. The two must
 * agree, or the page shows one colour or range and the lamp another (the old app said Power's low colour was #44;
 * the service used #0). This compares every default the app holds with the service's in src/settings.c: the
 * gauges' ranges and colours (Dial), the pages' num("key", N) reads and the car settings' store.car("key", "N").
 * Where the service's default depends on the preset (alt ? A : B), B is the one an owner gets.
 * Usage: DefaultsTest src/settings.c src/auto.h app/src/ambientplus/app
 */
public final class DefaultsTest {
    private static int failed = 0, checks = 0;

    private static void expect(boolean ok, String what) {
        checks++;
        if (!ok) { failed++; System.out.println("FAIL " + what); }
    }

    private static String read(String path) throws Exception {
        return new String(Files.readAllBytes(new File(path).toPath()), StandardCharsets.UTF_8);
    }

    public static void main(String[] a) throws Exception {
        String c = read(a[0]);
        // names the service uses as defaults: plain enums in auto.h (AUTO_SUBTLE = 0, ...)
        Map<String, String> names = new HashMap<String, String>();
        Matcher en = Pattern.compile("enum \\{([A-Z_, ]+)\\}").matcher(read(a[1]));
        while (en.find()) {
            String[] n = en.group(1).split(",");
            for (int i = 0; i < n.length; i++) names.put(n[i].trim(), String.valueOf(i));
        }
        Map<String, String> service = new HashMap<String, String>();
        Matcher m = Pattern.compile("get_int\\(\"([a-z_0-9]+)\",\\s*(?:alt \\? [-A-Z_0-9]+ : )?([-A-Z_0-9]+),").matcher(c);
        while (m.find()) service.put(m.group(1), names.containsKey(m.group(2)) ? names.get(m.group(2)) : m.group(2));
        Matcher t = Pattern.compile("get_text\\(\"([a-z_0-9]+)\",[^;]*\"([^\"]*)\"\\);").matcher(c);
        while (t.find()) service.put(t.group(1), t.group(2));
        expect(service.size() >= 50, "read " + service.size() + " defaults from " + a[0]);

        // the gauges
        int n = 0;
        for (Dial d : new Dial[] {Dial.SPEED, Dial.POWER, Dial.PEDAL, Dial.EFFICIENCY}) {
            same(service, d.lowKey, String.valueOf(d.lowDefault));
            same(service, d.highKey, String.valueOf(d.highDefault));
            for (int i = 0; i < d.colourKeys.length; i++) same(service, d.colourKeys[i], String.valueOf(d.colourDefaults[i]));
            n += 2 + d.colourKeys.length;
        }
        // the pages' reads, in every app source file
        Pattern num = Pattern.compile("\\bnum\\(\"([a-z_0-9]+)\",\\s*(-?[0-9]+)\\)");
        Pattern car = Pattern.compile("store\\.car\\(\"([a-z_0-9]+)\",\\s*\"([^\"]*)\"\\)");
        File[] fs = new File(a[2]).listFiles();
        for (File f : fs) {
            if (!f.getName().endsWith(".java")) continue;
            String s = read(f.getPath());
            for (Pattern p : new Pattern[] {num, car}) {
                Matcher r = p.matcher(s);
                while (r.find()) { same(service, r.group(1), r.group(2)); n++; }
            }
        }
        expect(n >= 30, "found " + n + " defaults in the app");
        System.out.println(failed == 0 ? "DefaultsTest: " + checks + " checks passed (" + n + " app defaults)"
                : "DefaultsTest: " + failed + " of " + checks + " checks FAILED");
        if (failed > 0) System.exit(1);
    }

    private static void same(Map<String, String> service, String key, String app) {
        String s = service.get(key);
        expect(s != null, key + ": the app has a default (" + app + "), the service reads no such setting");
        if (s != null) expect(s.equals(app), key + ": the app's default is " + app + ", the service's " + s);
    }
}
