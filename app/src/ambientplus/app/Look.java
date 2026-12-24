// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import android.app.Activity;
import android.content.Context;
import android.content.SharedPreferences;
import android.content.res.Configuration;
import android.graphics.Canvas;
import android.graphics.ColorFilter;
import android.graphics.Paint;
import android.graphics.PixelFormat;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.TextView;

/**
 * How the app looks: the day and night colours (taken from the head unit's own Vehicle and Theme settings apps on an
 * EV6; the words are darker by day and the quiet ones clearer at night, to read at arm's length in sunlight), the
 * highlight colour chosen in Settings > Highlight color, and the few widgets every page shares. The highlight colour
 * marks only what is chosen, on or can be touched. Android's night mode bit decides day or night; the head unit sets it
 * from its theme and restarts the activity when it changes.
 */
final class Look {
    static boolean night;
    static float density = 1;
    static int background, card, onFill, onText, text, muted, accent, link, track, outline, rail, railOn, danger,
            dangerText, halo, mark;
    static String accentKey = Accent.CAR;
    static int lightRgb = -1;

    private Look() { }

    /** Reads the theme and the highlight choice. Call before the activity's views are made. */
    static void load(Activity a) {
        int ui = a.getResources().getConfiguration().uiMode & Configuration.UI_MODE_NIGHT_MASK;
        night = ui == Configuration.UI_MODE_NIGHT_YES;
        density = a.getResources().getDisplayMetrics().density;
        background = night ? 0xFF161618 : 0xFFF0F0F0;
        card = night ? 0xFF232529 : 0xFFFFFFFF;
        text = night ? 0xFFC3CDD3 : 0xFF3F5359;
        muted = night ? 0xFF95A1A8 : 0xFF5C6F75;
        track = night ? 0xFF3A3F47 : 0xFFC8CFD3;
        outline = night ? 0xFF5A616B : 0xFFB9C2C7;
        rail = night ? 0xFF1C1E21 : 0xFFE4E8EA;
        danger = night ? 0xFF8C1D18 : 0xFFB3261E;
        dangerText = night ? 0xFFFFDAD6 : 0xFFFFFFFF;
        mark = night ? 0xFFFFFFFF : text;
        SharedPreferences p = a.getSharedPreferences("ui", Context.MODE_PRIVATE);
        highlight(Accent.clean(p.getString("accent", Accent.CAR)), p.getInt("light_rgb", -1));
    }

    /** The highlight colour from now on: a choice, and the light's colour for Match light. True when it looks different. */
    static boolean highlight(String key, int light) {
        int before = accent, fill = onFill;
        accentKey = key;
        lightRgb = light;
        int[] four = Accent.derive(highlightRgb(), night);
        accent = four[0];
        onFill = four[1];
        onText = four[2];
        railOn = four[3];
        link = night ? accent : Accent.readable(accent, Accent.DAY_RAIL, 4.5, 0xFF000000);
        halo = 0xFF000000 | (scaled(accent >> 16) << 16) | (scaled(accent >> 8) << 8) | scaled(accent);
        return accent != before || onFill != fill;
    }

    // ---- the highlight colour on what's already on screen

    /** the tag a view's colouring is kept under (Android wants an ID above 0x01FFFFFF) */
    private static final int TINT = 0x02000001;

    /** colours a view with the highlight colour: now, and again each time retint finds it; null: no longer */
    static <V extends View> V tint(V v, Runnable paint) {
        v.setTag(TINT, paint);
        if (paint != null) paint.run();
        return v;
    }

    /** a view that reads the highlight colour as it draws */
    static void drawsAccent(final View v) {
        tint(v, new Runnable() {
            @Override public void run() { v.invalidate(); }
        });
    }

    /** every view from here down in the highlight colour as it is now. Nothing is made again, moved or measured, so the
        page can follow the light without a flicker, also under a finger */
    static void retint(View v) {
        Object paint = v.getTag(TINT);
        if (paint != null) ((Runnable) paint).run();
        if (!(v instanceof ViewGroup)) return;
        ViewGroup g = (ViewGroup) v;
        for (int i = 0; i < g.getChildCount(); i++) retint(g.getChildAt(i));
    }

    /** words that can be touched: in the highlight colour, darkened by day until they read */
    static TextView linked(final TextView t) {
        return tint(t, new Runnable() {
            @Override public void run() { t.setTextColor(link); }
        });
    }

