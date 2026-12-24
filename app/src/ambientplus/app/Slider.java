// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.view.MotionEvent;
import android.view.ViewConfiguration;
import android.view.View;

/**
 * A slider drawn like the head unit's own: a thin track, the active part in the highlight colour, and round handles.
 * One handle for a level, or two for a range (kept `gap` steps apart). Values are whole numbers from min to max in
 * steps. A touch only takes a handle it lands near, and moves it only once the finger goes sideways, so the page
 * still scrolls under it. The watcher hears every move, and the release: that is when values are saved.
 * A range can show the light's colours: from handle to handle those it goes through, and beyond each the one it keeps.
 */
final class Slider extends View {
    interface Watcher {
        void sliding(int lo, int hi);

        void released(int lo, int hi);
    }

    private final int min, max, step;
    private final boolean range;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final float d, slop;
    private int gap = 1, lo, hi, held = -1;
    private float downX, downY;
    private boolean sliding;
    private Watcher watcher;
    private int[] shades;

    private Slider(Context c, int min, int max, int step, int lo, int hi, boolean range) {
        super(c);
        this.min = min;
        this.max = Math.max(min, max);
        this.step = Math.max(1, step);
        this.range = range;
        d = c.getResources().getDisplayMetrics().density;
        slop = ViewConfiguration.get(c).getScaledTouchSlop();
        this.lo = range ? snap(lo) : min;
        this.hi = snap(hi);
        if (range) apart();
        Look.drawsAccent(this);
    }

    static Slider level(Context c, int min, int max, int step, int value) {
        return new Slider(c, min, max, step, min, value, false);
    }

    static Slider span(Context c, int min, int max, int step, int lo, int hi, int gapSteps) {
        Slider s = new Slider(c, min, max, step, lo, hi, true);
        s.gap = Math.max(1, gapSteps);
        s.lo = s.snap(lo);
        s.hi = s.snap(hi);
        s.apart();
        return s;
    }

    void watch(Watcher w) { watcher = w; }

    /** the light's colours from the low handle to the high one */
    void colours(int[] c) {
        shades = c;
        invalidate();
    }

    private int snap(int v) {
        int s = min + Math.round((v - min) / (float) step) * step;
        return Math.max(min, Math.min(max, s));
    }

    /** too close: the high end moves up (as far as max), then the low end down */
    private void apart() {
        int need = gap * step;
        if (hi - lo < need) hi = Math.min(max, lo + need);
        if (hi - lo < need) lo = Math.max(min, hi - need);
    }

    private float pad() { return 16 * d; }

    private float xOf(int v) {
        float w = getWidth() - 2 * pad();
        return pad() + (max == min ? 0 : w * (v - min) / (float) (max - min));
    }

    private int valueAt(float x) {
        float w = Math.max(1, getWidth() - 2 * pad());
        return snap(Math.round(min + (x - pad()) / w * (max - min)));
    }

    @Override protected void onDraw(Canvas c) {
        float y = getHeight() / 2f, left = pad(), right = getWidth() - pad();
        if (shades != null) { drawShades(c, left, right, y); return; }
        paint.setStrokeCap(Paint.Cap.ROUND);
        paint.setStrokeWidth(3 * d);
        paint.setColor(Look.track);
        c.drawLine(left, y, right, y, paint);
        paint.setColor(Look.accent);
        c.drawLine(range ? xOf(lo) : left, y, xOf(hi), y, paint);
        if (range) knob(c, xOf(lo), y);
        knob(c, xOf(hi), y);
    }

    private void drawShades(Canvas c, float left, float right, float y) {
        int n = shades.length;
        float a = xOf(lo), b = xOf(hi);
        paint.setStrokeCap(Paint.Cap.BUTT);
        paint.setAntiAlias(false);             // soft edges would leave a seam between two colours
        paint.setStrokeWidth(4 * d);
        paint.setColor(shades[0]);
        c.drawLine(left, y, a, y, paint);
        paint.setColor(shades[n - 1]);
        c.drawLine(b, y, right, y, paint);
        paint.setStrokeWidth(12 * d);
        for (int from = 0, i = 1; i <= n; i++) {
            if (i < n && shades[i] == shades[from]) continue;
            paint.setColor(shades[from]);
            c.drawLine(a + (b - a) * from / n, y, a + (b - a) * i / n, y, paint);
            from = i;
        }
        paint.setAntiAlias(true);
        end(c, a, y, shades[0]);
        end(c, b, y, shades[n - 1]);
    }

    /** a handle in the colour the light has there */
    private void end(Canvas c, float x, float y, int colour) {
        paint.setColor(Look.text);
        c.drawCircle(x, y, 14 * d, paint);
        paint.setColor(colour);
        c.drawCircle(x, y, 10.5f * d, paint);
    }

    private void knob(Canvas c, float x, float y) {
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(Look.halo);
        c.drawCircle(x, y, 14 * d, paint);
        paint.setColor(Look.accent);
        c.drawCircle(x, y, 3.75f * d, paint);
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        float x = e.getX(), y = e.getY();
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN: {
                float toHi = Math.abs(x - xOf(hi)), toLo = range ? Math.abs(x - xOf(lo)) : Float.MAX_VALUE;
                float reach = 32 * d;
                if (range && (toLo < toHi || (toLo == toHi && x < xOf(lo))) && toLo <= reach) held = 0;
                else if (toHi <= reach) held = 1;
                else return false;
                downX = x;
                downY = y;
                sliding = false;
                return true;
            }
            case MotionEvent.ACTION_MOVE:
                if (held < 0) return false;
                if (!sliding) {
                    float dx = Math.abs(x - downX), dy = Math.abs(y - downY);
                    if (dx < slop || dx <= dy) return true;
                    sliding = true;
                    if (getParent() != null) getParent().requestDisallowInterceptTouchEvent(true);
                }
                int v = valueAt(x);
                if (held == 0) lo = Math.max(min, Math.min(v, hi - gap * step));
                else hi = Math.min(max, Math.max(v, range ? lo + gap * step : min));
                invalidate();
                if (watcher != null) watcher.sliding(lo, hi);
                return true;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_CANCEL:
                if (held >= 0 && sliding && watcher != null) watcher.released(lo, hi);
                held = -1;
                sliding = false;
                return true;
            default:
                return held >= 0;
        }
    }
}
