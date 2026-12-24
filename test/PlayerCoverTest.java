// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import java.awt.Graphics2D;
import java.awt.RenderingHints;
import java.awt.image.BufferedImage;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.util.ArrayList;
import java.util.List;
import javax.imageio.ImageIO;

/**
 * Off-car tests of the other players' covers: when one is handed over and taken back (PlayerCover), and whether two
 * covers show the same picture (CoverLook's arithmetic, on the test covers; its Android decoding isn't run here).
 *   PlayerCoverTest <test/art>
 */
public final class PlayerCoverTest {
    static int checks, fails;

    static void check(String what, boolean ok) {
        checks++;
        if (!ok) { fails++; System.out.println("FAIL " + what); }
    }

    static final class App implements PlayerCover.Out {
        final List<String> calls = new ArrayList<String>();
        boolean there = true;
        int tries;
        @Override public boolean send(byte[] j) { tries++; if (there) calls.add("art " + j.length); return there; }
        @Override public boolean clear() { tries++; if (there) calls.add("clear"); return there; }
        @Override public void log(String l) { }
        String all() { String s = calls.toString(); calls.clear(); return s; }
    }

    static long now = 1000000;

    /** lets ms pass, waking the helper only when it asked to be */
    static void pass(PlayerCover p, long ms) {
        long end = now + ms;
        for (long w = p.tick(now); w >= 0 && now + w <= end; w = p.tick(now)) now += Math.max(w, 1);
        now = end;
    }

    static int[] squares(BufferedImage i) {
        int w = i.getWidth(), h = i.getHeight();
        return CoverLook.average(i.getRGB(0, 0, w, h, null, 0, w), w, h);
    }

    /** the cover as another app would pass it on: another size, compressed again */
    static BufferedImage again(BufferedImage i, int side) throws Exception {
        BufferedImage o = new BufferedImage(side, side, BufferedImage.TYPE_INT_RGB);
        Graphics2D g = o.createGraphics();
        g.setRenderingHint(RenderingHints.KEY_INTERPOLATION, RenderingHints.VALUE_INTERPOLATION_BILINEAR);
        g.drawImage(i, 0, 0, side, side, null);
        g.dispose();
        ByteArrayOutputStream b = new ByteArrayOutputStream();
        ImageIO.write(o, "jpg", b);
        return ImageIO.read(new ByteArrayInputStream(b.toByteArray()));
    }

    static BufferedImage logo(int rgb) {
        BufferedImage o = new BufferedImage(300, 300, BufferedImage.TYPE_INT_RGB);
        for (int y = 130; y < 170; y++) for (int x = 130; x < 170; x++) o.setRGB(x, y, rgb);
        return o;
    }

    public static void main(String[] a) throws Exception {
        App app = new App();
        PlayerCover p = new PlayerCover(app);
        check("nothing known: nothing to do", p.tick(now) == -1);
        p.player(now); p.song(now, null); p.state(now, 3);
        pass(p, 60000);
        check("a song without a cover: nothing", app.all().equals("[]"));
        p.song(now, new byte[4000]);
        pass(p, PlayerCover.SETTLE - 1);
        check("a cover waits until the song has settled", app.all().equals("[]"));
        pass(p, 2);
        check("... then goes over", app.all().equals("[art 4000]"));
        p.song(now, new byte[4000]); p.state(now, 3);
        pass(p, 60000);
        check("told again: nothing", app.all().equals("[]"));
        p.song(now, null); pass(p, 500); p.song(now, new byte[5000]);
        pass(p, 60000);
        check("the next song, its cover a little later: no gap between", app.all().equals("[art 5000]"));
        p.state(now, 2); pass(p, 1000); p.state(now, 3);
        pass(p, 60000);
        check("a short pause: kept", app.all().equals("[]"));
        p.state(now, 2);
        pass(p, 60000);
        check("paused: taken back, once", app.all().equals("[clear]"));
        p.state(now, 3);
        pass(p, 60000);
        check("playing again: back", app.all().equals("[art 5000]"));
        p.player(now); p.song(now, new byte[5000]);
        pass(p, 60000);
        check("another player with the same cover: nothing", app.all().equals("[]"));
        p.player(now);
        pass(p, 60000);
        check("a player that tells nothing: taken back", app.all().equals("[clear]"));
        p.state(now, 0); p.song(now, new byte[6000]);
        pass(p, 60000);
        check("a player that doesn't say it plays: taken as playing", app.all().equals("[art 6000]"));
        p.end();
        check("the helper ends: taken back", app.all().equals("[clear]"));
        p.end();
        check("... once", app.all().equals("[]"));

        app.there = false; app.tries = 0;
        p.player(now); p.song(now, new byte[7000]);
        pass(p, 25000);
        app.there = true;
        pass(p, 60000);
        check("the app wasn't there: tried again until it was", app.all().equals("[art 7000]") && app.tries == 4);
        app.there = false; app.tries = 0;
        p.song(now, new byte[8000]);
        pass(p, 3600000);
        check("an app that never answers: left alone after " + (PlayerCover.RETRIES + 1) + " tries", app.tries == PlayerCover.RETRIES + 1);

        // the same picture?
        String[] covers = {"sunset.jpg", "photo.jpg", "mono.jpg", "two.png", "accent.png", "big.png"};
        List<int[]> sq = new ArrayList<int[]>();
        for (String c : covers) {
            BufferedImage i = ImageIO.read(new File(a[0], c));
            int[] x = squares(i);
            sq.add(x);
            for (int side : new int[] {120, 200, 320, 600})
                check(c + " at " + side + " pixels: the same", CoverLook.alike(x, squares(again(i, side))));
        }
        for (int i = 0; i < covers.length; i++) for (int j = 0; j < i; j++)
            check(covers[i] + " isn't " + covers[j], !CoverLook.alike(sq.get(i), sq.get(j)));
        check("black covers with a small red or blue logo: not the same", !CoverLook.alike(squares(logo(0xc02020)), squares(logo(0x2040c0))));
        check("smaller than the squares: not judged", CoverLook.average(new int[64], 8, 8) == null);

        System.out.println("other players' cover tests: " + checks + " checks, " + fails + " failed");
        System.exit(fails == 0 ? 0 : 1);
    }
}
