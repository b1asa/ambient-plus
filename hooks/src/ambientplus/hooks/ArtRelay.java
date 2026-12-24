package ambientplus.hooks;

import java.util.HashSet;
import java.util.Set;
import java.util.zip.CRC32;

/**
 * What a hook does with a cover, on the hook's own thread: hands each new one to the Ambient+ app once. For CarPlay it
 * also finds the cover in DiPO's iAP2 notifications, and logs each kind of notification once, so the car's own log
 * shows how the cover arrives. Plain Java (the Android parts are behind Out), tested off the car.
 */
final class ArtRelay {
    /** The outside world. */
    interface Out {
        /** hands a cover to the Ambient+ app; false if it couldn't */
        boolean send(byte[] art);
        /** tells the app there's no cover; false if it couldn't */
        boolean clear();
        void log(String m);
        /** a file's bytes, if it's a regular file of min..max bytes; else null */
        byte[] read(String path, int min, int max);
        /** ms, monotonic */
        long now();
    }

    /** covers above this aren't passed on (a binder call carries the bytes; CarPlay covers are far smaller) */
    static final int MAX_ART = 512 * 1024;
    /** kinds of notification logged, per process */
    static final int MAX_SHAPES = 40;
    /** at most BURST covers in BURST_MS */
    static final int BURST = 20;
    static final long BURST_MS = 60000;
    /** a path named again this soon isn't read again */
    static final long PATH_MS = 2000;

    private final ArtScan scan = new ArtScan();
    private final Out out;
    private final Set<String> sigs = new HashSet<String>();
    private boolean unreadable, shapesFull;
    private long lastCrc = -1;
    private int lastLen = -1;
    /** a cover of ours is there */
    boolean haveArt;
    private final long[] sentAt = new long[BURST];
    private int sentPos, sendFails, bigSkipped;
    private String lastPath;
    private long lastPathAt;
    int covers;

    ArtRelay(Out out) {
        this.out = out;
    }

    /** One of DiPO's iAP2 notifications (what, arg1, arg2, message). True if it held a cover. Never throws. */
    boolean notified(int what, int a1, int a2, Object msg) {
        ArtScan.Found f;
        try {
            f = scan.scan(msg);
        } catch (Throwable t) {
            if (!unreadable) {
                unreadable = true;
                out.log("can't read these iAP2 notifications (" + (msg == null ? "null" : msg.getClass().getName()) + ": " + t
                        + "): no album art from CarPlay");
            }
            return false;
        }
        if (f == null) return false;
        String sig = what + ":" + a1 + ":" + f.sig;
        boolean newKind = !sigs.contains(sig);
        if (newKind && sigs.size() < MAX_SHAPES) {
            sigs.add(sig);
            out.log("notification " + what + " (" + a1 + ", " + a2 + "), " + f.items + " items:" + f.shape);
        } else if (newKind && !shapesFull) {
            shapesFull = true;
            out.log("more kinds of notification than " + MAX_SHAPES + ": no more logged");
        }
        byte[] art = f.image;
        String from = art != null ? "notification " + what + " item " + f.imageItem : null;
        if (art == null && f.path != null) {
            long now = out.now();
            if (!f.path.equals(lastPath) || now - lastPathAt >= PATH_MS) {
                lastPath = f.path;
                lastPathAt = now;
                byte[] b = out.read(f.path, ArtScan.MIN_IMAGE, MAX_ART);
                if (ArtScan.imageKind(b) != null) {
                    art = b;
                    from = "file " + f.path + " (notification " + what + ")";
                }
            }
        }
        if (art == null) return false;
        cover(art, from);
        return true;
    }

    /** A cover (JPEG or PNG): handed over unless it's the one that is there. from: where it was found, for the log. */
    void cover(byte[] art, String from) {
        if (art.length > MAX_ART) {
            if (bigSkipped++ % 20 == 0) out.log("a cover of " + art.length + " bytes is over " + MAX_ART + ": not used");
            return;
        }
        CRC32 c = new CRC32();
        c.update(art);
        long crc = c.getValue();
        if (crc == lastCrc && art.length == lastLen && haveArt) return;   // the same cover again
        long now = out.now();
        long oldest = sentAt[sentPos];
        if (oldest != 0 && now - oldest < BURST_MS) {
            if (sendFails++ % 20 == 0) out.log("more than " + BURST + " covers in a minute: some skipped");
            return;
        }
        if (!out.send(art)) {
            if (sendFails++ % 50 == 0) out.log("couldn't hand a cover to the Ambient+ app (is it installed and on?)");
            return;
        }
        sentAt[sentPos] = now == 0 ? 1 : now;
        sentPos = (sentPos + 1) % BURST;
        lastCrc = crc;
        lastLen = art.length;
        haveArt = true;
        if (covers++ < 3 || covers % 50 == 0) out.log("cover " + covers + ": " + ArtScan.imageKind(art) + ", " + art.length + " bytes, from " + from);
    }

    /** The phone's session ended, or album art was turned off: no cover. */
    void clear(String why) {
        if (!haveArt) return;
        if (out.clear()) {
            haveArt = false;
            lastCrc = -1;
            lastLen = -1;
            out.log("cover cleared: " + why);
        }
    }
}
