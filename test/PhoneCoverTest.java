// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import java.util.ArrayList;
import java.util.List;

/**
 * Off-car tests of the covers the car announces (NEMESIS): when one is handed over and taken back (PhoneCover), and how the car's readings are written (CarReadings).
 */
public final class PhoneCoverTest {
    static int checks, fails;

    static void check(String what, boolean ok) {
        checks++;
        if (!ok) { fails++; System.out.println("FAIL " + what); }
    }

    static final class Folder implements PhoneCover.Out {
        final List<String> calls = new ArrayList<String>();
        boolean works = true;
        int tries;
        @Override public boolean send(byte[] a) { tries++; if (works) calls.add("art " + a.length); return works; }
        @Override public boolean clear() { tries++; if (works) calls.add("clear"); return works; }
        @Override public void log(String l) { }
        String all() { String s = calls.toString(); calls.clear(); return s; }
    }

    static long now = 1000000;

    /** lets ms pass, waking only when it asked to be */
    static void pass(PhoneCover p, long ms) {
        long end = now + ms;
        for (long w = p.tick(now); w >= 0 && now + w <= end; w = p.tick(now)) now += Math.max(w, 1);
        now = end;
    }

    static byte[] jpeg(int n) {
        byte[] b = new byte[n];
        b[0] = (byte) 0xff; b[1] = (byte) 0xd8; b[2] = (byte) 0xff;
        return b;
    }

    public static void main(String[] a) throws Exception {
        Folder f = new Folder();
        PhoneCover p = new PhoneCover(f, false);
        check("nothing known: nothing to do", p.tick(now) == -1 && f.tries == 0);
        p.song(now, jpeg(1000)); pass(p, 0);
        check("a cover goes at once: " + f, f.all().equals("[art 1000]"));
        for (int i = 0; i < 5; i++) { p.song(now, jpeg(1000)); pass(p, 1000); }
        check("the same one again doesn't", f.all().equals("[]"));

        // a song without one, as each of the car's two apps says it: 16 bytes that are no picture, or none at all
        p.song(now, new byte[16]); pass(p, PhoneCover.NONE - 1);
        check("a song without a cover: the last one stays a moment", f.all().equals("[]"));
        pass(p, 2);
        check("then it goes", f.all().equals("[clear]"));
        p.song(now, null); pass(p, 60000);
        check("already gone: nothing more", f.all().equals("[]"));
        p.song(now, jpeg(1000)); pass(p, 0);
        check("the same cover after that: handed over again", f.all().equals("[art 1000]"));

        // between two songs: no cover, then the next one's, quickly
        p.song(now, null); pass(p, 1500); p.song(now, jpeg(2000)); pass(p, 60000);
        check("the next song's cover in time: no gap", f.all().equals("[art 2000]"));
        p.song(now, null); pass(p, 1500); p.song(now, jpeg(2000)); pass(p, 60000);
        check("the same song once more: nothing at all", f.all().equals("[]"));

        // the phone goes
        p.gone(now); pass(p, PhoneCover.GONE - 1);
        check("phone gone: stays a moment", f.all().equals("[]"));
        p.gone(now); pass(p, 2);
        check("said twice: the first counts", f.all().equals("[clear]"));
        p.song(now, jpeg(2000)); pass(p, 0); f.all();
        p.gone(now); pass(p, 3000); p.song(now, jpeg(2000)); pass(p, 60000);
        check("back in time: it stays", f.all().equals("[]"));
        p.gone(now); pass(p, 9000); p.song(now, null); pass(p, 1001);
        check("the earlier of two reasons to go holds", f.all().equals("[clear]"));

        // too big, too small, not a picture
        p.song(now, jpeg(3000)); pass(p, 0); f.all();
        p.song(now, jpeg(ArtStore.MAX + 1)); pass(p, PhoneCover.NONE);
        check("over the limit: like none", f.all().equals("[clear]"));
        p.song(now, jpeg(ArtStore.MAX)); pass(p, 0);
        check("at the limit: used", f.all().equals("[art " + ArtStore.MAX + "]"));

        // many songs skipped through: BURST a minute, and the last one always arrives
        for (int i = 0; i < 100; i++) { p.song(now, jpeg(4000 + i)); pass(p, 200); }
        int n = f.calls.size();
        check("skipping through 100 songs in 20 s: at most " + PhoneCover.BURST + " a minute, " + n, n <= PhoneCover.BURST);
        pass(p, PhoneCover.BURST_MS);
        String all = f.all();
        check("and the one that stays arrives: " + all, all.endsWith("art 4099]"));

        // back to the cover that shows before the next got its turn
        pass(p, 120000);
        for (int i = 0; i < PhoneCover.BURST; i++) { p.song(now, jpeg(5000 + i)); pass(p, 0); }
        f.all();
        p.song(now, jpeg(6000)); pass(p, 100); p.song(now, jpeg(5000 + PhoneCover.BURST - 1)); pass(p, 120000);
        check("a cover waiting its turn is dropped when the shown one is told again", f.all().equals("[]"));

        // the folder can't be written: RETRIES more tries, then quiet until there's news
        f.works = false; f.tries = 0;
        p.song(now, jpeg(7000)); pass(p, 3600000);
        check("can't write: " + f.tries + " tries in an hour", f.tries == PhoneCover.RETRIES + 1);
        f.works = true; pass(p, 60000);
        check("given up until news", f.all().equals("[]"));
        p.song(now, jpeg(7001)); pass(p, 0);
        check("the next song works", f.all().equals("[art 7001]"));

        // the other phone link's cover took its place, and went
        p = new PhoneCover(f, false);
        p.song(now, jpeg(3000)); pass(p, 0); f.all();
        p.replaced(); p.song(now, jpeg(3000)); pass(p, 0);
        check("replaced by the other link: the same cover is handed over again", f.all().equals("[art 3000]"));
        p.gone(now); p.replaced(); pass(p, 60000);
        check("replaced while it was about to go: the other link's stays", f.all().equals("[]"));

        // started again: the cover from before may be there
        p = new PhoneCover(f, true);
        p.song(now, null); pass(p, PhoneCover.NONE);
        check("one left there goes with a song without", f.all().equals("[clear]"));
        p = new PhoneCover(f, false);
        p.song(now, null); p.gone(now); pass(p, 60000);
        check("none left there: nothing to clear", f.all().equals("[]"));

        // the car's readings
        check("speed 43.2", CarReadings.speedText(43.2f).equals("43.2"));
        check("standing", CarReadings.speedText(0f).equals("0.0"));
        for (Number bad : new Number[] {null, -1f, Float.NaN, Float.POSITIVE_INFINITY, 655.35f})
            check("no speed from " + bad, CarReadings.speedText(bad).equals("-"));
        check("a motor value", CarReadings.motorText(1234).equals("1234") && CarReadings.motorText(-16).equals("-16") && CarReadings.motorText(-1).equals("-"));
        check("Park", CarReadings.parkText(1).equals("1") && CarReadings.parkText(0).equals("0") && CarReadings.parkText(null).equals("-"));

        System.out.println(fails == 0 ? "PhoneCoverTest: " + checks + " checks passed" : "PhoneCoverTest: " + fails + " of " + checks + " checks FAILED");
        if (fails > 0) System.exit(1);
    }
}
