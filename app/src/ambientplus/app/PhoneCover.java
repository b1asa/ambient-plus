// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import java.util.zip.CRC32;

/**
 * The cover of one phone link (CarPlay or Android Auto) as the car announces it (PhoneArt): a new one is handed over at
 * once, the same one again is not, and it's taken back a while after a song without one or after the phone is gone, so
 * that nothing flickers between songs. Times in ms. Plain Java, tested off the car.
 */
final class PhoneCover {
    interface Out {
        /** hands over a cover (JPEG or PNG); false if it couldn't */
        boolean send(byte[] art);
        /** takes ours back; false if it couldn't */
        boolean clear();
        void log(String line);
    }

    /** a song without a cover: ours goes after this, unless one comes */
    static final long NONE = 5000;
    /** the phone is gone, or nothing is loaded in its player */
    static final long GONE = 10000;
    /** what failed is tried again this often, RETRIES times */
    static final long RETRY = 10000;
    static final int RETRIES = 5;
    /** at most BURST covers in BURST_MS; the newest one waits its turn */
    static final int BURST = 20;
    static final long BURST_MS = 60000;

    private final Out out;
    private byte[] next;
    private long nextCrc, oursCrc, clearAt = -1, retryAt;
    private boolean ours;
    private int failed, sent, tooBig;
    private final long[] sentAt = new long[BURST];

    /** left: a cover of this link may be there from before this one started */
    PhoneCover(Out out, boolean left) {
        this.out = out;
        ours = left;
        oursCrc = -1;
    }

    /** the song's cover; anything that isn't a picture we can use means it has none */
    void song(long now, byte[] art) {
        if (art != null && art.length > ArtStore.MAX && tooBig++ % 20 == 0)
            out.log("a cover of " + art.length + " bytes is over " + ArtStore.MAX + ": not used");
        if (art == null || art.length < ArtStore.MIN || art.length > ArtStore.MAX || !ArtStore.image(art)) {
            away(now + NONE);
            return;
        }
        CRC32 c = new CRC32();
        c.update(art);
        long crc = c.getValue();
        clearAt = -1;
        if (next != null ? crc == nextCrc : ours && crc == oursCrc) return;      // told again
        failed = 0;
        retryAt = 0;
        if (ours && crc == oursCrc) {       // back to the one that shows, before the other got its turn
            next = null;
            return;
        }
        next = art;
        nextCrc = crc;
    }

    /** the phone is gone, or its player holds no song */
    void gone(long now) {
        away(now + GONE);
    }

    /** the other phone link's cover took this one's place in the store: nothing of ours is there to take back or to keep */
    void replaced() {
        ours = false;
        clearAt = -1;
    }

    private void away(long at) {
        next = null;
        failed = 0;
        retryAt = 0;
        if (ours && (clearAt < 0 || at < clearAt)) clearAt = at;
    }

    /** does what is due; the ms until there is more to do, or -1 when only news can change anything */
    long tick(long now) {
        if (next == null && clearAt < 0 || failed > RETRIES) return -1;
        long due = retryAt;
        if (next == null) due = Math.max(due, clearAt);
        else if (sent >= BURST) due = Math.max(due, sentAt[sent % BURST] + BURST_MS);
        if (now < due) return due - now;
        boolean cover = next != null;
        if (cover ? out.send(next) : out.clear()) {
            ours = cover;
            if (cover) {
                if (sent < 3 || sent % 50 == 0) out.log("cover " + (sent + 1) + ": " + next.length + " bytes");
                sentAt[sent++ % BURST] = now;
                oursCrc = nextCrc;
            }
            next = null;
            clearAt = -1;
            failed = 0;
            retryAt = 0;
            return -1;
        }
        if (failed++ == 0) out.log(cover ? "couldn't store a cover: trying again" : "couldn't remove a cover: trying again");
        retryAt = now + RETRY;
        return failed > RETRIES ? -1 : RETRY;
    }
}