    /** the colour the highlight is made from: -1 for the car's teal, the light's colour for Match light, else the pick */
    private static int highlightRgb() {
        if (accentKey.equals(Accent.CAR)) return -1;
        if (accentKey.equals(Accent.LIGHT)) return lightRgb;
        try { return Integer.parseInt(accentKey, 16) & 0xFFFFFF; } catch (NumberFormatException e) { return -1; }
    }

    private static int scaled(int channel) {
        return (int) Math.round((channel & 255) * 0.70);
    }

    static int dp(float v) {
        return Math.round(v * density);
    }

    static TextView words(Context c, String s, float sp, int colour) {
        TextView t = new TextView(c);
        t.setText(s);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp);
        t.setTextColor(colour);
        return t;
    }

    /** a rounded box: fill, an outline (width 0 for none) and the corner radius, in dp */
    static GradientDrawable box(int fill, int stroke, float strokeDp, float radiusDp) {
        GradientDrawable g = new GradientDrawable();
        g.setColor(fill);
        if (strokeDp > 0) g.setStroke(Math.max(1, dp(strokeDp)), stroke);
        g.setCornerRadius(dp(radiusDp));
        return g;
    }

    // ---- what can be pressed

    /**
     * The box behind anything that can be pressed: it shows the press, and takes a new colour in place, so a button
     * keeps one for good. `inset` keeps it clear of the view's edge, where the touch area is larger than the box.
     */
    static final class Plate extends Drawable {
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF r = new RectF();
        private final float radius, inset;
        private final int restFill, restLine;
        private int fill, line;
        private boolean pressed, ring;

        Plate(int fill, int line, float radiusDp, float insetDp) {
            this.fill = restFill = fill;
            this.line = restLine = line;
            radius = radiusDp * density;
            inset = insetDp * density;
        }

        void paint(int fill, int line) {
            if (fill == this.fill && line == this.line) return;
            this.fill = fill;
            this.line = line;
            invalidateSelf();
        }

        void rest() {
            ring = false;
            paint(restFill, restLine);
        }

        /** picked of several colours: a heavy ring in the text's colour, as a fill would hide what it is */
        void picked() {
            ring = true;
            paint(restFill, text);
        }

        @Override public boolean isStateful() { return true; }

        @Override protected boolean onStateChange(int[] state) {
            boolean now = false;
            for (int s : state) now |= s == android.R.attr.state_pressed;
            if (now == pressed) return false;
            pressed = now;
            invalidateSelf();
            return true;
        }

        @Override public void draw(Canvas c) {
            int f = !pressed ? fill : fill == 0 ? (text & 0xFFFFFF) | 0x26000000 : Accent.mix(fill, text, 0.18);
            r.set(getBounds());
            r.inset(inset, inset);
            if (f != 0) {
                p.setStyle(Paint.Style.FILL);
                p.setColor(f);
                c.drawRoundRect(r, radius, radius, p);
            }
            if (line == 0) return;
            float w = Math.max(1, ring ? 3 * density : density);
            r.inset(w / 2, w / 2);
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(w);
            p.setColor(line);
            c.drawRoundRect(r, radius, radius, p);
        }

        @Override public void setAlpha(int alpha) { }

        @Override public void setColorFilter(ColorFilter cf) { }

        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }

    /** a label that can be pressed, centred on its plate */
    static TextView press(Context c, String label, float sp, Plate plate) {
        TextView t = words(c, label, sp, text);
        t.setGravity(Gravity.CENTER);
        t.setSingleLine(true);
        t.setBackgroundDrawable(plate);
        t.setClickable(true);
        return t;
    }

    /** the one chosen of several: filled with the highlight colour and bold; or not (again) */
    static TextView choose(final TextView t, boolean chosen) {
        final Plate plate = (Plate) t.getBackground();
        t.setTypeface(chosen ? Typeface.DEFAULT_BOLD : Typeface.DEFAULT);
        if (chosen) return tint(t, new Runnable() {
            @Override public void run() {
                t.setTextColor(onText);
                plate.paint(onFill, 0);
            }
        });
        tint(t, null);
        t.setTextColor(text);
        plate.rest();
        return t;
    }

    /** a button; "primary" in the highlight colour's fill */
    static TextView button(Context c, String label, boolean primary) {
        TextView b = press(c, label, 18, new Plate(card, outline, 12, 0));
        return primary ? choose(b, true) : b;
    }
}
