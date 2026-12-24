// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import android.content.Context;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.CompoundButton;
import android.widget.LinearLayout;
import android.widget.TextView;

/**
 * The rows pages are made of. The screen is four times as wide as a page is tall, so a setting's name stands at the
 * left and its controls at the right of it, rather than under each other. What only needs new colours when it's touched
 * (the choices, the colour cells) changes in place: making the page again is slow on the head unit.
 */
final class Rows {
    interface Pick {
        void picked(int index);
    }

    interface Choice {
        void chose(String value);
    }

    /** the names' column, and the height a name is centred in: that of the control beside it */
    static final int NAME_DP = 172, LINE_DP = 48;

    private final Context c;
    private LinearLayout page;
    /** where the next row goes: the right side of the setting begun last, or the whole width */
    LinearLayout column;
    private boolean slid;                // the last thing added was a slider

    Rows(Context c) {
        this.c = c;
    }

    void start(LinearLayout page) {
        this.page = column = page;
    }

    static LinearLayout.LayoutParams wide(int topDp) {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.topMargin = Look.dp(topDp);
        return lp;
    }

    /** an equal share of a row: weight 1, the given height (0 = wrap), and a left gap */
    static LinearLayout.LayoutParams share(int heightDp, int leftDp) {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0,
                heightDp > 0 ? Look.dp(heightDp) : ViewGroup.LayoutParams.WRAP_CONTENT, 1);
        lp.leftMargin = Look.dp(leftDp);
        return lp;
    }

    /** a view's own size, and a left gap */
    static LinearLayout.LayoutParams own(int leftDp) {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.leftMargin = Look.dp(leftDp);
        return lp;
    }

    <T extends View> T add(T v, int topDp) {
        column.addView(v, wide(topDp));
        slid = false;
        return v;
    }

    private LinearLayout line() {
        LinearLayout row = new LinearLayout(c);
        row.setBaselineAligned(false);
        row.setGravity(Gravity.CENTER_VERTICAL);
        return row;
    }

    // ---- names

    /** a setting: its name at the left; what is added from here on goes to the right of it */
    void setting(String name) {
        LinearLayout row = new LinearLayout(c);
        row.setBaselineAligned(false);
        TextView t = Look.words(c, name, 16, Look.text);
        t.setTypeface(Typeface.DEFAULT_BOLD);
        t.setGravity(Gravity.CENTER_VERTICAL);
        t.setMinHeight(Look.dp(LINE_DP));
        t.setPadding(0, 0, Look.dp(12), 0);
        row.addView(t, new LinearLayout.LayoutParams(Look.dp(NAME_DP), ViewGroup.LayoutParams.WRAP_CONTENT));
        column = new LinearLayout(c);
        column.setOrientation(LinearLayout.VERTICAL);
        row.addView(column, share(0, 0));
        page.addView(row, wide(10));
    }

    /** what is added from here on takes the page's whole width */
    void full() {
        column = page;
    }

    /** a heading over a full-width part of the page */
    void heading(String s) {
        full();
        TextView t = Look.words(c, s, 16, Look.text);
        t.setTypeface(Typeface.DEFAULT_BOLD);
        add(t, 18);
    }

    // ---- words

    /** what the control above it does. A slider's line is thin in a tall row, so its words move up to it */
    TextView explain(String s) {
        TextView t = Look.words(c, s, 15, Look.muted);
        t.setPadding(0, Look.dp(4), 0, Look.dp(2));
        return add(t, slid ? -8 : 0);
    }

    /** text to read rather than to act on, in lines short enough for it */
    TextView para(String s) {
        TextView t = Look.words(c, s, 16, Look.text);
        t.setLineSpacing(0, 1.15f);
        t.setMaxWidth(Look.dp(700));
        t.setPadding(0, Look.dp(12), 0, Look.dp(4));
        column.addView(t, own(0));             // as wide as its text, up to the maximum
        return t;
    }

    // ---- controls

    /** what a switch does, and the switch at the right end. The whole row turns it */
    Toggle toggleRow(String name, String what, boolean on, CompoundButton.OnCheckedChangeListener l) {
        LinearLayout row = line();
        row.setMinimumHeight(Look.dp(LINE_DP));
        row.addView(Look.words(c, what, 15, Look.muted), share(0, 0));
        final Toggle t = new Toggle(c, on, name);
        t.setOnCheckedChangeListener(l);
        row.addView(t, own(24));
        row.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { if (t.isEnabled()) t.toggle(); }
        });
        add(row, 0);
        return t;
    }

    /** a value, then the slider that sets it */
    LinearLayout sliderRow(TextView value, int valueDp, Slider s) {
        LinearLayout row = line();
        value.setTypeface(Typeface.DEFAULT_BOLD);
        value.setSingleLine(true);
        row.addView(value, new LinearLayout.LayoutParams(Look.dp(valueDp), ViewGroup.LayoutParams.WRAP_CONTENT));
        row.addView(s, share(LINE_DP, 0));
        add(row, 0);
        slid = true;
        return row;
    }

    /** one of a few, side by side in one frame; the chosen one's explanation, if it has one, under them */
    Segments choice(String[][] options, String current, Choice l) {
        Segments s = new Segments(c, options, current, l);
        add(s, 0);
        if (options[0].length > 2) {
            s.why = explain("");
            s.show(current);
        }
        return s;
    }

    /** {value, label[, what it does]} each. Choosing one repaints the two that change */
    static final class Segments extends LinearLayout {
        private final String[][] options;
        private final TextView[] parts;
        private TextView why;
        private String current;

        Segments(Context c, String[][] options, String current, final Choice l) {
            super(c);
            this.options = options;
            this.current = current;
            parts = new TextView[options.length];
            setBaselineAligned(false);
            setBackgroundDrawable(new Look.Plate(Look.card, Look.outline, 12, 0));
            for (int i = 0; i < options.length; i++) {
                final String v = options[i][0];
                parts[i] = Look.press(c, options[i][1], 17, new Look.Plate(0, 0, 9, 3));
                if (v.equals(current)) Look.choose(parts[i], true);
                parts[i].setOnClickListener(new OnClickListener() {
                    @Override public void onClick(View x) {
                        if (v.equals(Segments.this.current)) return;
                        show(v);
                        l.chose(v);
                    }
                });
                addView(parts[i], share(LINE_DP, 0));
            }
        }

        void show(String value) {
            for (int i = 0; i < parts.length; i++) {
                boolean on = options[i][0].equals(value);
                if (on != options[i][0].equals(current)) Look.choose(parts[i], on);
                if (on && why != null) why.setText(options[i][2]);
            }
            current = value;
        }

        /** the explanations again, after something they name has changed */
        void explain(String[] what) {
            for (int i = 0; i < parts.length; i++) options[i][2] = what[i];
            show(current);
        }
    }

    /** a card that opens something; a row holds one or two */
    View action(String title, String sub, View.OnClickListener l) {
        LinearLayout card = new LinearLayout(c);
        card.setOrientation(LinearLayout.VERTICAL);
        if (sub == null) card.setGravity(Gravity.CENTER_VERTICAL);
        card.setPadding(Look.dp(16), Look.dp(8), Look.dp(16), Look.dp(10));
        card.setMinimumHeight(Look.dp(LINE_DP));
        card.setBackgroundDrawable(new Look.Plate(Look.card, Look.outline, 12, 0));
        card.addView(Look.linked(Look.words(c, title, 17, Look.link)));
        if (sub != null) card.addView(Look.words(c, sub, 15, Look.muted));
        card.setOnClickListener(l);
        return card;
    }

    void actions(View... cards) {
        LinearLayout row = new LinearLayout(c);
        row.setBaselineAligned(false);
        for (int i = 0; i < cards.length; i++) {
            LinearLayout.LayoutParams lp = share(0, i == 0 ? 0 : 10);
            lp.height = ViewGroup.LayoutParams.MATCH_PARENT;
            row.addView(cards[i], lp);
        }
        add(row, column == page ? 16 : 4);
    }

    // ---- colours

    /** a left-to-right gradient bar */
    View strip(int[] colours, int heightDp, int topDp) {
        View v = new View(c);
        GradientDrawable g = new GradientDrawable(GradientDrawable.Orientation.LEFT_RIGHT, colours);
        g.setCornerRadius(Look.dp(8));
        v.setBackgroundDrawable(g);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, Look.dp(heightDp));
        lp.topMargin = Look.dp(topDp);
        column.addView(v, lp);
        return v;
    }

    static Drawable swatch(int colour) {
        return Look.box(colour, Look.outline, Wheel.paleColour(colour) ? 1 : 0, 6);
    }

    /** named colours side by side, one of them picked: a swatch each, its name and perhaps a line under that */
    static final class Cells extends LinearLayout {
        private final Look.Plate[] plates;
        private final View[] swatches;
        private int at;

        Cells(Context c, String[] names, String[] under, int[] colours, int swatchDp, int picked, final Pick l) {
            super(c);
            setBaselineAligned(false);
            plates = new Look.Plate[names.length];
            swatches = new View[names.length];
            boolean many = names.length > 6;
            for (int i = 0; i < names.length; i++) {
                final int k = i;
                LinearLayout cell = new LinearLayout(c);
                cell.setOrientation(VERTICAL);
                cell.setPadding(Look.dp(7), Look.dp(7), Look.dp(7), Look.dp(5));
                plates[i] = new Look.Plate(Look.card, Look.outline, 10, 0);
                cell.setBackgroundDrawable(plates[i]);
                swatches[i] = new View(c);
                swatches[i].setBackgroundDrawable(swatch(colours[i]));
                cell.addView(swatches[i], new LayoutParams(LayoutParams.MATCH_PARENT, Look.dp(swatchDp)));
                TextView t = name(c, names[i], many ? 14 : 16, Look.text);
                t.setPadding(0, Look.dp(3), 0, 0);
                cell.addView(t);
                if (under != null) cell.addView(name(c, under[i], many ? 11 : 13, Look.muted));
                cell.setContentDescription(names[i]);
                cell.setOnClickListener(new OnClickListener() {
                    @Override public void onClick(View v) {
                        if (k == at) return;
                        pick(k);
                        l.picked(k);
                    }
                });
                addView(cell, share(0, i == 0 ? 0 : 6));
            }
            at = -1;
            pick(picked);
        }

        private static TextView name(Context c, String s, float sp, int colour) {
            TextView t = Look.words(c, s, sp, colour);
            t.setGravity(Gravity.CENTER);
            t.setSingleLine(true);
            t.setEllipsize(TextUtils.TruncateAt.END);
            return t;
        }

        void pick(int i) {
            if (at >= 0) plates[at].rest();
            at = i;
            if (i >= 0) plates[i].picked();
        }

        void colour(int i, int rgb) { swatches[i].setBackgroundDrawable(swatch(rgb)); }
    }

    Cells cells(String[] names, String[] under, int[] colours, int picked, Pick l) {
        return add(new Cells(c, names, under, colours, 24, picked, l), 0);
    }

    /** every colour picker: the named colours the wheel has, then the whole wheel */
    ColourGrid palette(int current, final Pick l) {
        int[] all = new int[64];
        for (int i = 0; i < 64; i++) all[i] = Wheel.rgb(i);
        return add(new ColourGrid(c, all, NamedColours.match(Wheel.red, Wheel.green, Wheel.blue), current,
                new ColourGrid.Pick() {
                    @Override public void pick(int i) { l.picked(i); }
                }), 8);
    }
}
