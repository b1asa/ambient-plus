// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import android.graphics.Bitmap;
import android.graphics.BitmapFactory;

/**
 * Whether two covers show the same picture, whatever their sizes and compression: each is averaged down to SIDE x SIDE
 * squares, and the squares are compared. The averaging and comparing are plain Java, tested off the car.
 */
final class CoverLook implements ArtStore.Look {
    static final int SIDE = 16, MAX_DIM = 4096;
    /** same: the squares differ by at most MEAN on average and MOST anywhere (0 to 255, per red, green or blue) */
    static final int MEAN = 8, MOST = 48;

    @Override
    public boolean same(byte[] a, byte[] b) {
        int[] x = squares(a), y = x == null ? null : squares(b);
        return y != null && alike(x, y);
    }

    static boolean alike(int[] x, int[] y) {
        long sum = 0;
        for (int i = 0; i < x.length; i++) {
            int d = Math.abs(x[i] - y[i]);
            if (d > MOST) return false;
            sum += d;
        }
        return sum <= (long) MEAN * x.length;
    }

    /** red, green and blue of each square, averaged; null for a picture smaller than the squares */
    static int[] average(int[] argb, int w, int h) {
        if (w < SIDE || h < SIDE) return null;
        int[] out = new int[SIDE * SIDE * 3];
        for (int sy = 0; sy < SIDE; sy++) {
            for (int sx = 0; sx < SIDE; sx++) {
                int x0 = sx * w / SIDE, x1 = (sx + 1) * w / SIDE, y0 = sy * h / SIDE, y1 = (sy + 1) * h / SIDE;
                long r = 0, g = 0, b = 0;
                for (int y = y0; y < y1; y++) {
                    for (int x = x0; x < x1; x++) {
                        int p = argb[y * w + x];
                        r += p >> 16 & 255;
                        g += p >> 8 & 255;
                        b += p & 255;
                    }
                }
                int n = (x1 - x0) * (y1 - y0), at = (sy * SIDE + sx) * 3;
                out[at] = (int) (r / n);
                out[at + 1] = (int) (g / n);
                out[at + 2] = (int) (b / n);
            }
        }
        return out;
    }

    private static int[] squares(byte[] file) {
        try {
            BitmapFactory.Options o = new BitmapFactory.Options();
            o.inJustDecodeBounds = true;
            BitmapFactory.decodeByteArray(file, 0, file.length, o);
            int w = o.outWidth, h = o.outHeight;
            if (w < SIDE || h < SIDE || w > MAX_DIM || h > MAX_DIM) return null;
            o.inJustDecodeBounds = false;
            o.inPreferredConfig = Bitmap.Config.ARGB_8888;
            o.inSampleSize = 1;
            while (Math.min(w, h) / (o.inSampleSize * 2) >= SIDE * 6) o.inSampleSize *= 2;   // small, but no squares lost
            Bitmap b = BitmapFactory.decodeByteArray(file, 0, file.length, o);
            if (b == null) return null;
            w = b.getWidth();
            h = b.getHeight();
            int[] px = new int[w * h];
            b.getPixels(px, 0, w, 0, 0, w, h);
            b.recycle();
            return average(px, w, h);
        } catch (Throwable t) {   // damaged, or no memory for it: not known to be the same
            return null;
        }
    }
}
