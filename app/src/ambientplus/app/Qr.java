// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

/**
 * A QR code (ISO/IEC 18004) for the lamp check's summary, so a phone can read it off the screen: byte mode,
 * error-correction level L, versions 1 to 25, the mask with the lowest penalty. Plain Java, tested on the Mac.
 */
final class Qr {
    /** level L, per version: error-correction bytes in each block, and the number of blocks */
    private static final int[] ECC_LEN = {0, 7, 10, 15, 20, 26, 18, 20, 24, 30, 18, 20, 24, 26, 30, 22, 24, 28, 30, 28,
            28, 28, 28, 30, 30, 26};
    private static final int[] BLOCKS = {0, 1, 1, 1, 1, 1, 2, 2, 2, 2, 4, 4, 4, 4, 4, 6, 6, 6, 6, 7, 8, 8, 9, 9, 10, 12};
    static final int MAX_VERSION = 25;

    private static final int[] EXP = new int[512], LOG = new int[256];

    static {
        int v = 1;
        for (int i = 0; i < 255; i++) {
            EXP[i] = v;
            LOG[v] = i;
            v <<= 1;
            if (v > 255) v ^= 0x11D;
        }
        for (int i = 255; i < 512; i++) EXP[i] = EXP[i - 255];
    }

    final int version, size;
    private final boolean[][] grid, reserved;

    private Qr(int version) {
        this.version = version;
        size = 4 * version + 17;
        grid = new boolean[size][size];
        reserved = new boolean[size][size];
    }

    boolean dark(int x, int y) {
        return grid[y][x];
    }

    /** the code for these bytes; IllegalArgumentException when they don't fit in version 25 */
    static Qr encode(byte[] data) {
        int v = 1;
        while (v <= MAX_VERSION && bitsNeeded(data.length, v) > dataBytes(v) * 8) v++;
        if (v > MAX_VERSION) throw new IllegalArgumentException("too long for a QR code: " + data.length + " bytes");
        Qr q = new Qr(v);
        q.drawPatterns();
        q.place(q.withEcc(q.dataCodewords(data)));
        int best = 0, bestScore = Integer.MAX_VALUE;
        for (int m = 0; m < 8; m++) {
            q.mask(m);
            q.drawFormat(m);
            int s = q.penalty();
            if (s < bestScore) { bestScore = s; best = m; }
            q.mask(m);                                    // a mask applied twice is undone
        }
        q.mask(best);
        q.drawFormat(best);
        return q;
    }

    private static int bitsNeeded(int len, int v) {
        return 4 + (v < 10 ? 8 : 16) + 8 * len;
    }

    /** modules left for data and error correction once the patterns are drawn */
    private static int rawModules(int v) {
        int m = (16 * v + 128) * v + 64;
        if (v >= 2) {
            int a = v / 7 + 2;
            m -= (25 * a - 10) * a - 55;
            if (v >= 7) m -= 36;
        }
        return m;
    }

    private static int dataBytes(int v) {
        return rawModules(v) / 8 - ECC_LEN[v] * BLOCKS[v];
    }

    // ---- data

    private byte[] dataCodewords(byte[] data) {
        int cap = dataBytes(version);
        byte[] out = new byte[cap];
        int[] bit = {0};
        put(out, bit, 0x4, 4);                               // byte mode
        put(out, bit, data.length, version < 10 ? 8 : 16);
        for (byte b : data) put(out, bit, b & 0xFF, 8);
        bit[0] += Math.min(4, cap * 8 - bit[0]);             // terminator
        bit[0] = (bit[0] + 7) / 8 * 8;
        for (int i = bit[0] / 8, k = 0; i < cap; i++, k++) out[i] = (byte) (k % 2 == 0 ? 0xEC : 0x11);
        return out;
    }

    private static void put(byte[] out, int[] bit, int value, int count) {
        for (int i = count - 1; i >= 0; i--, bit[0]++)
            if ((value >> i & 1) != 0) out[bit[0] >> 3] |= (byte) (0x80 >> (bit[0] & 7));
    }

    private static int mul(int a, int b) {
        return a == 0 || b == 0 ? 0 : EXP[LOG[a] + LOG[b]];
    }

