// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import java.io.FileOutputStream;
import java.io.OutputStreamWriter;
import java.io.Writer;
import java.nio.charset.StandardCharsets;
import java.util.Map;

/**
 * Off-car test of the lamp check's verdict and share text (LampCheck) and the QR encoder (Qr). ./build.sh test runs
 * it with a file argument: it writes there each test text and its QR grid (rows of 1 dark, 0 light) for
 * test/qr_read_check.py to read back with a QR reader.
 */
public class LampCheckTest {
    static int fails, checks;

    static void check(boolean ok, String what) {
        checks++;
        if (!ok) { fails++; System.out.println("FAIL: " + what); }
    }

    static final String RESULT = "stage=done\nv=0.1.0-beta.1\nproduct=SG2EV.USA.0000.V015.012.260507\nname=x\nusm=0\n"
            + "hmg=1.0.2\nmods=auto-dst,auto-heat-and-cool-seats,nemesis-shortcut,wireless-carplay-aa\nmode=spectrum\n"
            + "enabled=1\nrange=3-10\nloop=on\nrate=0\nsongs=4\npeak=-14\nsilence=-55\nsent=120/88\nchk=3/0/0/0\n"
            + "svc=00000000\nreply=1\nuser=255,68,35,2,1\ndim=1\nc=3/3\ndm=1\nb=3/3\nrestored=1\n";

    static LampCheck run(String change, String colour, String bright) {
        Map<String, String> r = LampCheck.parse(RESULT);
        r.putAll(LampCheck.parse(change));
        return new LampCheck(r, colour, bright);
    }

    static boolean has(String s, String... words) {
        String l = s.toLowerCase();
        for (String w : words) if (!l.contains(w.toLowerCase())) return false;
        return true;
    }

    static String letters(int n) {
        StringBuilder b = new StringBuilder();
        for (int i = 0; i < n; i++) b.append((char) ('a' + (7 * i) % 26));
        return b.toString();
    }

