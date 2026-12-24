package ambientplus.app;


import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.view.View;

/**
 * The rail's "Now" panel: the light as it is, in one bar of ten steps, as in the car's own menu. The lit steps are the
 * lamp's brightness and have its colour; the rest show the colour faintly, so it can be told at level 1 too. Under it,
 * what the light is following. ambientd reports the lamp ("lamp rrggbb level" on its meter socket: as soon as the app
 * connects, at every change, and once a second). Nothing is polled: it redraws when a line brings something new.
 */
final class NowPanel extends View {
    private static final int STEPS = 10;
    private final float d;
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF r = new RectF();
    private int rgb = -1, level = -1;
    private String first = "", second = "";      // the status, on one line or two
    private String status = "Waiting for the light service";
    private int snow;                    // Christmas: how deep it lies on the panel, 0 to 8 dp
    private final Path drift = new Path();

    NowPanel(Context c) {
        super(c);
        d = c.getResources().getDisplayMetrics().density;
    }

    void setLamp(int rgb, int level) {
        if (rgb == this.rgb && level == this.level) return;
        this.rgb = rgb;
        if (level >= 0) this.level = level;
        invalidate();
    }

    /** the lamp's color now (rgb, -1: not known yet) */
    int lampRgb() {
        return rgb;
    }

    int lampLevel() {
        return level;
    }

    /** snow lying on the panel: none (0) to all of it (1) */
    void setSnow(float share) {
        int dp = Math.round(8 * share);
        if (dp == snow) return;
        snow = dp;
        invalidate();
    }

    private void drawSnow(Canvas c, float w) {
        float deep = snow * d, bump = w / 7, side = Math.min(5 * d, deep * 0.75f);
        drift.reset();
        drift.moveTo(3 * d, side);
        drift.quadTo(4 * d, 0, 14 * d, 0);
        drift.lineTo(w - 14 * d, 0);
        drift.quadTo(w - 4 * d, 0, w - 3 * d, side);
        for (int i = 7; i > 0; i--) {             // the lower edge: seven soft drifts, no two alike
            float x = Math.max(3 * d, (i - 1) * bump);
            drift.quadTo((x + i * bump) / 2, deep * (i % 3 == 0 ? 2.1f : i % 3 == 1 ? 1.5f : 1.8f), x, deep * 0.75f);
        }
        drift.close();
        p.setColor(Look.night ? 0xFFE6EEF2 : 0xFFC6DAE5);
        c.drawPath(drift, p);
    }

    void setStatus(String s) {
        if (s.equals(status)) return;
        status = s;
        breakLines(getWidth());
        invalidate();
    }

    @Override protected void onSizeChanged(int w, int h, int oldW, int oldH) {
        breakLines(w);
    }

    /** the status on one line, or on two broken at the last space that fits */
    private void breakLines(int width) {
        float room = width - 28 * d;
        p.setTextSize(16 * d);
        first = status;
        second = "";
        if (room <= 0 || p.measureText(status) <= room) return;
        int at = status.length();
        do at = status.lastIndexOf(' ', at - 1); while (at > 0 && p.measureText(status, 0, at) > room);
        if (at <= 0) return;
        first = status.substring(0, at);
        second = status.substring(at + 1);
    }

    @Override protected void onMeasure(int wSpec, int hSpec) {
        setMeasuredDimension(MeasureSpec.getSize(wSpec), Math.round(116 * d));
    }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), pad = 14 * d, top = 18 * d, bottom = 58 * d;
        p.setStyle(Paint.Style.FILL);
        p.setColor(Look.card);
        r.set(0, 0, w, getHeight());
        c.drawRoundRect(r, 14 * d, 14 * d, p);
        if (snow > 0) drawSnow(c, w);

        float gap = 3 * d, step = (w - 2 * pad - (STEPS - 1) * gap) / STEPS;
        int full = 0xFF000000 | rgb, faint = rgb < 0 ? Look.track : Accent.mix(Look.card, full, 0.22);
        boolean edge = rgb >= 0 && Accent.contrast(full, Look.card) < 1.35;      // white on the day's white panel
        for (int i = 0; i < STEPS; i++) {
            float x = pad + i * (step + gap);
            boolean lit = rgb >= 0 && i < level;
            r.set(x, top, x + step, bottom);
            p.setColor(lit ? full : faint);
            c.drawRoundRect(r, 4 * d, 4 * d, p);
            if (!edge) continue;
            r.inset(d / 2, d / 2);
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(d);
            p.setColor(lit ? Look.muted : Look.track);
            c.drawRoundRect(r, 4 * d, 4 * d, p);
            p.setStyle(Paint.Style.FILL);
        }

        p.setColor(Look.text);
        p.setTextSize(16 * d);
        float line = second.isEmpty() ? 92 * d : 81 * d;
        c.drawText(first, pad, line, p);
        if (!second.isEmpty()) c.drawText(second, pad, line + 20 * d, p);
    }
}
