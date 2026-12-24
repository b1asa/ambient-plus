// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.os.SystemClock;
import android.view.View;

/**
 * What the analysis hears, live, under Fine-tuning: each band's level with the line another band must pass to take
 * over, the beat strength against the beat threshold, and the loudness within the brightness range. The daemon sends
 * one line per analysis step: "db average_db beat_peak beats selected_band nbands band_db...".
 */
final class LiveMeter extends View {
    private static final long FRESH_MS = 800, REDRAW_MS = 400, HOLD_MS = 1000, BEAT_DOT_MS = 200;

    private final float d;
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF r = new RectF();
    private boolean bands, beat, loudness;
    private int[] colours = new int[0];
    private String[] titles = new String[0];
    private double margin = 30, sensitivity = 150, rangeDb = 12;

    private double db, average, held;
    private double[] levels = new double[0];
    private int selected = -1;
    private long lastLine = -10000, heldAt = -10000, lastBeat = -10000;

    private final Runnable tick = new Runnable() {
        @Override public void run() {
            invalidate();
            postDelayed(this, REDRAW_MS);
        }
    };

    LiveMeter(Context c) {
        super(c);
        d = c.getResources().getDisplayMetrics().density;
        setContentDescription("Live meter");
        Look.drawsAccent(this);
    }

    void configure(boolean bands, boolean beat, boolean loudness, int[] colours, String[] titles, int marginPct,
                   int sensitivityPct, int rangeDb) {
        this.bands = bands;
        this.beat = beat;
        this.loudness = loudness;
        this.colours = colours;
        this.titles = titles;
        this.margin = marginPct;
        this.sensitivity = sensitivityPct;
        this.rangeDb = rangeDb;
        invalidate();
    }

    void feed(String line) {
        String[] f = line.trim().split(" ");
        if (f.length < 6) return;
        try {
            double nDb = Double.parseDouble(f[0]), nAvg = Double.parseDouble(f[1]), peak = Double.parseDouble(f[2]);
            int beats = Integer.parseInt(f[3]), sel = Integer.parseInt(f[4]), n = Integer.parseInt(f[5]);
            if (n < 0 || f.length < 6 + n) return;
            double[] lv = new double[n];
            for (int i = 0; i < n; i++) lv[i] = Double.parseDouble(f[6 + i]);
            long now = SystemClock.uptimeMillis();
            db = nDb;
            average = nAvg;
            levels = lv;
            selected = sel;
            if (peak >= held || now - heldAt > HOLD_MS) {
                held = peak;
                heldAt = now;
            }
            if (beats > 0) lastBeat = now;
            lastLine = now;
            invalidate();
        } catch (NumberFormatException ignored) { }
    }

