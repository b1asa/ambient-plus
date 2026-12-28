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
import java.util.HashMap;
import java.util.Locale;
import java.util.Map;

/**
 * The current drive on a gauge page: the reading over time, each stretch drawn in the colour the light had (or would
 * have had with the colours and range set now). The daemon records the drive in any mode (drive_0.csv): header lines
 * "# drive ... START", rows "epoch km/h kW trip avg pedal limit" (trip and avg in mi/kWh, pedal in percent, the speed limit
 * in km/h while the light follows it; "-" for none, and older rows end sooner). New rows arrive live.
 * Where the light followed the limit, the dashed line at the high end steps with it, and the colours stretch to there.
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
    private int over = -1;                           // Speed: how far over the limit the high end is; -1: the range's own
    private final Map<Double, Shader> lights = new HashMap<Double, Shader>();     // the light's colours up to each high end
    private double lightLo, lightHi;                 // the graph's bottom and top they were made for
    private float lightHeight;
    private final DriveLine line = new DriveLine();
    private final DriveLine.Readings readings = new DriveLine.Readings() {
        @Override public double at(int i) { return value(i); }
    };
    private float[] pieces = new float[0];           // of the line: x1 y1 x2 y2 each
    private long start;
    private long[] time = new long[256];
    private double[][] cols = new double[6][256];     // km/h, kW, trip, average, pedal, limit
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
        lights.clear();
        invalidate();
    }

    void setColours(int[] c) {
        colours = c;
        lights.clear();
        invalidate();
    }

    /** Speed: the high end is this far over the speed limit, where there was one; -1 for the range's own everywhere */
    void followLimit(int over) {
        this.over = over;
        lights.clear();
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
            for (int k = 0; k < cols.length; k++) cols[k] = Arrays.copyOf(cols[k], n * 2);
        }
        time[n] = t;
        for (int k = 0; k < cols.length; k++) cols[k][n] = k + 1 < f.length ? reading(f[k + 1]) : Double.NaN;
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
        if (dial == Dial.PEDAL) return cols[4][i];
        double v = trip ? cols[2][i] : cols[3][i];
        return km ? v * MI : v;
    }

    /** the reading at which row i had the high colour */
    private double end(int i) {
        double limit = over < 0 ? Double.NaN : cols[5][i];
        return Double.isNaN(limit) ? high / (double) dial.divisor : Math.round(km ? limit : limit / MI) + over;
    }

    /** the low end that goes with a high one: the range's own, stretched as the range is */
    private double start(double end) {
        double own = low / (double) dial.divisor;
        return over < 0 || high <= 0 ? own : own * end * dial.divisor / high;
    }

    /** the light's colours over the heights from the low end to this high one */
    private Shader light(double end, double lo, double hi, float top, float bottom) {
        if (lo != lightLo || hi != lightHi || bottom != lightHeight) lights.clear();
        lightLo = lo;
        lightHi = hi;
        lightHeight = bottom;
        Shader s = lights.get(end);
        if (s == null) {
            float from = height(start(end), lo, hi, top, bottom), to = height(end, lo, hi, top, bottom);
            s = new LinearGradient(0, from, 0, from == to ? to - 1 : to, dial.shades(64, low, high, colours), null, Shader.TileMode.CLAMP);
            lights.put(end, s);
        }
        return s;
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
        double gh = end(n - 1), gl = start(gh);      // the range's ends as they are now
        double lo = Math.min(gl, gh), hi = Math.max(gl, gh);
        if (dial == Dial.POWER) { lo = Math.min(lo, 0); hi = Math.max(hi, 0); }
        for (int k = 0; k < line.n; k++) {
            double v = value(line.row[k]);
            lo = Math.min(lo, v);
            hi = Math.max(hi, Math.max(v, end(line.row[k])));
        }
        double pad = (hi - lo == 0 ? 1 : hi - lo) * 0.06;
        lo -= pad;
        hi += pad;
        float second = (right - left) / Math.max(1, length());
        // guides at the range's ends (and zero for Power), labelled at the left where they are now
        p.setTextSize(13 * sp);
        p.setTextAlign(Paint.Align.RIGHT);
        double[] guides = dial == Dial.POWER ? new double[] {gl, gh, 0} : new double[] {gl, gh};
        for (int g = 0; g < guides.length; g++) {
            float at = height(guides[g], lo, hi, top, bottom);
            p.setColor(Look.muted);
            p.setStrokeWidth(Math.max(1, d));
            p.setPathEffect(new DashPathEffect(new float[] {4 * d, 4 * d}, 0));
            if (over < 0) c.drawLine(left, at, right, at, p);
            else for (int i = 0, k = 0; i < n; i = k) {         // a step at every new limit
                while (k < n && end(k) == end(i)) k++;
                float y = height(g == 0 ? start(end(i)) : end(i), lo, hi, top, bottom);
                c.drawLine(left + (time[i] - time[0]) * second, y, k < n ? left + (time[k] - time[0]) * second : right, y, p);
            }
            p.setPathEffect(null);
            c.drawText(dial.with(mark(guides[g]), km), left - 8 * d, at - (p.ascent() + p.descent()) / 2, p);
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
        p.setStrokeWidth(3 * d);
        p.setStrokeCap(Paint.Cap.ROUND);
        int held = 0;
        float x = 0, y = 0;
        double until = Double.NaN;                   // the high end the pieces held have
        for (int k = 0; k < line.n; k++) {
            float x0 = x, y0 = y;
            double end = end(line.row[k]);
            if (end != until) {
                if (held > 0) draw(c, held, light(until, lo, hi, top, bottom));
                held = 0;
                until = end;
            }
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
        if (held > 0) draw(c, held, light(until, lo, hi, top, bottom));
        p.setStrokeCap(Paint.Cap.BUTT);
    }

    private void draw(Canvas c, int held, Shader light) {
        p.setColor(0xff000000);
        p.setShader(light);
        c.drawLines(pieces, 0, held, p);
        p.setShader(null);
    }
}
