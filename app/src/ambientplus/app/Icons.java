package ambientplus.app;

import android.graphics.Canvas;
import android.graphics.ColorFilter;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PixelFormat;
import android.graphics.RectF;
import android.graphics.drawable.Drawable;

/** The navigation rail's icons, drawn as simple outlines (no image files): music, driving, hybrid, effects, settings. */
final class Icons extends Drawable {
    static final int MUSIC = 0, DRIVING = 1, HYBRID = 2, SETTINGS = 3, EFFECTS = 4;
    private final int kind;
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path path = new Path();
    private final RectF r = new RectF();

    Icons(int kind, int colour, float density) {
        this.kind = kind;
        p.setColor(colour);
        p.setStyle(Paint.Style.STROKE);
        p.setStrokeWidth(2.2f * density);
        p.setStrokeCap(Paint.Cap.ROUND);
        p.setStrokeJoin(Paint.Join.ROUND);
    }

    @Override public void draw(Canvas c) {
        float x = getBounds().left, y = getBounds().top, s = Math.min(getBounds().width(), getBounds().height());
        if (kind == MUSIC || kind == HYBRID) note(c, x - s * (kind == HYBRID ? 0.08f : 0.06f), y, kind == HYBRID ? s * 0.62f : s);
        if (kind == DRIVING || kind == HYBRID) gauge(c, kind == HYBRID ? x + s * 0.42f : x, kind == HYBRID ? y + s * 0.42f : y, kind == HYBRID ? s * 0.6f : s);
        if (kind == SETTINGS) sliders(c, x, y, s);
        if (kind == EFFECTS) { sparkle(c, x + s * 0.42f, y + s * 0.56f, s * 0.40f); sparkle(c, x + s * 0.78f, y + s * 0.20f, s * 0.16f); }
    }

    /** a quaver: a stem with a flag and a filled head */
    private void note(Canvas c, float x, float y, float s) {
        path.reset();
        path.moveTo(x + s * 0.58f, y + s * 0.72f);
        path.lineTo(x + s * 0.58f, y + s * 0.12f);
        path.quadTo(x + s * 0.72f, y + s * 0.32f, x + s * 0.88f, y + s * 0.36f);
        c.drawPath(path, p);
        p.setStyle(Paint.Style.FILL);
        r.set(x + s * 0.24f, y + s * 0.62f, x + s * 0.60f, y + s * 0.88f);
        c.drawOval(r, p);
        p.setStyle(Paint.Style.STROKE);
    }

    /** a speedometer: an arc, a needle and its hub */
    private void gauge(Canvas c, float x, float y, float s) {
        r.set(x + s * 0.1f, y + s * 0.2f, x + s * 0.9f, y + s * 1.0f);
        c.drawArc(r, 160, 220, false, p);
        float cx = x + s * 0.5f, cy = y + s * 0.6f;
        c.drawLine(cx, cy, x + s * 0.72f, y + s * 0.38f, p);
        p.setStyle(Paint.Style.FILL);
        c.drawCircle(cx, cy, s * 0.06f, p);
        p.setStyle(Paint.Style.STROKE);
    }

    /** a four-pointed star with curved sides, centred at (cx, cy), r from the centre to each point */
    private void sparkle(Canvas c, float cx, float cy, float r) {
        path.reset();
        path.moveTo(cx, cy - r);
        path.quadTo(cx, cy, cx + r, cy);
        path.quadTo(cx, cy, cx, cy + r);
        path.quadTo(cx, cy, cx - r, cy);
        path.quadTo(cx, cy, cx, cy - r);
        path.close();
        c.drawPath(path, p);
    }

    /** three sliders, each set differently: a gear this small looks like a sun, which in this app would mean light */
    private void sliders(Canvas c, float x, float y, float s) {
        for (int i = 0; i < 3; i++) {
            float ly = y + s * (0.22f + 0.28f * i), k = x + s * (i == 1 ? 0.34f : 0.66f), knob = s * 0.10f;
            c.drawLine(x + s * 0.08f, ly, k - knob, ly, p);
            c.drawLine(k + knob, ly, x + s * 0.92f, ly, p);
            c.drawCircle(k, ly, knob, p);
        }
    }

    void colour(int colour) {
        p.setColor(colour);
        invalidateSelf();
    }

    @Override public void setAlpha(int a) { p.setAlpha(a); }
    @Override public void setColorFilter(ColorFilter f) { p.setColorFilter(f); }
    @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
}