    @Override protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        post(tick);
    }

    @Override protected void onDetachedFromWindow() {
        removeCallbacks(tick);
        super.onDetachedFromWindow();
    }

    private static float clamp(double v) {
        return (float) Math.max(0, Math.min(1, v));
    }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight(), pad = 10 * d;
        long now = SystemClock.uptimeMillis();
        boolean live = now - lastLine < FRESH_MS;
        p.setStyle(Paint.Style.FILL);
        p.setColor(Look.card);
        r.set(0, 0, w, h);
        c.drawRoundRect(r, 8 * d, 8 * d, p);
        if (!live) {
            p.setColor(Look.muted);
            p.setTextSize(16 * getResources().getDisplayMetrics().scaledDensity);
            p.setTextAlign(Paint.Align.CENTER);
            c.drawText("Shows what it hears once music plays", w / 2, h / 2 - (p.ascent() + p.descent()) / 2, p);
            p.setTextAlign(Paint.Align.LEFT);
            return;
        }
        float left = pad, right = w - pad;
        boolean side = beat || loudness;
        if (bands) {
            float bw = side ? (right - left) * 0.58f : right - left;
            drawBands(c, left, pad, left + bw, h - pad, live);
            left += bw + 14 * d;
        }
        int rows = (beat ? 1 : 0) + (loudness ? 1 : 0);
        if (rows > 0) {
            float rowH = (h - 2 * pad) / rows, top = pad;
            if (beat) { drawBeat(c, left, top, right, top + rowH, live, now); top += rowH; }
            if (loudness) drawLoudness(c, left, top, right, top + rowH, live);
        }
    }

    private void drawBands(Canvas c, float left, float top, float right, float bottom, boolean live) {
        int n = live ? Math.min(colours.length, levels.length) : colours.length;
        if (n == 0) return;
        float gapX = 8 * d, labelH = 16 * d, barBottom = bottom - labelH;
        float bw = (right - left - gapX * (n - 1)) / n;
        double topDb = 0, takeover = 0;
        int sel = selected >= 0 && selected < n ? selected : -1;
        if (live) {
            int loudest = 0;
            for (int i = 1; i < n; i++) if (levels[i] > levels[loudest]) loudest = i;
            takeover = levels[sel >= 0 ? sel : loudest] + 10 * Math.log10(1 + margin / 100);
            topDb = Math.max(levels[loudest], takeover);
        }
        float sp = getResources().getDisplayMetrics().scaledDensity;
        for (int i = 0; i < n; i++) {
            float x = left + i * (bw + gapX);
            p.setColor(Look.track);
            r.set(x, top, x + bw, barBottom);
            c.drawRoundRect(r, 3 * d, 3 * d, p);
            if (live) {
                float f = clamp((levels[i] - topDb + 30) / 30);
                p.setColor(colours[i]);
                p.setAlpha(i == sel ? 255 : 110);
                r.set(x, barBottom - f * (barBottom - top), x + bw, barBottom);
                c.drawRoundRect(r, 3 * d, 3 * d, p);
                p.setAlpha(255);
            }
            p.setTextSize(12 * sp);
            p.setTextAlign(Paint.Align.CENTER);
            p.setFakeBoldText(i == sel);
            p.setColor(i == sel ? Look.text : Look.muted);
            if (i < titles.length) c.drawText(titles[i], x + bw / 2, bottom - 3 * d, p);
            p.setFakeBoldText(false);
            p.setTextAlign(Paint.Align.LEFT);
        }
        if (live) {
            float y = barBottom - clamp((takeover - topDb + 30) / 30) * (barBottom - top);
            p.setColor(Look.mark);
            p.setStrokeWidth(2 * d);
            c.drawLine(left, y, right, y, p);
        }
    }

    /** a row: caption at the left, value at the right, then its bar; returns {barTop, barBottom} */
    private float[] row(Canvas c, String caption, String value, float left, float top, float right, float bottom) {
        float sp = getResources().getDisplayMetrics().scaledDensity;
        p.setTextSize(13 * sp);
        p.setColor(Look.muted);
        c.drawText(caption, left, top + 14 * d, p);
        p.setColor(Look.text);
        p.setTextAlign(Paint.Align.RIGHT);
        c.drawText(value, right, top + 14 * d, p);
        p.setTextAlign(Paint.Align.LEFT);
        return new float[] {top + 18 * d, bottom - 4 * d};
    }

    private void drawBeat(Canvas c, float left, float top, float right, float bottom, boolean live, long now) {
        float[] bar = row(c, "Beat peak", live ? Math.round(held * 100) + "%" : "", left, top, right, bottom);
        float end = right - 22 * d, mid = (bar[0] + bar[1]) / 2;
        double scaleTop = Math.max(400, sensitivity * 1.5);
        p.setColor(Look.track);
        r.set(left, bar[0], end, bar[1]);
        c.drawRoundRect(r, 3 * d, 3 * d, p);
        if (live) {
            p.setColor(Look.accent);
            r.set(left, bar[0], left + (end - left) * clamp((held * 100 - 100) / (scaleTop - 100)), bar[1]);
            c.drawRoundRect(r, 3 * d, 3 * d, p);
        }
        float tx = left + (end - left) * clamp((sensitivity - 100) / (scaleTop - 100));
        p.setColor(Look.mark);
        p.setStrokeWidth(2 * d);
        c.drawLine(tx, bar[0] - 2 * d, tx, bar[1] + 2 * d, p);
        p.setColor(now - lastBeat < BEAT_DOT_MS ? Look.mark : Look.track);
        c.drawCircle(right - 8 * d, mid, 7 * d, p);
    }

    private void drawLoudness(Canvas c, float left, float top, float right, float bottom, boolean live) {
        long diff = Math.round(db - average);
        String v = live ? (diff > 0 ? "+" : "") + diff + " dB" : "";
        float[] bar = row(c, "Loudness", v, left, top, right, bottom);
        float centre = (left + right) / 2;
        p.setColor(Look.track);
        r.set(left, bar[0], right, bar[1]);
        c.drawRoundRect(r, 3 * d, 3 * d, p);
        if (live) {
            float x = left + (right - left) * clamp(0.5 + (db - average) / (2 * Math.max(1, rangeDb)));
            p.setColor(Look.accent);
            r.set(Math.min(centre, x), bar[0], Math.max(centre, x), bar[1]);
            c.drawRect(r, p);
        }
        p.setColor(Look.muted);
        p.setStrokeWidth(2 * d);
        c.drawLine(centre, bar[0] - 2 * d, centre, bar[1] + 2 * d, p);
    }
}
