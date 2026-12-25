// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.DashPathEffect;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Shader;
import android.view.View;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileReader;
import java.io.IOException;
import java.text.SimpleDateFormat;
import java.util.Arrays;
import java.util.Date;
import java.util.Locale;

/**
 * The current drive on a gauge page: the reading over time, each stretch drawn in the colour the light had (or would
 * have had with the colours and range set now). The daemon records the drive in any mode (drive_0.csv): header lines
 * "# drive ... START", rows "epoch km/h kW trip avg" (trip and avg in mi/kWh; "-" for none). New rows arrive live.
 * A stretch of the line (DriveLine) every 2 dp is as fine as its 3 dp can show.
 */
final class DriveGraph extends View {
    static final File FILE = new File(Store.PUBLIC, "drive_0.csv");
    private static final double MI = 1.609344;

    private final Dial dial;
    private final boolean km, trip;
    private final float d, sp;
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF box = new RectF();
    private int low, high;
    private int[] colours;
    private Shader light;                            // the light's colours over the range, from one height to the other
    private float lightFrom, lightTo;
    private final DriveLine line = new DriveLine();
    private final DriveLine.Readings readings = new DriveLine.Readings() {
        @Override public double at(int i) { return value(i); }
    };
    private float[] pieces = new float[0];           // of the line: x1 y1 x2 y2 each
    private long start;
    private long[] time = new long[256];
    private double[][] cols = new double[4][256];     // km/h, kW, trip, average
    private int n;

    DriveGraph(Context c, Dial dial, boolean km, boolean trip, int low, int high, int[] colours) {
        super(c);
        this.dial = dial;
        this.km = km;
        this.trip = trip;
        this.low = low;
        this.high = high;
        this.colours = colours;
        d = c.getResources().getDisplayMetrics().density;
        sp = c.getResources().getDisplayMetrics().scaledDensity;
        setContentDescription("Current drive");
    }

    void setRange(int low, int high) {
        this.low = low;
        this.high = high;
        light = null;
        invalidate();
    }

    void setColours(int[] c) {
        colours = c;
        light = null;
        invalidate();
    }

    long start() { return start; }

    int rows() { return n; }

    void load() {
        try {
            BufferedReader r = new BufferedReader(new FileReader(FILE));
            try {
                for (String line; (line = r.readLine()) != null; ) {
                    if (line.startsWith("# drive ")) {
                        String[] f = line.substring(8).trim().split("\\s+");
                        if (f.length >= 3) start = parseLong(f[2]);
                    } else {
                        add(line);
                    }
                }
            } finally {
                r.close();
            }
        } catch (IOException ignored) { }
    }

    private static long parseLong(String s) {
        try { return Long.parseLong(s); } catch (NumberFormatException e) { return 0; }
    }

    private static double reading(String s) {
        try { return Double.parseDouble(s); } catch (NumberFormatException e) { return Double.NaN; }
    }

    /** one row; false when it isn't one, or isn't later than the last */
    boolean add(String row) {
        String[] f = row.trim().split("\\s+");
        if (f.length < 5) return false;
        long t = parseLong(f[0]);
        if (t == 0 || (n > 0 && t <= time[n - 1])) return false;
        if (n == 0 && start == 0) start = t;
        if (n == time.length) {
            time = Arrays.copyOf(time, n * 2);
            for (int k = 0; k < 4; k++) cols[k] = Arrays.copyOf(cols[k], n * 2);
        }
        time[n] = t;
        for (int k = 0; k < 4; k++) cols[k][n] = reading(f[k + 1]);
        n++;
        return true;
    }

    private long length() {
        return n < 2 ? 0 : time[n - 1] - time[0];
    }

    private String started() {
        return "Started " + new SimpleDateFormat("h:mm a", Locale.US).format(new Date(start * 1000));
    }

    /** row i's reading in the shown unit, NaN for none */
    private double value(int i) {
        if (dial == Dial.SPEED) return km ? cols[0][i] : cols[0][i] / MI;
        if (dial == Dial.POWER) return cols[1][i];
        double v = trip ? cols[2][i] : cols[3][i];
        return km ? v * MI : v;
    }

    private static float height(double v, double lo, double hi, float top, float bottom) {
        return (float) (bottom - (v - lo) / (hi - lo) * (bottom - top));
    }

    private static String mark(double v) {
        return Math.abs(v - Math.round(v)) < 0.05 ? String.valueOf(Math.round(v))
                : String.format(Locale.US, "%.1f", v);
    }

