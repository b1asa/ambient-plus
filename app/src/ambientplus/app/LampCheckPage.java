// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import android.content.Context;
import android.graphics.Typeface;
import android.os.Handler;
import android.os.SystemClock;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.io.File;
import java.util.LinkedHashMap;
import java.util.Map;

/**
 * Settings > Lamp check and report. The daemon does the test (red, green, blue, then three brightness levels, then the
 * owner's light back); this page asks for it through files/diag/request, follows files/diag/result, asks what the
 * owner saw, and shows the verdict with a QR code of the summary. Everything else in the report the daemon gathers by
 * itself. Leaving the page only stops the polling: the test carries on in the daemon, which puts the light back by itself.
 */
final class LampCheckPage extends LinearLayout {
    interface Exit {
        void close();
    }

    private static final long START_MS = 12000, TEST_MS = 60000, SAVE_MS = 8000, POLL_MS = 500;
    private static final int INTRO = 0, TEST = 1, ASK = 2, RESULT = 3;
    /** the daemon's stages, what each is called, and the colour its swatch shows (0 = the owner's own) */
    private static final String[] STAGE = {"start", "red", "green", "blue", "low", "high", "mid", "restoring"};
    private static final String[] STAGE_NAME = {"Your color, noted first", "Red", "Green", "Blue",
            "Dim: level 1", "Bright: level 10", "In between: level 5", "Your color and brightness, put back"};
    private static final int[] STAGE_SWATCH = {0, 0xFFFE0145, 0xFF75DF62, 0xFF1043F4, 0x40FFFFFF, 0xFFFFFFFF,
            0x99FFFFFF, 0};

    private final File diag, request, result, palette;
    private final Exit exit;
    private final Handler handler = new Handler();
    private int phase = INTRO;
    private long since;
    private boolean polling, saving, started;
    private String sawColour, sawBrightness;
    private Map<String, String> found = new LinkedHashMap<String, String>();
    private TextView status, usb, saveAgain;
    private LinearLayout steps;

    private final Runnable poll = new Runnable() {
        @Override public void run() {
            if (!polling) return;
            check();
            if (polling) handler.postDelayed(this, POLL_MS);
        }
    };

    LampCheckPage(Context c, File files, Exit exit) {
        super(c);
        setOrientation(VERTICAL);
        this.exit = exit;
        diag = new File(files, "diag");
        request = new File(diag, "request");
        result = new File(diag, "result");
        palette = new File(new File(files, "settings"), "palette");
        intro();
    }

    void pause() {
        polling = false;
        handler.removeCallbacks(poll);
    }

    void resume() {
        if (!started || (phase != TEST && !saving)) return;
        polling = true;
        handler.removeCallbacks(poll);
        handler.post(poll);
    }

    private void startPolling() {
        since = SystemClock.uptimeMillis();
        polling = true;
        handler.removeCallbacks(poll);
        handler.postDelayed(poll, POLL_MS);
    }

    // ---- pieces

    private TextView say(String s, float sp, int colour) {
        TextView t = Look.words(getContext(), s, sp, colour);
        addView(t);
        return t;
    }

    private TextView heading(String s) {
        TextView t = say(s, 22, Look.text);
        t.setTypeface(Typeface.DEFAULT_BOLD);
        t.setPadding(0, Look.dp(4), 0, Look.dp(8));
        return t;
    }

    private TextView button(ViewGroup row, String label, boolean primary, int wDp, int leftDp, View.OnClickListener l) {
        TextView b = Look.button(getContext(), label, primary);
        b.setOnClickListener(l);
        LayoutParams lp = wDp > 0 ? new LayoutParams(Look.dp(wDp), Look.dp(56)) : new LayoutParams(0, Look.dp(52), 1);
        lp.leftMargin = Look.dp(leftDp);
        row.addView(b, lp);
        return b;
    }

    private LinearLayout row(int topDp) {
        LinearLayout r = new LinearLayout(getContext());
        r.setGravity(Gravity.CENTER_VERTICAL);
        LayoutParams lp = new LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.topMargin = Look.dp(topDp);
        addView(r, lp);
        return r;
    }

    // ---- 1. what the test does