    /** the data split into blocks, each followed by its Reed-Solomon bytes, interleaved as the standard lays them */
    private byte[] withEcc(byte[] data) {
        int ecc = ECC_LEN[version], blocks = BLOCKS[version], total = rawModules(version) / 8;
        int longBlocks = total % blocks, shortLen = total / blocks - ecc;
        int[] gen = generator(ecc);
        byte[][] dataPart = new byte[blocks][], eccPart = new byte[blocks][];
        for (int b = 0, at = 0; b < blocks; b++) {
            int len = shortLen + (b >= blocks - longBlocks ? 1 : 0);
            dataPart[b] = new byte[len];
            System.arraycopy(data, at, dataPart[b], 0, len);
            at += len;
            eccPart[b] = remainder(dataPart[b], gen);
        }
        byte[] out = new byte[total];
        int k = 0;
        for (int i = 0; i <= shortLen; i++)
            for (int b = 0; b < blocks; b++) if (i < dataPart[b].length) out[k++] = dataPart[b][i];
        for (int i = 0; i < ecc; i++)
            for (int b = 0; b < blocks; b++) out[k++] = eccPart[b][i];
        return out;
    }

    /** (x - a^0)(x - a^1)...(x - a^(n-1)), highest power first */
    private static int[] generator(int n) {
        int[] g = {1};
        for (int i = 0; i < n; i++) {
            int[] next = new int[g.length + 1];
            for (int j = 0; j < g.length; j++) {
                next[j] ^= g[j];
                next[j + 1] ^= mul(g[j], EXP[i]);
            }
            g = next;
        }
        return g;
    }

    private static byte[] remainder(byte[] msg, int[] gen) {
        int n = gen.length - 1;
        int[] work = new int[msg.length + n];
        for (int i = 0; i < msg.length; i++) work[i] = msg[i] & 0xFF;
        for (int i = 0; i < msg.length; i++) {
            int f = work[i];
            if (f != 0) for (int j = 1; j <= n; j++) work[i + j] ^= mul(gen[j], f);
        }
        byte[] r = new byte[n];
        for (int j = 0; j < n; j++) r[j] = (byte) work[msg.length + j];
        return r;
    }

    // ---- the symbol

    private void fix(int x, int y, boolean on) {
        grid[y][x] = on;
        reserved[y][x] = true;
    }

    private void drawPatterns() {
        for (int i = 0; i < size; i++) {
            fix(6, i, i % 2 == 0);
            fix(i, 6, i % 2 == 0);
        }
        finder(3, 3);
        finder(size - 4, 3);
        finder(3, size - 4);
        int[] at = alignmentCentres();
        for (int a = 0; a < at.length; a++)
            for (int b = 0; b < at.length; b++) {
                boolean corner = (a == 0 && b == 0) || (a == 0 && b == at.length - 1) || (a == at.length - 1 && b == 0);
                if (!corner) alignment(at[a], at[b]);
            }
        drawFormat(0);                                       // reserves the format areas; redrawn per mask
        if (version >= 7) {
            int rem = version;
            for (int i = 0; i < 12; i++) rem = (rem << 1) ^ ((rem >> 11) * 0x1F25);
            int bits = version << 12 | rem;
            for (int i = 0; i < 18; i++) {
                boolean on = (bits >> i & 1) != 0;
                int a = size - 11 + i % 3, b = i / 3;
                fix(a, b, on);
                fix(b, a, on);
            }
        }
    }

    private void finder(int cx, int cy) {
        for (int dy = -4; dy <= 4; dy++)
            for (int dx = -4; dx <= 4; dx++) {
                int x = cx + dx, y = cy + dy, ring = Math.max(Math.abs(dx), Math.abs(dy));
                if (x >= 0 && y >= 0 && x < size && y < size) fix(x, y, ring != 2 && ring != 4);
            }
    }

    private void alignment(int cx, int cy) {
        for (int dy = -2; dy <= 2; dy++)
            for (int dx = -2; dx <= 2; dx++) fix(cx + dx, cy + dy, Math.max(Math.abs(dx), Math.abs(dy)) != 1);
    }

    private int[] alignmentCentres() {
        if (version == 1) return new int[0];
        int count = version / 7 + 2;
        int step = (version * 4 + count * 2 + 1) / (count * 2 - 2) * 2;
        int[] at = new int[count];
        at[0] = 6;
        for (int i = count - 1, pos = size - 7; i >= 1; i--, pos -= step) at[i] = pos;
        return at;
    }