    private static String duration(long s) {
        long m = Math.round(s / 60.0);
        return s < 120 ? s + " s" : m < 60 ? m + " min" : m / 60 + " h " + m % 60 + " min";
    }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight();
        p.setStyle(Paint.Style.FILL);
        p.setColor(Look.card);
        box.set(0, 0, w, h);
        c.drawRoundRect(box, 8 * d, 8 * d, p);
        if (n < 2) {
            p.setColor(Look.muted);
            p.setTextSize(15 * sp);
            p.setTextAlign(Paint.Align.CENTER);
            c.drawText("Fills in as you drive, whatever mode you use", w / 2, h / 2, p);
            p.setTextAlign(Paint.Align.LEFT);
            return;
        }
        float left = 84 * d, right = w - 12 * d, top = 10 * d, bottom = h - 24 * d;
        line.fill(time, readings, n, Math.max(2, (int) ((right - left) / (2 * d))));
        double gl = low / (double) dial.divisor, gh = high / (double) dial.divisor;
        double lo = Math.min(gl, gh), hi = Math.max(gl, gh);
        if (dial == Dial.POWER) { lo = Math.min(lo, 0); hi = Math.max(hi, 0); }
        for (int k = 0; k < line.n; k++) {
            double v = value(line.row[k]);
            lo = Math.min(lo, v);
            hi = Math.max(hi, v);
        }
        double pad = (hi - lo == 0 ? 1 : hi - lo) * 0.06;
        lo -= pad;
        hi += pad;
        // guides at the range's ends (and zero for Power), labelled at the left
        p.setTextSize(13 * sp);
        p.setTextAlign(Paint.Align.RIGHT);
        double[] guides = dial == Dial.POWER ? new double[] {gl, gh, 0} : new double[] {gl, gh};
        for (double g : guides) {
            float at = height(g, lo, hi, top, bottom);
            p.setColor(Look.muted);
            p.setStrokeWidth(Math.max(1, d));
            p.setPathEffect(new DashPathEffect(new float[] {4 * d, 4 * d}, 0));
            c.drawLine(left, at, right, at, p);
            p.setPathEffect(null);
            c.drawText(mark(g) + " " + dial.unit(km), left - 8 * d, at - (p.ascent() + p.descent()) / 2, p);
        }
        // time along the bottom
        p.setColor(Look.muted);
        float base = h - 7 * d;
        p.setTextAlign(Paint.Align.LEFT);
        c.drawText(started(), left, base, p);
        p.setTextAlign(Paint.Align.CENTER);
        c.drawText(duration(length() / 2), (left + right) / 2, base, p);
        p.setTextAlign(Paint.Align.RIGHT);
        c.drawText(duration(length()), right, base, p);
        p.setTextAlign(Paint.Align.LEFT);
        // the line: its colour at a height is the light's at that reading
        if (pieces.length < 4 * line.n) pieces = new float[4 * line.row.length];
        int held = 0;
        float x = 0, y = 0, second = (right - left) / Math.max(1, length());
        for (int k = 0; k < line.n; k++) {
            float x0 = x, y0 = y;
            x = left + (time[line.row[k]] - time[0]) * second;
            y = height(value(line.row[k]), lo, hi, top, bottom);
            if (line.fresh[k]) continue;
            if (held > 0 && y == y0 && y == pieces[held - 3] && x0 == pieces[held - 2]) {
                pieces[held - 2] = x;            // a level stretch in one piece: the round ends of many would show
                continue;
            }
            pieces[held++] = x0;
            pieces[held++] = y0;
            pieces[held++] = x;
            pieces[held++] = y;
        }
        float from = height(gl, lo, hi, top, bottom), to = height(gh, lo, hi, top, bottom);
        if (light == null || from != lightFrom || to != lightTo) {
            light = new LinearGradient(0, from, 0, from == to ? to - 1 : to, dial.shades(64, low, high, colours), null, Shader.TileMode.CLAMP);
            lightFrom = from;
            lightTo = to;
        }
        p.setColor(0xff000000);
        p.setShader(light);
        p.setStrokeWidth(3 * d);
        p.setStrokeCap(Paint.Cap.ROUND);
        c.drawLines(pieces, 0, held, p);
        p.setShader(null);
        p.setStrokeCap(Paint.Cap.BUTT);
    }
}
