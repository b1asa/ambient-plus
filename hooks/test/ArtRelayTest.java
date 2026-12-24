package ambientplus.hooks;

import com.tcc.iap2.Iap2NotiMsg;
import com.tcc.iap2.TestMsgs;

import java.io.File;
import java.io.FileOutputStream;
import java.util.ArrayList;
import java.util.List;

/** Off-car tests of the album-art hook's logic: ArtScan and ArtRelay, on stand-in iAP2 messages. */
public final class ArtRelayTest {
    static int checks, fails;

    static void check(String what, boolean ok) {
        checks++;
        if (!ok) { fails++; System.out.println("FAIL " + what); }
    }

    static byte[] jpeg(int n, int seed) {
        byte[] b = new byte[n];
        for (int i = 0; i < n; i++) b[i] = (byte) (i * 31 + seed);
        b[0] = (byte) 0xff; b[1] = (byte) 0xd8; b[2] = (byte) 0xff;
        return b;
    }

    static byte[] png(int n) {
        byte[] b = new byte[n];
        byte[] sig = { (byte) 0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a };
        System.arraycopy(sig, 0, b, 0, 8);
        return b;
    }

    /** the outside world, recorded */
    static final class Fake implements ArtRelay.Out {
        final List<byte[]> sent = new ArrayList<byte[]>();
        final List<String> logs = new ArrayList<String>();
        int clears, reads;
        boolean accept = true;
        long t = 1000;

        public boolean send(byte[] art) { if (accept) sent.add(art); return accept; }
        public boolean clear() { clears++; return true; }
        public void log(String m) { logs.add(m); }
        public byte[] read(String path, int min, int max) { reads++; return ArtFiles.read(path, min, max); }
        public long now() { return t; }

        String allLogs() { StringBuilder s = new StringBuilder(); for (String l : logs) s.append(l).append('\n'); return s.toString(); }
    }

    /** a Now Playing like iAP2's: a media item group (title, artist, persistent id, cover), playback state */
    static Iap2NotiMsg nowPlaying(String title, byte[] cover) {
        Iap2NotiMsg m = TestMsgs.msg();
        Object item = TestMsgs.group(m);
        TestMsgs.add(item, 0, 3, new long[] { 12345L });
        TestMsgs.add(item, 1, 5, new String[] { title });
        TestMsgs.add(item, 12, 5, new String[] { "Some Artist" });
        if (cover != null) TestMsgs.add(item, 26, 7, cover);
        TestMsgs.add(TestMsgs.top(m), 0, 9, TestMsgs.groups(item));
        TestMsgs.add(TestMsgs.top(m), 1, 1, new int[] { 1 });
        return m;
    }