    /** the 15 format bits (level L and the mask) in both copies, and the dark module */
    private void drawFormat(int mask) {
        int data = 1 << 3 | mask, rem = data;
        for (int i = 0; i < 10; i++) rem = (rem << 1) ^ ((rem >> 9) * 0x537);
        int bits = (data << 10 | rem) ^ 0x5412;
        for (int i = 0; i <= 5; i++) fix(8, i, bit(bits, i));
        fix(8, 7, bit(bits, 6));
        fix(8, 8, bit(bits, 7));
        fix(7, 8, bit(bits, 8));
        for (int i = 9; i < 15; i++) fix(14 - i, 8, bit(bits, i));
        for (int i = 0; i < 8; i++) fix(size - 1 - i, 8, bit(bits, i));
        for (int i = 8; i < 15; i++) fix(8, size - 15 + i, bit(bits, i));
        fix(8, size - 8, true);
    }

    private static boolean bit(int v, int i) {
        return (v >> i & 1) != 0;
    }

    /** the codewords in two-module columns, right to left, up and down in turn, round the patterns */
    private void place(byte[] words) {
        int i = 0, total = words.length * 8;
        for (int right = size - 1; right >= 1; right -= 2) {
            if (right == 6) right = 5;
            boolean up = ((right + 1) & 2) == 0;
            for (int k = 0; k < size; k++) {
                int y = up ? size - 1 - k : k;
                for (int j = 0; j < 2; j++) {
                    int x = right - j;
                    if (reserved[y][x]) continue;
                    if (i < total) grid[y][x] = (words[i >> 3] >> (7 - (i & 7)) & 1) != 0;
                    i++;
                }
            }
        }
    }

    private void mask(int m) {
        for (int y = 0; y < size; y++)
            for (int x = 0; x < size; x++) {
                if (reserved[y][x]) continue;
                boolean flip;
                switch (m) {
                    case 0: flip = (x + y) % 2 == 0; break;
                    case 1: flip = y % 2 == 0; break;
                    case 2: flip = x % 3 == 0; break;
                    case 3: flip = (x + y) % 3 == 0; break;
                    case 4: flip = (x / 3 + y / 2) % 2 == 0; break;
                    case 5: flip = x * y % 2 + x * y % 3 == 0; break;
                    case 6: flip = (x * y % 2 + x * y % 3) % 2 == 0; break;
                    default: flip = ((x + y) % 2 + x * y % 3) % 2 == 0; break;
                }
                if (flip) grid[y][x] = !grid[y][x];
            }
    }

    private boolean at(boolean rows, int line, int k) {
        return rows ? grid[line][k] : grid[k][line];
    }

    /** the standard's penalty: long runs, 2x2 blocks, finder-like patterns, and the dark share away from half */
    private int penalty() {
        int score = 0, darkCount = 0;
        for (int pass = 0; pass < 2; pass++) {
            boolean rows = pass == 0;
            for (int line = 0; line < size; line++) {
                int run = 1;
                for (int k = 1; k <= size; k++) {
                    if (k < size && at(rows, line, k) == at(rows, line, k - 1)) { run++; continue; }
                    if (run >= 5) score += 3 + run - 5;
                    run = 1;
                }
                for (int k = 0; k + 11 <= size; k++) {
                    if (finderLike(rows, line, k, false) || finderLike(rows, line, k, true)) score += 40;
                }
            }
        }
        for (int y = 0; y < size; y++)
            for (int x = 0; x < size; x++) {
                if (grid[y][x]) darkCount++;
                if (x + 1 < size && y + 1 < size && grid[y][x] == grid[y][x + 1] && grid[y][x] == grid[y + 1][x]
                        && grid[y][x] == grid[y + 1][x + 1]) score += 3;
            }
        int percent = darkCount * 100 / (size * size);
        return score + Math.abs(percent - 50) / 5 * 10;
    }

    /** 1:1:3:1:1 dark-light-dark-light-dark with four light modules after it (or before, reversed) */
    private boolean finderLike(boolean rows, int line, int k, boolean lightFirst) {
        int[] want = lightFirst ? new int[] {0, 0, 0, 0, 1, 0, 1, 1, 1, 0, 1} : new int[] {1, 0, 1, 1, 1, 0, 1, 0, 0, 0, 0};
        for (int i = 0; i < 11; i++) if (at(rows, line, k + i) != (want[i] == 1)) return false;
        return true;
    }
}