    public static void main(String[] a) throws Exception {
        LampCheck k = run("", "yes", "yes");
        check(has(k.heading, "lights work"), "both seen: heading says the lights work: " + k.heading);
        check(k.detail.contains("-14"), "both seen: detail gives the loudest level: " + k.detail);
        k = run("peak=none", "yes", "yes");
        check(has(k.detail, "no music"), "peak none: detail says no music reached Ambient+: " + k.detail);

        k = run("", "no", "yes");
        check(has(k.heading, "color") && !has(k.heading, "brightness"), "colour not seen: heading: " + k.heading);
        check(has(k.detail, "car reported", "didn't see"), "colour not seen: detail: " + k.detail);
        LampCheck share = k;

        k = run("c=0/3", "no", "yes");
        check(has(k.detail, "ignored the test colors", "factory colors"), "c=0/3: detail: " + k.detail);

        k = run("c=0/3\nwheel=kia\nwheel2=hyundai\nc2=3/3", "yes", "yes");
        check("hyundai".equals(k.otherWheel()), "the other wheel worked and was seen: " + k.otherWheel());
        check(has(k.heading, "lights work") && has(k.detail, "takes Hyundai's colors, not Kia's"), "other wheel: " + k.detail);
        check(k.shareText().contains("c2 3/3"), "other wheel: in the summary: " + k.shareText());
        k = run("c=0/3\nwheel=kia\nwheel2=hyundai\nc2=3/3", "no", "yes");
        check(k.otherWheel() == null, "the other wheel wasn't seen: not used");
        check(has(k.detail, "reported Hyundai's", "didn't see"), "other wheel not seen: " + k.detail);
        k = run("c=0/3\nwheel=kia\nwheel2=hyundai\nc2=0/3", "no", "yes");
        check(k.otherWheel() == null && has(k.detail, "both Kia's and Hyundai's"), "neither wheel: " + k.detail);
        k = run("c=3/3\nwheel=kia", "yes", "yes");
        check(k.otherWheel() == null && !has(k.detail, "takes"), "the first wheel worked: " + k.detail);

        k = run("speed=none (no answer)\npark=yes\nev=0/9", "yes", "yes");
        check(has(k.detail, "no reading for its speed or its electric motors", "Speed and Night Drive, and Power and Efficiency"),
                "no readings: " + k.detail);
        check(k.shareText().contains("speed none park yes ev 0/9"), "no readings, summary: " + k.shareText());
        k = run("speed=0\npark=yes\nev=9/9", "yes", "yes");
        check(!has(k.detail, "no reading"), "all readings there: " + k.detail);
        check(!has(run("", "yes", "yes").detail, "no reading"), "an older service says nothing of readings");
        k = run("speed=none (no answer)\npark=yes\npedal=none\nev=0/9", "yes", "yes");
        check(has(k.detail, "its speed or its accelerator pedal or its electric motors", "Night Drive, and Pedal, and Power and Efficiency"), "no pedal either: " + k.detail);
        k = run("speed=0\npark=yes\npedal=0.0 most 12.5 of 100\nev=9/9", "yes", "yes");
        check(!has(k.detail, "no reading") && k.shareText().contains("pedal 0.0 most 12.5 of 100"), "the pedal in the summary: " + k.shareText());

        // the car's speed-limit sign
        k = run("limit=45 a47b5408feff01ff0000000000002dff0000020300f01800", "yes", "yes");
        check(k.shareText().contains("limit 45 a47b"), "the sign and its frame in the summary: " + k.shareText());
        k = run("limit=none (registered, no frame)", "yes", "yes");
        check(k.shareText().contains("limit none\n"), "no sign: " + k.shareText());

        // the lower light of cars with two
        check(!has(k.detail, "lower") && !k.shareText().contains(" lc "), "one light: nothing said of a lower one");
        k = run("lc=3/3", "yes", "yes");
        check(!has(k.detail, "lower") && k.shareText().contains("c 3/3 lc 3/3 b 3/3"), "the lower light works: " + k.shareText());
        check(has(run("lc=0/3", "yes", "yes").detail, "lower door lights didn't take"), "the lower light took nothing");
        check(has(run("lc=2/3", "no", "yes").detail, "lower door lights took only some"), "the lower light took some");

        String long1 = "speed=none (no answer)\npark=none (no answer)\npedal=255.0 most 255.0 of 255\nev=0/9\nplay=0:0@48000,0:2@48000,0:5@44100\nwheel=hyundai\n"
                + "wheel2=kia\nc=0/3\nc2=0/3\nlc=0/3\nlimit=130 a47b5408feff01ff00000000000082ff0000020300f01800\n";
        String all = run(long1, "no", "no").shareText();
        check(all.length() <= 650 && all.contains("play 0:0@48000") && all.contains("mods auto-dst"), "the longest summary, whole: "
                + all.length() + " characters");

        StringBuilder deep = new StringBuilder();
        for (int i = 0; i < 9000; i++) deep.append('x');
        String crash = CrashNote.text("2026-12-23 10:00:00", "1.2.3", "main", new IllegalStateException("first line"));
        check(crash.startsWith("2026-12-23 10:00:00, version 1.2.3, thread main\njava.lang.IllegalStateException: first line\n"),
                "a crash note: " + crash);
        crash = CrashNote.text("t", "v", "main", new IllegalStateException(deep.toString()));
        check(crash.length() < CrashNote.MAX + 20 && crash.endsWith("(cut)"), "a long crash note is cut: " + crash.length());

        k = run("b=1/3", "yes", "no");
        check(has(k.heading, "brightness") && !has(k.heading, "color"), "b=1/3: heading: " + k.heading);
        check(has(k.detail, "didn't take the test brightness"), "b=1/3: detail: " + k.detail);

        k = run("reply=0\nrestored=0", "no", "no");
        check(has(k.detail, "never answered"), "reply 0: detail: " + k.detail);
        check(has(k.detail, "set it again"), "restored 0: detail has the restore note: " + k.detail);
        check(has(k.heading, "color", "brightness"), "reply 0: heading names both: " + k.heading);

        k = run("svc=missing", "no", "no");
        check(has(k.heading, "no lamp service"), "svc missing: heading: " + k.heading);

        k = new LampCheck(LampCheck.parse(""), null, null);
        check(has(k.heading, "didn't answer"), "empty result: heading: " + k.heading);
        check(!k.shareText().contains("http"), "empty result: no link in the share text");

        String text = share.shareText();
        check(text.startsWith("color not changing on SG2EV"), "share text starts with the kind and product: " + text);
        check(text.length() <= 650, "share text at most 650 characters: " + text.length());
        Qr q = Qr.encode(text.getBytes(StandardCharsets.UTF_8));
        check(q.size <= 97, "its QR code at most 97 modules a side: " + q.size);
        System.out.println("share text " + text.length() + " characters, QR code " + q.size + " modules a side");

        boolean refused = false;
        try { Qr.encode(new byte[2000]); } catch (IllegalArgumentException e) { refused = true; }
        check(refused, "the encoder refuses 2000 bytes");

        if (a.length > 0) {   // grids for a QR reader: byte-mode level-L capacity of versions 1, 6, 10, 15, 20, 25
            String[] texts = {text, letters(17), letters(134), letters(271), letters(520), letters(858), letters(1273)};
            int[] versions = {0, 1, 6, 10, 15, 20, 25};
            Writer w = new OutputStreamWriter(new FileOutputStream(a[0]), StandardCharsets.UTF_8);
            for (int i = 0; i < texts.length; i++) {
                Qr c = Qr.encode(texts[i].getBytes(StandardCharsets.UTF_8));
                if (i > 0) check(c.version == versions[i], texts[i].length() + " bytes: version " + c.version
                        + ", not " + versions[i]);
                w.write(texts[i].replace("\n", "\\n") + "\n");
                for (int y = 0; y < c.size; y++) {
                    StringBuilder row = new StringBuilder();
                    for (int x = 0; x < c.size; x++) row.append(c.dark(x, y) ? '1' : '0');
                    w.write(row + "\n");
                }
                w.write("\n");
            }
            w.close();
        }
        System.out.println(fails == 0 ? "LampCheckTest: " + checks + " checks passed" : "LampCheckTest: " + fails + " of "
                + checks + " checks FAILED");
        if (fails > 0) System.exit(1);
    }
}
