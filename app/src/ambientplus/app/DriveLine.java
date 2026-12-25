// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import java.util.Arrays;

/**
 * The points of a drive's line: every reading while they fit, then the lowest and the highest of every 2, 4, 8...
 * seconds. The stretches count from the start of the drive, so a point stays as it was drawn while the drive goes on,
 * peaks and all: a longer drive only leaves out readings between a stretch's two. Plain Java: AppLogicTest runs it.
 */
final class DriveLine {
    interface Readings {
        /** the i-th reading, NaN for none */
        double at(int i);
    }

    /** seconds without a reading that break the line */
    private static final int GAP = 30;

    /** the points: which reading it is, and whether the line starts anew there */
    int[] row = new int[256];
    boolean[] fresh = new boolean[256];
    int n;

    /** seconds in a stretch, for a drive this long in at most that many */
    static long stretch(long length, int most) {
        long s = 1;
        while (length / s >= most) s *= 2;
        return s;
    }

    /** rows of them, each at its time in seconds, rising */
    void fill(long[] time, Readings v, int rows, int most) {
        n = 0;
        if (rows < 1) return;
        long s = stretch(time[rows - 1] - time[0], most);
        int low = -1, high = -1, last = -1;
        boolean gap = true;
        for (int i = 0; i < rows; i++) {
            double now = v.at(i);
            if (Double.isNaN(now)) continue;
            boolean broken = last >= 0 && time[i] - time[last] > GAP;
            if (last >= 0 && (broken || (time[i] - time[0]) / s != (time[last] - time[0]) / s)) {
                put(low, high, gap);
                gap = broken;
                low = high = -1;
            }
            if (low < 0 || now < v.at(low)) low = i;
            if (high < 0 || now > v.at(high)) high = i;
            last = i;
        }
        if (last >= 0) put(low, high, gap);
    }

    private void put(int a, int b, boolean gap) {
        if (n + 2 > row.length) {
            row = Arrays.copyOf(row, n * 2);
            fresh = Arrays.copyOf(fresh, n * 2);
        }
        row[n] = Math.min(a, b);
        fresh[n++] = gap;
        if (a == b) return;
        row[n] = Math.max(a, b);
        fresh[n++] = false;
    }
}
