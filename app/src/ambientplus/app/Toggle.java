// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.view.accessibility.AccessibilityNodeInfo;
import android.widget.CompoundButton;
import android.widget.Switch;

/**
 * An on/off switch: a pill filled with the highlight colour while it's on, and a knob at the side it's on. Drawn here
 * rather than by Android's Switch, whose thumb Android 4.4 sizes by its words and later versions by its picture, so it
 * looks the same on the car as in the emulator. Two shapes, and nothing moves by itself. It can be touched a little
 * above and below the pill, which alone would be a small target in a car.
 */
final class Toggle extends CompoundButton {
    static final int WIDTH_DP = 64, HEIGHT_DP = 34, TOUCH_DP = 48;
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF r = new RectF();

    Toggle(Context c, boolean on, String description) {
        super(c);
        setClickable(true);
        setChecked(on);
        setContentDescription(description);
        Look.drawsAccent(this);
    }

    @Override protected void onMeasure(int wSpec, int hSpec) {
        setMeasuredDimension(Look.dp(WIDTH_DP), Look.dp(TOUCH_DP));
    }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), mid = getHeight() / 2f, round = Look.dp(HEIGHT_DP) / 2f, x = isChecked() ? w - round : round;
        float faded = isEnabled() ? 1 : 0.4f;
        r.set(0, mid - round, w, mid + round);
        p.setColor(isChecked() ? Look.onFill : Look.track);
        p.setAlpha(Math.round(255 * faded));
        c.drawRoundRect(r, round, round, p);
        p.setColor(isChecked() ? Look.onText : Look.night ? 0xFFA9B4B9 : 0xFFFFFFFF);
        p.setAlpha(Math.round(255 * faded));
        c.drawCircle(x, mid, round - Look.dp(isPressed() ? 6 : 4), p);
    }

    @Override protected void drawableStateChanged() {
        super.drawableStateChanged();
        invalidate();
    }

    @Override public void onInitializeAccessibilityNodeInfo(AccessibilityNodeInfo info) {
        super.onInitializeAccessibilityNodeInfo(info);
        info.setClassName(Switch.class.getName());
    }
}
