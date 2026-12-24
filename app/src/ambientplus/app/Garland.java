// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.view.View;

/**
 * Christmas's colours as a string of bulbs. It shows the cabin's light as it is now: the bulbs of the colour the lamp
 * has glow, as brightly as the lamp does, and the others wait their turn. Before the lamp is known they all glow.
 * It redraws only when the lamp changes.
 */
final class Garland extends View {
    private static final int BULBS = 16, SAGS = 4;

    private final float d;
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path wire = new Path();
    private final RectF r = new RectF();
    private int rgb = -1, level = -1;

    Garland(Context c) {
        super(c);
        d = c.getResources().getDisplayMetrics().density;
        setContentDescription("Christmas colors: red, green, gold and snow white");
    }

    void setLamp(int rgb, int level) {
        if (rgb == this.rgb && level == this.level) return;
        this.rgb = rgb;
        this.level = level;
        invalidate();
    }

    /** how far the wire hangs at x, 0 at each hook to 1 half way between two */
    private static float sag(float x, float span) {
        float u = (x % span) / span * 2 - 1;
        return 1 - u * u;
    }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), span = w / SAGS, top = 6 * d, drop = 18 * d;
        wire.reset();
        wire.moveTo(0, top);
        for (int i = 0; i < SAGS; i++) wire.quadTo((i + 0.5f) * span, top + 2 * drop, (i + 1) * span, top);
        p.setStyle(Paint.Style.STROKE);
        p.setStrokeWidth(2 * d);
        p.setColor(Look.outline);
        c.drawPath(wire, p);

        p.setStyle(Paint.Style.FILL);
        boolean known = false;
        for (int k = 0; k < 4; k++) known |= (Wheel.christmas(k) & 0xFFFFFF) == rgb;
        for (int i = 0; i < BULBS; i++) {
            float x = (i + 0.5f) * w / BULBS, y = top + drop * sag(x, span);
            int colour = Wheel.christmas(i % 4);
            float glow = !known ? 0.8f : (colour & 0xFFFFFF) == rgb ? 0.35f + 0.065f * Math.max(0, Math.min(10, level)) : 0;
            if (glow > 0) {
                p.setColor((Math.round(glow * 0x40) << 24) | (colour & 0xFFFFFF));
                c.drawCircle(x, y + 15 * d, (13 + 7 * glow) * d, p);
            }
            p.setColor(Look.outline);                      // the socket
            r.set(x - 4 * d, y - d, x + 4 * d, y + 6 * d);
            c.drawRoundRect(r, 2 * d, 2 * d, p);
            p.setColor((Math.round(255 * (glow > 0 ? 0.55f + 0.45f * glow : 0.28f)) << 24) | (colour & 0xFFFFFF));
            r.set(x - 6.5f * d, y + 5 * d, x + 6.5f * d, y + 25 * d);
            c.drawOval(r, p);
        }
    }
}
