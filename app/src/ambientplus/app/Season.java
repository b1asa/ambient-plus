// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import java.util.Calendar;

/**
 * When Christmas is offered: by itself from 1 December to 6 January, and the rest of the year once it has been
 * unpacked by hand (five quick taps on the name "Ambient+" at the top of the rail; five more pack it away). While it's
 * the mode in use it's always offered, so the page and the light never disagree. Nothing switches it on by itself.
 * Plain Java: AppLogicTest runs it.
 */
final class Season {
    static final String MODE = "christmas";
    static final int TAPS = 5;
    static final long TAP_WINDOW_MS = 3000;

    private long[] taps = new long[TAPS];
    private int next;

    /** 1 December to 6 January, by the head unit's own date */
    static boolean open(Calendar day) {
        int month = day.get(Calendar.MONTH), d = day.get(Calendar.DAY_OF_MONTH);
        return month == Calendar.DECEMBER || (month == Calendar.JANUARY && d <= 6);
    }

    static boolean offered(Calendar day, boolean unpacked, String modeInUse) {
        return open(day) || unpacked || MODE.equals(modeInUse);
    }

    /** one tap at t (ms); true when it's the fifth within three seconds, and the count starts over */
    boolean tap(long t) {
        taps[next] = t;
        next = (next + 1) % TAPS;
        long first = taps[next];            // the oldest of the last five; 0 until there have been five
        if (first == 0 || t - first > TAP_WINDOW_MS) return false;
        taps = new long[TAPS];
        return true;
    }
}
