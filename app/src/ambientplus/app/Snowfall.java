// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.os.SystemClock;
import android.view.View;

import java.util.Random;

/**
 * Snow over the whole screen. While Christmas is the mode in use it falls for as long as the app is in front, driving
 * or not; unpacking Christmas by hand brings one short fall. The first nine
 * seconds settle on the Now panel (NowPanel.setSnow). Touches go through it.
 */
final class Snowfall extends View {
    interface Settling {
        void depth(float share);         // 0 none yet .. 1 all of it lies
    }

    /** each flake falls once a round, from its own moment in it: about half are in the air at a time */
    private static final int FLAKES = 48, ROUND_MS = 6000, SETTLE_MS = 9000, FRAME_MS = 40;
    private static final long NEVER = Long.MAX_VALUE;

    private final float d;
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final float[] x = new float[FLAKES], speed = new float[FLAKES], size = new float[FLAKES];
    private final int[] start = new int[FLAKES];
    private final Settling settling;
    private long began;                  // 0: not falling
    private long steadyFrom = NEVER;     // ms after began: from here on the flakes keep coming

    Snowfall(Context c, Settling settling) {
        super(c);
        this.settling = settling;
        d = c.getResources().getDisplayMetrics().density;
        setVisibility(GONE);
    }

    /** one round of flakes, or, steady, round after round until stop(). Snow that is falling already carries on */
    void fall(boolean steady) {
        long t = SystemClock.uptimeMillis();
        if (began != 0) {
            if (steady && steadyFrom == NEVER) steadyFrom = t - began;
            return;
        }
        Random r = new Random();
        for (int i = 0; i < FLAKES; i++) {
            x[i] = r.nextFloat();
            size[i] = 1.5f + 2.5f * r.nextFloat();
            speed[i] = (0.22f + 0.05f * size[i]) / 1000;        // screen heights a ms: the big ones, nearer, fall faster
            start[i] = r.nextInt(ROUND_MS);
        }
        began = t;
        steadyFrom = steady ? 0 : NEVER;
        setVisibility(VISIBLE);
        invalidate();
    }

    /** at once: what has fallen so far lies */
    void stop() {
        if (began == 0) return;
        began = 0;
        setVisibility(GONE);
        settling.depth(1);
    }

    boolean falling() { return began != 0; }

    boolean steady() { return began != 0 && steadyFrom != NEVER; }

    @Override protected void onDraw(Canvas c) {
        if (began == 0) return;
        long t = SystemClock.uptimeMillis() - began;
        settling.depth(Math.min(1, (float) t / SETTLE_MS));
        int w = getWidth(), h = getHeight();
        boolean more = steadyFrom != NEVER;
        p.setColor(Look.night ? 0xD0FFFFFF : 0xE09DB7C6);           // by day the page is near white: blue-grey flakes
        for (int i = 0; i < FLAKES; i++) {
            long age = t - start[i];
            if (age < 0) { more = true; continue; }
            long round = age / ROUND_MS;
            if (round > 0 && start[i] + round * ROUND_MS < steadyFrom) continue;     // a short fall: each flake once
            float y = (age % ROUND_MS) * speed[i];
            if (y > 1.05f) continue;
            more = true;
            float across = (x[i] + round * 0.618f) % 1;                // somewhere else each round
            float sway = (float) Math.sin(t / 700.0 + i) * 10 * d;
            c.drawCircle(across * w + sway, y * h, size[i] * d, p);
        }
        if (more) postInvalidateDelayed(FRAME_MS);
        else post(new Runnable() {
            @Override public void run() { if (steadyFrom == NEVER) stop(); else invalidate(); }
        });
    }
}
