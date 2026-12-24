// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import java.util.zip.CRC32;

/**
 * Follows the head unit's current player as Android tells it (PlayerArt): once its song has settled, its cover is handed
 * over; when it stops, or its song has no cover, the cover is taken back. Times in ms. Plain Java, tested off the car.
 */
final class PlayerCover {
    interface Out {
        /** hands over a cover (JPEG); false if it couldn't */
        boolean send(byte[] jpeg);
        /** takes ours back; false if it couldn't */
        boolean clear();
        void log(String line);
    }

    /** a song's texts, cover and state come one by one: wait until nothing has changed for this long */
    static final long SETTLE = 1500;
    /** paused, stopped or without a cover for this long: ours goes (a skip passes through this) */
    static final long GONE = 3000;
    /** a hand-over that failed is tried again this often, RETRIES times */
    static final long RETRY = 10000;
    static final int RETRIES = 5;

    private final Out out;
    private boolean playing = true;
    private byte[] cover;
    private long coverCrc, changed, retryAt;
    private boolean ours;
    private long oursCrc;
    private int failed, sent;

    PlayerCover(Out out) {
        this.out = out;
    }

    /** another player, or none: nothing is known about it yet */
    void player(long now) {
        cover = null;
        playing = true;
        touch(now);
    }

    /** Android's playback state: 1 stopped, 2 paused, 9 failed; 0 is a player that doesn't say, taken as playing */
    void state(long now, int state) {
        boolean p = state != 1 && state != 2 && state != 9;
        if (p == playing) return;
        playing = p;
        touch(now);
    }

    /** the song's cover as a JPEG, or null without one */
    void song(long now, byte[] jpeg) {
        long crc = 0;
        if (jpeg != null) {
            CRC32 c = new CRC32();
            c.update(jpeg);
            crc = c.getValue();
        }
        if ((jpeg == null) == (cover == null) && crc == coverCrc) return;   // told again
        cover = jpeg;
        coverCrc = crc;
        touch(now);
    }

    private void touch(long now) {
        changed = now;
        failed = 0;
        retryAt = 0;
    }

    /** does what is due; the ms until there is more to do, or -1 when only news can change anything */
    long tick(long now) {
        boolean want = playing && cover != null;
        if (want ? ours && oursCrc == coverCrc : !ours) return -1;
        if (failed > RETRIES) return -1;
        long due = Math.max(changed + (want ? SETTLE : GONE), retryAt);
        if (now < due) return due - now;
        if (want ? out.send(cover) : out.clear()) {
            ours = want;
            oursCrc = coverCrc;
            failed = 0;
            if (want && (sent++ < 3 || sent % 50 == 0)) out.log("cover " + sent + ": " + cover.length + " bytes");
            return -1;
        }
        if (failed++ == 0) out.log("couldn't reach the Ambient+ app: trying again");
        retryAt = now + RETRY;
        return failed > RETRIES ? -1 : RETRY;
    }

    /** the helper is ending: ours goes now */
    void end() {
        if (ours && out.clear()) ours = false;
    }
}