    public static void main(String[] a) throws Exception {
        // the scan: finds the cover in a nested group, logs sizes and never text
        ArtScan scan = new ArtScan();
        byte[] c1 = jpeg(40000, 1);
        ArtScan.Found f = scan.scan(nowPlaying("A Secret Song Title", c1));
        check("cover found in a nested group", f.image == c1 && f.imageItem == 26);
        check("shape has the cover's format and size", f.shape.toString().contains("26:7=jpeg[40000]"));
        check("shape never has the text", !f.shape.toString().contains("Secret") && !f.shape.toString().contains("Artist"));
        check("shape has string lengths", f.shape.toString().contains("1:5=s1[19]"));
        check("message class read", scan.bound().equals("com.tcc.iap2.Iap2NotiMsg"));
        ArtScan.Found f2 = scan.scan(nowPlaying("Another title, longer", jpeg(30000, 2)));
        check("same kind of message, same signature", f.sig.toString().equals(f2.sig.toString()));
        check("no cover, no image", scan.scan(nowPlaying("x", null)).image == null);
        check("null message", scan.scan(null) == null);
        check("png", ArtScan.imageKind(png(200)).equals("png"));
        check("not an image", ArtScan.imageKind(new byte[] { 1, 2, 3, 4 }) == null && ArtScan.imageKind(new byte[0]) == null);
        check("tiny jpeg isn't a cover", scan.scan(nowPlaying("x", jpeg(50, 3))).image == null);
        check("paths", ArtScan.looksLikePath("/data/dipo/art.jpg") && !ArtScan.looksLikePath("/ Song")
                && !ArtScan.looksLikePath("Song") && !ArtScan.looksLikePath("/a/../b"));

        // bounded: a deep and wide message stops at the limits
        Iap2NotiMsg deep = TestMsgs.msg();
        Object g = TestMsgs.top(deep);
        for (int d = 0; d < 10; d++) { Object in = TestMsgs.group(deep); TestMsgs.add(g, d, 9, TestMsgs.groups(in)); g = in; }
        TestMsgs.add(g, 99, 7, jpeg(1000, 4));
        f = scan.scan(deep);
        check("too deep: not looked at", f.image == null && f.shape.toString().contains("…"));
        Iap2NotiMsg wide = TestMsgs.msg();
        for (int i = 0; i < 1000; i++) TestMsgs.add(TestMsgs.top(wide), i, 1, new int[] { i });
        f = scan.scan(wide);
        check("too wide: stops at MAX_ITEMS", f.items == ArtScan.MAX_ITEMS && f.shape.length() <= ArtScan.MAX_SHAPE + 40);

        // the relay: each new cover sent once; each kind of message logged once
        Fake out = new Fake();
        ArtRelay r = new ArtRelay(out);
        check("cover seen", r.notified(77, 0, 0, nowPlaying("t1", c1)));
        check("sent", out.sent.size() == 1 && out.sent.get(0) == c1);
        r.notified(77, 0, 0, nowPlaying("t1", jpeg(40000, 1)));
        check("the same cover again: not sent", out.sent.size() == 1);
        r.notified(77, 0, 0, nowPlaying("t2", jpeg(30000, 9)));
        check("a new cover: sent", out.sent.size() == 2);
        int logsBefore = out.logs.size();
        r.notified(77, 0, 0, nowPlaying("t3, other title", null));
        r.notified(77, 0, 0, nowPlaying("t4", null));
        check("a new kind of message logged once", out.logs.size() == logsBefore + 1);
        check("no title in any log", !out.allLogs().contains("t3, other"));
        check("not a cover: false", !r.notified(78, 0, 0, nowPlaying("t5", null)));

        // over the size limit: not sent
        r.notified(77, 0, 0, nowPlaying("big", jpeg(ArtRelay.MAX_ART + 1, 5)));
        check("over MAX_ART: not sent", out.sent.size() == 2);

        // the app not there: false, logged, tried again on the next cover
        out.accept = false;
        r.notified(77, 0, 0, nowPlaying("t6", jpeg(20000, 6)));
        check("app missing: logged", out.allLogs().contains("couldn't hand a cover"));
        out.accept = true;
        r.notified(77, 0, 0, nowPlaying("t6", jpeg(20000, 6)));
        check("app back: the same cover sent", out.sent.size() == 3);

        // clear: once, only when a cover of ours is there
        r.clear("test");
        r.clear("test");
        check("cleared once", out.clears == 1);
        r.notified(77, 0, 0, nowPlaying("t6", jpeg(20000, 6)));
        check("after a clear the same cover is sent again", out.sent.size() == 4);

        // burst: at most BURST covers a minute
        Fake o2 = new Fake();
        ArtRelay r2 = new ArtRelay(o2);
        for (int i = 0; i < ArtRelay.BURST + 10; i++) { o2.t += 100; r2.notified(77, 0, 0, nowPlaying("b", jpeg(1000, 100 + i))); }
        check("burst limited", o2.sent.size() == ArtRelay.BURST);
        o2.t += ArtRelay.BURST_MS;
        r2.notified(77, 0, 0, nowPlaying("b", jpeg(1000, 7)));
        check("a minute later: sent", o2.sent.size() == ArtRelay.BURST + 1);

        // a cover named by path: read (not too often), checked to be an image
        File dir = new File(System.getProperty("java.io.tmpdir"), "ap-artrelay-" + System.nanoTime());
        dir.mkdirs();
        File img = new File(dir, "cover.jpg"), txt = new File(dir, "notes.txt");
        write(img, jpeg(5000, 8));
        write(txt, "not an image at all, long enough to pass the minimum size check of one hundred and twenty eight bytes......".getBytes());
        Fake o3 = new Fake();
        ArtRelay r3 = new ArtRelay(o3);
        check("path: cover read and sent", r3.notified(80, 0, 0, pathMsg(img.getPath())) && o3.sent.size() == 1);
        r3.notified(80, 0, 0, pathMsg(img.getPath()));
        check("path again at once: not read again", o3.reads == 1);
        check("a text file named: not sent", !r3.notified(81, 0, 0, pathMsg(txt.getPath())) && o3.sent.size() == 1);
        check("a missing file named: nothing", !r3.notified(82, 0, 0, pathMsg(dir.getPath() + "/missing.jpg")));
        check("path in the log", o3.allLogs().contains(img.getPath()));
        img.delete(); txt.delete(); dir.delete();

        // a message of another class: logged once, never throws
        Fake o4 = new Fake();
        ArtRelay r4 = new ArtRelay(o4);
        check("wrong class: false", !r4.notified(1, 0, 0, "not a message"));
        r4.notified(1, 0, 0, Integer.valueOf(3));
        check("wrong class: logged once", o4.logs.size() == 1 && o4.logs.get(0).contains("can't read"));

        System.out.println("album art hook tests: " + checks + " checks, " + fails + " failed");
        System.exit(fails == 0 ? 0 : 1);
    }

    static Iap2NotiMsg pathMsg(String path) {
        Iap2NotiMsg m = TestMsgs.msg();
        TestMsgs.add(TestMsgs.top(m), 3, 5, new String[] { path });
        return m;
    }

    static void write(File f, byte[] b) throws Exception {
        FileOutputStream o = new FileOutputStream(f);
        o.write(b);
        o.close();
    }
}