    private void intro() {
        phase = INTRO;
        removeAllViews();
        TextView what = say("First, check the ambient light, while parked.\n\nFor about 15 seconds the light turns red, "
                + "green and blue, then goes to low, high and middle brightness. Watch it: you'll be asked what you "
                + "saw. Your own color and brightness come back at the end.\n\nThen this screen shows what it found, "
                + "with a code to scan with your phone. The full report goes on a USB stick, if one is plugged in. If "
                + "the music is the problem, leave it playing. Nothing is sent anywhere.", 16, Look.text);
        what.setLineSpacing(0, 1.15f);
        what.setMaxWidth(Look.dp(700));
        what.setPadding(0, Look.dp(12), 0, 0);
        what.setLayoutParams(new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT));   // or it's as wide as the page
        LinearLayout r = row(16);
        button(r, "Start the test", true, 220, 0, new OnClickListener() {
            @Override public void onClick(View v) { startTest(); }
        });
        button(r, "Close", false, 140, 10, new OnClickListener() {
            @Override public void onClick(View v) { exit.close(); }
        });
    }

    // ---- 2. the test

    private void startTest() {
        diag.mkdirs();
        result.delete();
        sawColour = null;
        sawBrightness = null;
        found = new LinkedHashMap<String, String>();
        Store.put(request, "test");
        started = true;
        saving = false;
        phase = TEST;
        removeAllViews();
        heading("Watch the ambient light");
        status = Look.linked(say("Starting\u2026", 18, Look.link));
        steps = new LinearLayout(getContext());
        steps.setOrientation(VERTICAL);
        addView(steps);
        drawSteps(-1, -1);
        startPolling();
    }

    private void drawSteps(int current, int userColour) {
        steps.removeAllViews();
        for (int i = 0; i < STAGE.length; i++) {
            LinearLayout r = new LinearLayout(getContext());
            r.setGravity(Gravity.CENTER_VERTICAL);
            r.setPadding(0, Look.dp(3), 0, Look.dp(3));
            View swatch = new View(getContext());
            int colour = STAGE_SWATCH[i] != 0 ? STAGE_SWATCH[i] : userColour >= 0 ? 0xFF000000 | userColour : 0;
            swatch.setBackgroundDrawable(Look.box(colour, Look.outline, 1, 4));
            r.addView(swatch, new LayoutParams(Look.dp(22), Look.dp(22)));
            boolean done = current >= 0 && i <= current;
            TextView name = Look.words(getContext(), (done ? "\u2713  " : "") + STAGE_NAME[i], 18,
                    i == current ? Look.link : i < current ? Look.text : Look.muted);
            if (i == current) Look.linked(name).setTypeface(Typeface.DEFAULT_BOLD);
            name.setPadding(Look.dp(14), 0, 0, 0);
            r.addView(name);
            steps.addView(r);
        }
    }

    /** "r,g,b,..." as rgb, or -1 */
    private static int userColour(String user) {
        if (user == null) return -1;
        String[] p = user.split(",");
        if (p.length < 3) return -1;
        try {
            int rgb = 0;
            for (int i = 0; i < 3; i++) rgb = rgb << 8 | Math.min(255, Integer.parseInt(p[i].trim()));
            return rgb;
        } catch (NumberFormatException e) {
            return -1;
        }
    }

    private void check() {
        Map<String, String> r = LampCheck.parse(readAll(result));
        long elapsed = SystemClock.uptimeMillis() - since;
        if (phase == TEST) {
            String stage = r.get("stage");
            if (stage == null) {
                if (elapsed > START_MS) {
                    request.delete();
                    pause();
                    found = r;
                    showResult();
                }
                return;
            }
            found = r;
            if (stage.equals("done") || stage.equals("saved") || elapsed > TEST_MS) {
                pause();
                ask();
                return;
            }
            for (int i = 0; i < STAGE.length; i++) {
                if (!STAGE[i].equals(stage)) continue;
                status.setText(i == 0 ? "Starting\u2026" : stage.equals("restoring") ? "Almost done"
                        : "The light should now show:");
                drawSteps(i, userColour(r.get("user")));
            }
        } else if (saving) {
            if ("saved".equals(r.get("stage"))) {
                pause();
                saved(r);
            } else if (elapsed > SAVE_MS) {
                pause();
                saved(new LinkedHashMap<String, String>());
            }
        }
    }

    private static String readAll(File f) {
        StringBuilder b = new StringBuilder();
        try {
            java.io.BufferedReader r = new java.io.BufferedReader(new java.io.FileReader(f));
            try {
                for (String line; (line = r.readLine()) != null; ) b.append(line).append('\n');
            } finally {
                r.close();
            }
        } catch (java.io.IOException e) {
            return null;
        }
        return b.toString();
    }

    // ---- 3. what the owner saw

    private void ask() {
        phase = ASK;
        removeAllViews();
        heading("What did you see?");
        question("Did the color change?", true);
        question("Did the brightness change?", false);
        LinearLayout r = row(18);
        button(r, "Test again", false, 200, 0, new OnClickListener() {
            @Override public void onClick(View v) { startTest(); }
        });
    }

    private void question(String q, final boolean colour) {
        LinearLayout r = row(10);
        TextView t = Look.words(getContext(), q, 18, Look.text);
        r.addView(t, new LayoutParams(Look.dp(330), ViewGroup.LayoutParams.WRAP_CONTENT));
        String given = colour ? sawColour : sawBrightness;
        for (final String a : new String[] {"yes", "no"}) {
            button(r, a.equals("yes") ? "Yes" : "No", a.equals(given), 110, a.equals("yes") ? 0 : 10, new OnClickListener() {
                @Override public void onClick(View v) {
                    if (colour) sawColour = a; else sawBrightness = a;
                    if (sawColour != null && sawBrightness != null) showResult(); else ask();
                }
            });
        }
    }

    // ---- 4. the verdict

    private void showResult() {
        phase = RESULT;
        removeAllViews();
        LampCheck v = new LampCheck(found, sawColour, sawBrightness);
        if (v.otherWheel() != null && Store.put(palette, v.otherWheel())) Wheel.choose(palette.getParentFile());
        LinearLayout both = new LinearLayout(getContext());
        addView(both);
        LinearLayout left = new LinearLayout(getContext());
        left.setOrientation(VERTICAL);
        both.addView(left, new LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
        TextView h = Look.words(getContext(), v.heading, 22, Look.text);
        h.setTypeface(Typeface.DEFAULT_BOLD);
        left.addView(h);
        left.addView(Look.words(getContext(), v.detail, 16, Look.text));
        TextView code = Look.words(getContext(), "The code holds this summary as text. Scan it with your phone to keep "
                + "it or pass it on.", 16, Look.text);
        code.setPadding(0, Look.dp(12), 0, 0);
        left.addView(code);
        boolean answered = found.containsKey("stage");
        usb = Look.words(getContext(), "", 15, Look.muted);
        usb.setPadding(0, Look.dp(10), 0, 0);
        left.addView(usb);
        LinearLayout buttons = new LinearLayout(getContext());
        LayoutParams bp = new LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        bp.topMargin = Look.dp(14);
        left.addView(buttons, bp);
        saveAgain = button(buttons, "Save to USB", true, 0, 0, new OnClickListener() {
            @Override public void onClick(View x) { save(); }
        });
        ((LayoutParams) saveAgain.getLayoutParams()).rightMargin = Look.dp(8);
        saveAgain.setVisibility(GONE);
        button(buttons, "Test again", false, 0, 0, new OnClickListener() {
            @Override public void onClick(View x) { pause(); saving = false; intro(); }
        });
        button(buttons, "Close", false, 0, 8, new OnClickListener() {
            @Override public void onClick(View x) { exit.close(); }
        });
        QrImage qr = new QrImage(getContext());
        qr.show(v.shareText());
        LayoutParams qp = new LayoutParams(Look.dp(390), Look.dp(390));
        qp.leftMargin = Look.dp(16);
        both.addView(qr, qp);
        if (answered) save();
    }

    /** asks the daemon for the full report; the test's findings are still there, so a stick plugged in later is enough */
    private void save() {
        if (saving) return;
        usb.setText("Saving the full report\u2026");
        saveAgain.setVisibility(GONE);
        result.delete();
        Store.put(request, "save colour=" + (sawColour == null ? "unknown" : sawColour) + " bright="
                + (sawBrightness == null ? "unknown" : sawBrightness));
        saving = true;
        startPolling();
    }

    private void saved(Map<String, String> r) {
        saving = false;
        usb.setText(usbLine(r));
        String stick = r.get("usb");
        saveAgain.setVisibility(stick == null || stick.equals("none") ? VISIBLE : GONE);
    }

    private static String usbLine(Map<String, String> r) {
        String stick = r.get("usb");
        if (stick != null && !stick.equals("none"))
            return "The full report is saved on your USB stick, in the folder \"Ambient+ reports\".";
        if ("1".equals(r.get("kept"))) return "To save the full report too, plug in a USB stick and press Save to USB.";
        return "The full report couldn't be saved; the summary shown is complete.";
    }
}
