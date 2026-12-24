package ambientplus.app;


import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.view.MotionEvent;
import android.view.View;

/**
 * Every colour picker: a row of named colours (those this car's wheel has), then the lamp's 64 colours, 16 across and
 * 4 down, in the car's own wheel order. One view draws it all, and a pick only draws it again.
 *
 * Everything is drawn inside the view's own bounds, the outer cells flush with its edges: the selected cell's ring lies
 * on the cell itself, so nothing is clipped at any width. Cells grow with the width (up to 52 dp tall) and never shrink
 * below 40 dp, which keeps them large enough to hit while seated.
 */
final class ColourGrid extends View {
    interface Pick { void pick(int index); }

    private static final int COLS = 16, ROWS = 4;
    private static final int NAMES_DP = 40, NAMES_GAP_DP = 8, GAP_DP = 6;
    private final int[] colours;
    private final int[] named = new int[NamedColours.NAMES.length], place = new int[named.length];
    private int names;                   // how many named colours the wheel has: named[] their place in NAMES, place[] on it
    private int selected;
    private final Pick pick;
    private final float d;
    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG), ring = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF r = new RectF();
    private final Path tick = new Path();
    private int down = -1;               // the wheel index under the finger, plus 64 for a named one

    ColourGrid(Context c, int[] colours, int[] match, int selected, Pick pick) {
        super(c);
        this.colours = colours;
        this.selected = selected;
        this.pick = pick;
        for (int k = 0; k < match.length; k++) {
            if (match[k] < 0) continue;
            named[names] = k;
            place[names++] = match[k];
        }
        d = c.getResources().getDisplayMetrics().density;
        ring.setStyle(Paint.Style.STROKE);
        ring.setStrokeCap(Paint.Cap.ROUND);
        ring.setStrokeJoin(Paint.Join.ROUND);
        setContentDescription("Color choices");
    }

    void select(int i) {
        if (i == selected) return;
        selected = i;
        invalidate();
    }

    private float cellH(float w) {
        return Math.max(40 * d, Math.min(52 * d, w / COLS * 0.72f));
    }

    private float gridTop() { return names == 0 ? 0 : (NAMES_DP + NAMES_GAP_DP) * d; }

    @Override protected void onMeasure(int wSpec, int hSpec) {
        int w = MeasureSpec.getSize(wSpec);
        setMeasuredDimension(w, Math.round(gridTop() + ROWS * cellH(w) - GAP_DP * d));
    }

    /** the wheel index at a point (64 more on the named row), or -1 */
    private int indexAt(float x, float y) {
        if (x < 0 || y < 0 || x >= getWidth()) return -1;
        if (y < gridTop()) return 64 + place[Math.min(names - 1, (int) (x / (getWidth() / (float) names)))];
        int col = (int) (x / (getWidth() / (float) COLS)), row = (int) ((y - gridTop()) / cellH(getWidth()));
        return col >= COLS || row >= ROWS ? -1 : row * COLS + col;
    }

    private void hold(int i) {
        if (i == down) return;
        down = i;
        invalidate();
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        int a = e.getActionMasked();
        if (a == MotionEvent.ACTION_DOWN) {
            hold(indexAt(e.getX(), e.getY()));
        } else if (a == MotionEvent.ACTION_UP) {
            int i = indexAt(e.getX(), e.getY());
            boolean same = i >= 0 && i == down;
            hold(-1);
            if (same) {
                playSoundEffect(android.view.SoundEffectConstants.CLICK);
                select(i & 63);
                if (pick != null) pick.pick(i & 63);
            }
        } else if (a == MotionEvent.ACTION_CANCEL) {
            hold(-1);
        }
        return true;
    }

    @Override protected void onDraw(Canvas c) {
        drawNames(c);
        float gap = GAP_DP * d, cw = (getWidth() + gap) / COLS, ch = cellH(getWidth()), rad = 7 * d, top = gridTop();
        fill.setStyle(Paint.Style.FILL);
        for (int i = 0; i < COLS * ROWS && i < colours.length; i++) {
            float x = (i % COLS) * cw, y = top + (i / COLS) * ch;
            r.set(x, y, x + cw - gap, y + ch - gap);
            fill.setColor(colours[i]);
            c.drawRoundRect(r, rad, rad, fill);
            if (!Look.night && Wheel.paleColour(colours[i])) {       // or it's lost on the light page
                ring.setColor(Look.outline);
                ring.setStrokeWidth(d);
                r.inset(d / 2, d / 2);
                c.drawRoundRect(r, rad, rad, ring);
                r.inset(-d / 2, -d / 2);
            }
            if (i != selected && i != down) continue;
            // the pick: a ring in the text colour on the cell's edge, kept apart from its colour by a line of the page's,
            // and a tick in the colour that reads best on it; under the finger, the ring alone
            ring.setColor(Look.background);
            ring.setStrokeWidth(5 * d);
            r.inset(2.5f * d, 2.5f * d);
            c.drawRoundRect(r, rad - 2 * d, rad - 2 * d, ring);
            ring.setColor(Look.text);
            ring.setStrokeWidth(3 * d);
            r.inset(-d, -d);
            c.drawRoundRect(r, rad - d, rad - d, ring);
            if (i != selected) continue;
            ring.setColor(onColour(colours[i]));
            ring.setStrokeWidth(3.2f * d);
            float cx = x + (cw - gap) / 2, cy = y + (ch - gap) / 2, s = Math.min(cw, ch) * 0.2f;
            tick.reset();
            tick.moveTo(cx - s, cy);
            tick.lineTo(cx - s * 0.3f, cy + s * 0.7f);
            tick.lineTo(cx + s, cy - s * 0.6f);
            c.drawPath(tick, ring);
        }
    }

    /** the named colours: a dot and its name each, in a frame */
    private void drawNames(Canvas c) {
        if (names == 0) return;
        float space = GAP_DP * d, w = (getWidth() + space) / names, h = NAMES_DP * d;
        fill.setTextSize(15 * getResources().getDisplayMetrics().scaledDensity);
        for (int k = 0; k < names; k++) {
            boolean on = place[k] == selected || down == 64 + place[k];
            float line = (on ? 2.5f : 1) * d, x = k * w;
            r.set(x + line / 2, line / 2, x + w - space - line / 2, h - line / 2);
            fill.setColor(Look.card);
            c.drawRoundRect(r, h / 2, h / 2, fill);
            ring.setColor(on ? Look.text : Look.outline);
            ring.setStrokeWidth(line);
            c.drawRoundRect(r, h / 2, h / 2, ring);
            String name = NamedColours.NAMES[named[k]];
            float dot = 7 * d, gap = 7 * d, left = x + (w - space - 2 * dot - gap - fill.measureText(name)) / 2;
            fill.setColor(colours[place[k]]);
            c.drawCircle(left + dot, h / 2, dot, fill);
            ring.setColor(Look.outline);
            ring.setStrokeWidth(d);
            c.drawCircle(left + dot, h / 2, dot, ring);
            fill.setColor(Look.text);
            c.drawText(name, left + 2 * dot + gap, h / 2 - (fill.ascent() + fill.descent()) / 2, fill);
        }
    }

    /** Black or white, whichever reads better on c. */
    static int onColour(int c) {
        double y = 0.2126 * ((c >> 16) & 255) + 0.7152 * ((c >> 8) & 255) + 0.0722 * (c & 255);
        return y > 150 ? 0xFF111111 : 0xFFFFFFFF;
    }
}
