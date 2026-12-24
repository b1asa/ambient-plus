package ambientplus.app;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.Locale;

/**
 * The covers handed to this app, in files/nowplaying. ambientd reads "art" (JPEG or PNG) and "info" (source=): the cover
 * to light by. Beside them, one cover is kept for each of two places music comes from: "phone" (CarPlay or Android
 * Auto) and "player" (any other player on the head unit). The newest cover is the one shown; when its place has none
 * any more, the other's comes back. A cover that looks like the one shown (the same song, told twice) changes nothing.
 * Each file is written beside its place and renamed over it, so ambientd never sees half of one; "art" is removed when
 * there's no cover. Plain Java, tested off the car (NowPlayingProvider is the Android side).
 */
final class ArtStore {
    static final String CARPLAY = "carplay", ANDROID_AUTO = "androidauto", PLAYER = "player";
    static final int MIN = 128, MAX = 512 * 1024;

    /** do two covers show the same picture? */
    interface Look {
        boolean same(byte[] a, byte[] b);
    }

    final File dir;
    private final Look look;

    ArtStore(File dir, Look look) {
        this.dir = dir;
        this.look = look;
    }

    static boolean known(String source) {
        return CARPLAY.equals(source) || ANDROID_AUTO.equals(source) || PLAYER.equals(source);
    }

    private static String place(String source) {
        return PLAYER.equals(source) ? "player" : "phone";
    }

    /** a cover: false (and nothing changed) unless the source is known and it's a JPEG or PNG of MIN..MAX bytes */
    boolean put(byte[] art, String source) {
        if (!known(source) || art == null || art.length < MIN || art.length > MAX || !image(art)) return false;
        if (!dir.isDirectory() && !dir.mkdirs()) return false;
        String place = place(source), shown = source("info");
        if (!write(place + ".info", info(source)) || !write(place, art)) return false;
        if (known(shown) && !place(shown).equals(place)) {
            byte[] now = read("art");
            if (now != null && look.same(now, art)) return true;
        }
        return write("info", info(source)) && write("art", art);
    }

    /** this source has no cover any more */
    boolean clear(String source) {
        if (!known(source)) return false;
        String place = place(source), shown = source("info");
        boolean ok = true;
        String kept = source(place + ".info");
        if (kept == null || kept.equals(source)) ok = delete(place) & delete(place + ".info");   // not the other phone link's
        if (shown != null && !shown.equals(source)) return ok;
        String other = place.equals("phone") ? "player" : "phone", from = source(other + ".info");
        byte[] art = known(from) ? read(other) : null;
        if (art != null) return write("info", info(from)) && write("art", art) && ok;
        return delete("art") & delete("info") & ok;
    }

    static boolean image(byte[] b) {
        if (b.length >= 3 && (b[0] & 0xff) == 0xff && (b[1] & 0xff) == 0xd8 && (b[2] & 0xff) == 0xff) return true;
        return b.length >= 8 && (b[0] & 0xff) == 0x89 && b[1] == 'P' && b[2] == 'N' && b[3] == 'G'
                && b[4] == 0x0d && b[5] == 0x0a && b[6] == 0x1a && b[7] == 0x0a;
    }

    private static byte[] info(String source) {
        return ("source=" + source + "\n").getBytes();
    }

    /** the source an info file names; null if there's none */
    private String source(String name) {
        byte[] b = read(name);
        if (b == null) return null;
        String s = new String(b).trim().toLowerCase(Locale.ROOT);
        return s.startsWith("source=") ? s.substring(7) : null;
    }

    /** a file of ours, whole; null if it isn't there or is too big */
    private byte[] read(String name) {
        File f = new File(dir, name);
        long n = f.length();
        if (n <= 0 || n > MAX) return null;
        byte[] b = new byte[(int) n];
        try {
            InputStream in = new FileInputStream(f);
            try {
                int off = 0, k;
                while (off < b.length && (k = in.read(b, off, b.length - off)) > 0) off += k;
                return off == b.length ? b : null;
            } finally {
                in.close();
            }
        } catch (IOException e) {
            return null;
        }
    }

    private boolean delete(String name) {
        File f = new File(dir, name);
        return !f.exists() || f.delete();
    }

    private boolean write(String name, byte[] data) {
        File tmp = new File(dir, "." + name + ".tmp"), dst = new File(dir, name);
        try {
            FileOutputStream o = new FileOutputStream(tmp);
            try {
                o.write(data);
                o.getFD().sync();
            } finally {
                o.close();
            }
            if (tmp.renameTo(dst)) return true;
        } catch (IOException e) {
            // below
        }
        tmp.delete();
        return false;
    }
}
