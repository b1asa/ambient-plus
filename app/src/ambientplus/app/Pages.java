// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import android.graphics.Bitmap;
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

import java.io.File;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;

/** The page under the mode bar: what each mode, Settings, About and the licenses show. */
final class Pages {
    /** kept across the car's day/night restarts of the activity */
    static int place = -1;               // the place on screen; -1 = the current mode's
    static boolean fineTuning;
    static int effectCell, gaugeCell, bandSel;

    private static final int COVER_DP = 76;   // the album art beside its colours: about two lines of text tall
    private static final int VALUE_DP = 68;   // a slider's value, up to "100%"

    private final LightsActivity a;
    private final Rows r;

    Pages(LightsActivity a) {
        this.a = a;
        r = new Rows(a);
    }

    private Map<String, String> cfg() { return a.store.cfg; }

    private String mode() {
        String m = cfg().get("mode");
        return m == null ? "beat" : m;
    }

    private int num(String key, int fallback) { return Store.num(cfg().get(key), fallback); }

    // ---- how the current values respond (the meter and the fine-tuning follow these)

    static boolean flashOn(Map<String, String> cfg) {
        String f = cfg.get("flash_on_beat");
        if (f != null && !f.equals("-1")) return !f.equals("0");
        return "beat".equals(cfg.get("mode"));
    }

    static boolean oneLevel(Map<String, String> cfg) {
        String m = cfg.get("mode");
        return "1".equals(cfg.get("brightness_fixed")) && ("spectrum".equals(m) || "beat".equals(m));
    }

    static boolean flashing(Map<String, String> cfg) {
        return flashOn(cfg) && !oneLevel(cfg) && !"pulse".equals(cfg.get("mode"));
    }

    static boolean beatsMatter(Map<String, String> cfg) {
        return !"spectrum".equals(cfg.get("mode")) || flashing(cfg);
    }

    static int current(Map<String, String> cfg) {
        return place >= 0 ? place : Modes.placeOf(Modes.key(cfg));
    }

    // ---- the page

    void fill(LinearLayout column) {
        r.start(column);
        Dial.steps = !a.fast();
        int sec = current(cfg());
        if (sec == Modes.SETTINGS) { a.hideModes(); settings(); return; }
        if (sec == Modes.ABOUT) { a.hideModes(); about(); return; }
        if (sec == Modes.LICENSES) { a.hideModes(); licenses(); return; }
        String key = Modes.key(cfg());
        boolean here = Modes.placeOf(key) == sec;
        String[][] modes = Modes.listed(sec, a.christmasOffered());
        a.showModes(modes, here ? key : null);
        if (!here) {
            a.header(null, null);
            offer(modes);
            a.awayLine = r.explain(awayLine(key));
            a.awayLine.setGravity(Gravity.CENTER);
            return;
        }
        a.header(null, Modes.about(key, a.fast()));
        Dial dial = Dial.of(key);
        if (Modes.quick(key) && !a.fast())
            fastRow(Modes.name(key) + " needs these. You can set it up now; your own light stays on until then.");
        if (key.equals("auto")) auto();
        else if (key.equals(Season.MODE)) christmas();
        else if (key.equals("nightdrive")) nightDrive();
        else if (key.equals("drivepulse")) drivePulse();
        else if (Modes.isEffect(key)) effect(key);
        else if (dial != null) gauge(dial);
        else music(key);
    }

    /** what the light does instead, on a place whose modes aren't in use */
    String awayLine(String key) {
        return a.turnedOn() ? "The light follows " + Modes.name(key) + " now. Pick a mode to switch."
                : "Ambient+ is off. The mode you pick starts when you turn it on.";
    }

    /** a place whose modes aren't in use: under each mode's button, what it does. It picks the mode too */
    private void offer(String[][] modes) {
        LinearLayout row = new LinearLayout(a);
        row.setBaselineAligned(false);
        for (int i = 0; i < modes.length; i++) {
            final String key = modes[i][0];
            TextView t = Look.words(a, Modes.about(key, a.fast()), 16, Look.text);
            t.setGravity(Gravity.CENTER_HORIZONTAL);
            t.setPadding(Look.dp(10), Look.dp(8), Look.dp(10), Look.dp(14));
            t.setLineSpacing(0, 1.1f);
            t.setBackgroundDrawable(new Look.Plate(0, 0, 12, 0));
            t.setOnClickListener(new View.OnClickListener() {
                @Override public void onClick(View v) { a.pickMode(key); }
            });
            row.addView(t, Rows.share(0, i == 0 ? 0 : LightsActivity.MODE_GAP_DP));
        }
        r.add(row, 4);
    }

    /** fast light changes, where a mode does more with them: what that is, and the way to turn them on */
    private void fastRow(String what) {
        r.setting("Fast light changes");
        LinearLayout row = new LinearLayout(a);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.addView(Look.words(a, what, 15, Look.muted), Rows.share(0, 0));
        TextView b = Look.button(a, "Turn on", false);
        b.setContentDescription("Turn on fast light changes");
        b.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { a.turnFast(true); }
        });
        LinearLayout.LayoutParams bp = new LinearLayout.LayoutParams(Look.dp(120), Look.dp(Rows.LINE_DP));
        bp.leftMargin = Look.dp(24);
        row.addView(b, bp);
        r.add(row, 0);
    }

    /** Auto, Christmas and Night Drive: how the light follows the music */
    private void withMusic(String more) {
        if (!a.fast()) {
            brightnessOnly();
            fastRow(more);
            return;
        }
        musicResponse();
        swing();
        drivingNote();
    }

    private void auto() {
        r.setting("Colors");
        artCard(true);
        withMusic("Off: the brightness stays steady. On, the light pulses with the beat and changes color with the bars.");
    }

    private void christmas() {
        r.setting("Colors");
        Garland g = new Garland(a);
        g.setLamp(a.lampRgb(), a.lampLevel());
        LinearLayout.LayoutParams gp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, Look.dp(58));
        gp.topMargin = Look.dp(4);
        r.column.addView(g, gp);
        a.garland = g;
        r.explain(a.fast() ? "With music, red and green take turns, trimmed with gold and snow white. Without it, fairy lights glow "
                + "through all four." : "With music, the color changes with the parts of each song. Without it, each of the four stays for "
                + "two minutes.");
        withMusic("Off: steady brightness. On, the light dances to the beat, with fairy lights without music.");
    }

    private void music(String key) {
        albumColours(key);
        if (key.equals("spectrum")) {
            r.setting("Bands");
            bandEditor();
        } else if (key.equals("beat")) {
            r.setting("Color step");
            final TextView value = Look.words(a, String.valueOf(num("beat_step", 5)), 18, Look.text);
            Slider s = Slider.level(a, 1, 32, 1, num("beat_step", 5));
            s.watch(new Slider.Watcher() {
                @Override public void sliding(int lo, int hi) { value.setText(String.valueOf(hi)); }
                @Override public void released(int lo, int hi) { a.set("beat_step", String.valueOf(hi)); }
            });
            r.sliderRow(value, VALUE_DP, s);
            r.explain("How far around the wheel the color moves on each beat. A larger step makes bigger jumps.");
        } else {
            r.setting("Color");
            pulseColour();
        }
        musicBrightness();
        fineTuning();
    }

    // ---- album art

    private void albumColours(String key) {
        boolean on = "1".equals(cfg().get("art_colors"));
        r.setting("Album colors");
        r.toggleRow("Album colors", key.equals("pulse")
                ? "Use a color from the playing song's album art. The color below is for songs without any."
                : key.equals("beat") ? "Step through the playing song's album-art colors. Songs without any use the wheel."
                : "Use the playing song's album-art colors. The colors below are for songs without any.", on,
                new CompoundButton.OnCheckedChangeListener() {
                    @Override public void onCheckedChanged(CompoundButton b, boolean checked) {
                        a.set("art_colors", checked ? "1" : "0");
                        a.redraw();
                    }
                });
        if (on) artCard(false);
    }

    private void artCard(boolean auto) {
        LinearLayout card = new LinearLayout(a);
        card.setOrientation(LinearLayout.VERTICAL);
        r.add(card, 0);
        a.artCard = card;
        a.artAuto = auto;
        fillArtCard();
        a.startArtTick();
    }

    /** changes with what the card shows. By content: Android 4.4 keeps file times to the second, and the daemon can say
        "off" and "on" within one (Christmas and straight back) */
    static long artStamp(File cover) {
        return (ArtState.text(ArtState.FILE).hashCode() * 31L + cover.lastModified()) * 31L + cover.length();
    }

    /** the playing song's cover beside its colours, the strip of colours, and what the daemon says. The cover shows as
        long as there is one, also in the moment before the daemon has its colours (just back from another mode) */
    void fillArtCard() {
        LinearLayout card = a.artCard;
        if (card == null) return;
        File art = Store.cover(a);
        a.artStamp = artStamp(art);
        card.removeAllViews();
        ArtState st = ArtState.read(ArtState.FILE);
        Bitmap cover = st.state.equals("failed") ? null : CoverView.load(art, Look.dp(COVER_DP));
        boolean reading = cover != null && (st.state.equals("none") || st.state.equals("off"));
        LinearLayout block = card;
        if (cover != null) {
            LinearLayout row = new LinearLayout(a);
            row.setGravity(Gravity.CENTER_VERTICAL);
            row.addView(new CoverView(a, cover), new LinearLayout.LayoutParams(Look.dp(COVER_DP), Look.dp(COVER_DP)));
            block = new LinearLayout(a);
            block.setOrientation(LinearLayout.VERTICAL);
            LinearLayout.LayoutParams bp = Rows.share(0, 16);
            row.addView(block, bp);
            card.addView(row, Rows.wide(0));
        }
        boolean autoColours = a.artAuto && !st.autoColours.isEmpty();
        LinearLayout strip = new LinearLayout(a);
        if (autoColours || st.showing()) {
            boolean apart = false;
            List<int[]> shown = autoColours ? st.autoColours : st.colours;
            for (int[] c : shown) {
                View v = new View(a);
                v.setBackgroundDrawable(Rows.swatch(Wheel.rgb(c[0])));
                LinearLayout.LayoutParams vp = new LinearLayout.LayoutParams(0, Look.dp(26), Math.max(c[1], 80));
                if (c != shown.get(shown.size() - 1)) vp.rightMargin = Look.dp(3);
                if (c.length > 2 && c[2] == 1 && !apart) {
                    vp.leftMargin = Look.dp(12);       // the colours Auto added, set apart
                    apart = true;
                }
                strip.addView(v, vp);
            }
        } else {
            View v = new View(a);
            v.setBackgroundDrawable(Look.box(Look.card, Look.outline, 1, 6));
            strip.addView(v, new LinearLayout.LayoutParams(0, Look.dp(26), 1));
        }
        block.addView(strip, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, Look.dp(26)));
        TextView t = Look.words(a, reading ? "Getting the colors of this album art" : autoColours ? st.autoCaption()
                : st.caption(), 15, Look.muted);
        t.setPadding(0, Look.dp(6), 0, 0);
        block.addView(t);
        if (cover == null) card.setPadding(0, Look.dp(11), 0, 0);      // the strip level with its name
        else card.setPadding(0, 0, 0, 0);
    }

    // ---- Frequencies' bands

    private void bandEditor() {
        final List<Bands.Band> bands = bandList();
        final ColourGrid[] grid = new ColourGrid[1];
        LinearLayout row = new LinearLayout(a);
        row.setBaselineAligned(false);
        final TextView plus = stepButton("+", "Split the selected band"), minus = stepButton("\u2212", "Remove the selected band");
        final Rows.Cells cells = bandCells(bands, 24, new Rows.Pick() {
            @Override public void picked(int i) {
                bandSel = i;
                if (fineTuning) { a.redraw(); return; }          // Band sensitivity follows the pick
                grid[0].select(wheelOf(bands.get(i)));
                enable(plus, Bands.canSplit(bands, i));
            }
        });
        row.addView(cells, Rows.share(0, 0));
        enable(plus, Bands.canSplit(bands, bandSel));
        enable(minus, bands.size() > 1);
        plus.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { bandSel = Bands.split(bands, bandSel); saveBands(bands); a.redraw(); }
        });
        minus.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { bandSel = Bands.remove(bands, bandSel); saveBands(bands); a.redraw(); }
        });
        for (TextView b : new TextView[] {minus, plus}) {
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(Look.dp(48), ViewGroup.LayoutParams.MATCH_PARENT);
            lp.leftMargin = Look.dp(8);
            row.addView(b, lp);
        }
        r.add(row, 0);
        r.full();
        grid[0] = r.palette(wheelOf(bands.get(bandSel)), new Rows.Pick() {
            @Override public void picked(int i) {
                bands.get(bandSel).colour = String.valueOf(i);
                saveBands(bands);
                if (fineTuning) a.redraw(); else cells.colour(bandSel, Wheel.rgb(i));
            }
        });
    }

    private Rows.Cells bandCells(List<Bands.Band> bands, int swatchDp, Rows.Pick l) {
        String[] ranges = new String[bands.size()];
        int[] colours = new int[ranges.length];
        for (int i = 0; i < ranges.length; i++) {
            ranges[i] = Bands.range(bands.get(i));
            colours[i] = Wheel.band(bands.get(i).colour);
        }
        return new Rows.Cells(a, Bands.titles(bands), ranges, colours, swatchDp, bandSel, l);
    }

    /** a band's place on the wheel, or -1 for a colour of its own */
    private static int wheelOf(Bands.Band b) {
        return b.colour.startsWith("#") ? -1 : Store.num(b.colour, -1);
    }

    private TextView stepButton(String sign, String what) {
        TextView b = Look.button(a, sign, false);
        b.setTextSize(24);
        b.setContentDescription(what);
        return b;
    }

    private static void enable(View v, boolean on) {
        v.setEnabled(on);
        v.setAlpha(on ? 1 : 0.35f);
    }

    private List<Bands.Band> bandList() {
        List<Bands.Band> bands = Bands.parse(cfg().get("bands"));
        if (bands.isEmpty()) bands = Bands.parse(Bands.DEFAULT);
        if (bandSel < 0 || bandSel >= bands.size()) bandSel = 0;
        return bands;
    }

    private void saveBands(List<Bands.Band> bands) {
        a.set("bands", Bands.join(bands));
    }

    // ---- Pulse's colour

    /** the car's own colour as the daemon last read it ("R G B DRIVEMODE"), or -1 */
    static int carColour() {
        String s = Store.firstLine(new File(Store.PUBLIC, "user_color"));
        if (s == null) return -1;
        String[] p = s.split("\\s+");
        if (p.length < 3) return -1;
        int rgb = 0;
        for (int i = 0; i < 3; i++) rgb = rgb << 8 | Math.max(0, Math.min(255, Store.num(p[i], 0)));
        return rgb;
    }

    private static Drawable driveModeStrip(float radius) {
        GradientDrawable g = new GradientDrawable(GradientDrawable.Orientation.LEFT_RIGHT,
                new int[] {Wheel.kia(54), Wheel.kia(0), Wheel.kia(22)});
        g.setCornerRadius(Look.dp(radius));
        return g;
    }

    private void pulseColour() {
        final int pc = num("pulse_color", -1);
        LinearLayout row = new LinearLayout(a);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setMinimumHeight(Look.dp(Rows.LINE_DP));
        final View swatch = new View(a);
        int own = carColour();
        swatch.setBackgroundDrawable(pc >= 0 ? Rows.swatch(Wheel.rgb(pc)) : own >= 0 ? Rows.swatch(0xFF000000 | own)
                : Look.box(Look.card, Look.outline, 1, 6));
        row.addView(swatch, new LinearLayout.LayoutParams(Look.dp(120), Look.dp(30)));
        final TextView which = Look.words(a, pc >= 0 ? "" : "Your own ambient color", 15, Look.muted);
        row.addView(which, Rows.share(0, 14));
        row.addView(Look.words(a, "Set as ambient light color", 16, Look.text), Rows.own(16));
        final Toggle s = new Toggle(a, "1".equals(cfg().get("pulse_set_car")), "Set as ambient light color");
        s.setEnabled(pc >= 0);
        s.setOnCheckedChangeListener(new CompoundButton.OnCheckedChangeListener() {
            @Override public void onCheckedChanged(CompoundButton b, boolean checked) { a.set("pulse_set_car", checked ? "1" : "0"); }
        });
        row.addView(s, Rows.own(14));
        r.add(row, 0);
        r.full();
        r.palette(pc, new Rows.Pick() {
            @Override public void picked(int i) {
                a.set("pulse_color", String.valueOf(i));
                swatch.setBackgroundDrawable(Rows.swatch(Wheel.rgb(i)));
                which.setText("");
                s.setEnabled(true);
            }
        });
    }

    // ---- brightness

    private void musicBrightness() {
        String m = mode();
        if (m.equals("spectrum") || m.equals("beat")) {
            brightnessChoice();
            if (oneLevel(cfg())) { gaugeBrightness(); return; }
            if (m.equals("beat") && flashOn(cfg())) { brightnessOnly(); return; }
        }
        levels("Variation", "How far the light dims with the music, between beats and in quiet parts. At 0% it stays steady.");
    }

    /** what moves the brightness: one choice, kept in two settings. Color Steps spends its changes on the colors, so a flash
        on the beat (an older setting) stays at one level there */
    private void brightnessChoice() {
        r.setting("Brightness follows");
        boolean steps = mode().equals("beat");
        final String now = oneLevel(cfg()) || (steps && flashOn(cfg())) ? "none" : flashOn(cfg()) ? "beat" : "loudness";
        String[] loud = {"loudness", "The loudness"}, none = {"none", "Nothing: one level"};
        r.choice(steps ? new String[][] {loud, none} : new String[][] {loud, {"beat", "The beat"}, none}, now,
                new Rows.Choice() {
                    @Override public void chose(String v) {
                        String fixed = v.equals("none") ? "1" : "0";
                        if (!fixed.equals("1".equals(cfg().get("brightness_fixed")) ? "1" : "0")) a.set("brightness_fixed", fixed);
                        if (!v.equals("none") && flashOn(cfg()) != v.equals("beat")) a.set("flash_on_beat", v.equals("beat") ? "1" : "0");
                        a.redraw();
                    }
                });
    }

    private int brightest() { return Math.max(1, Math.min(10, num("brightness_max", 10))); }

    private int lowest(int max) { return Math.max(1, Math.min(max, num("brightness_min", 3))); }

    static int variationOf(int max, int min) {
        return max <= 1 ? 0 : (int) Math.round(10.0 * (max - min) / (max - 1)) * 10;
    }

    static int lowFor(int max, int variation) {
        return Math.max(1, max - (int) Math.round(variation / 100.0 * (max - 1)));
    }

    private void saveLevels(int max, int low) {
        a.set("brightness_max", String.valueOf(max));
        a.set("brightness_min", String.valueOf(low));
    }

    private interface Level {
        void set(int level);
    }

    /** the brightness on the car's own 1 to 10 scale, and beside it the car's own dimming in the dark */
    private void brightnessRow(int level, final Level l) {
        r.setting("Brightness");
        final TextView value = Look.words(a, String.valueOf(level), 18, Look.text);
        Slider s = Slider.level(a, 1, 10, 1, level);
        s.watch(new Slider.Watcher() {
            @Override public void sliding(int lo, int hi) { value.setText(String.valueOf(hi)); }
            @Override public void released(int lo, int hi) { l.set(hi); }
        });
        LinearLayout row = r.sliderRow(value, VALUE_DP, s);
        TextView name = Look.words(a, "Dimmed in Dark", 16, Look.text);
        name.setGravity(Gravity.CENTER_VERTICAL);
        name.setMinHeight(Look.dp(Rows.LINE_DP));
        row.addView(name, Rows.own(16));
        final Toggle dim = new Toggle(a, "1".equals(cfg().get("gauge_dim")), "Dimmed in Dark");
        dim.setOnCheckedChangeListener(new CompoundButton.OnCheckedChangeListener() {
            @Override public void onCheckedChanged(CompoundButton b, boolean on) { a.set("gauge_dim", on ? "1" : "0"); }
        });
        name.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { dim.toggle(); }
        });
        row.addView(dim, Rows.own(14));
    }

    /** Brightness, and with a name the percentage the music dims it by (Variation, Depth) */
    private void levels(String name, String note) {
        final int[] v = {brightest(), name == null ? 0 : variationOf(brightest(), lowest(brightest()))};
        brightnessRow(v[0], new Level() {
            @Override public void set(int level) { v[0] = level; saveLevels(v[0], lowFor(v[0], v[1])); }
        });
        if (name == null) return;
        r.setting(name);
        final TextView value = Look.words(a, v[1] + "%", 18, Look.text);
        Slider s = Slider.level(a, 0, 100, 10, v[1]);
        s.watch(new Slider.Watcher() {
            @Override public void sliding(int lo, int hi) { value.setText(hi + "%"); }
            @Override public void released(int lo, int hi) { v[1] = hi; saveLevels(v[0], lowFor(v[0], v[1])); }
        });
        r.sliderRow(value, VALUE_DP, s);
        r.explain(note);
    }

    /** the brightness alone, the lower level kept where the owner has it */
    private void brightnessOnly() {
        final int step = Swing.of(brightest(), lowest(brightest()));
        brightnessRow(brightest(), new Level() {
            @Override public void set(int level) { saveLevels(level, Swing.low(level, step)); }
        });
    }

    /** Auto and Night Drive: the brightest level, and how far the music moves the light below it (Swing) */
    private void swing() {
        final int[] v = {brightest(), Swing.of(brightest(), lowest(brightest()))};
        final Rows.Segments[] changes = new Rows.Segments[1];
        brightnessRow(v[0], new Level() {
            @Override public void set(int level) {
                v[0] = level;
                saveLevels(level, Swing.low(level, v[1]));
                changes[0].explain(swings(level));
            }
        });
        r.setting("Brightness changes");
        String[] names = {"Steady", "Small", "Medium", "Large"}, what = swings(v[0]);
        String[][] opts = new String[names.length][];
        for (int i = 0; i < opts.length; i++) opts[i] = new String[] {String.valueOf(i), names[i], what[i]};
        changes[0] = r.choice(opts, String.valueOf(v[1]), new Rows.Choice() {
            @Override public void chose(String s) { v[1] = Integer.parseInt(s); saveLevels(v[0], Swing.low(v[0], v[1])); }
        });
    }

    private static String[] swings(int max) {
        return new String[] {"Stays at your Brightness. Only the color moves with the music.",
            "Dims no lower than level " + Swing.low(max, 1) + " between beats and in quiet parts.",
            "Dims as low as level " + Swing.low(max, 2) + " between beats and in quiet parts, and rises with louder moments.",
            "From level 1 to your Brightness: dark in quiet parts, full on the beat, quick to swell with the music."};
    }

    /** one fixed level (gauges, and Frequencies or Color Steps at one level) */
    private void gaugeBrightness() {
        if ("auto".equals(cfg().get("gauge_brightness"))) {    // an older stored form: full, dimmed in the dark
            a.set("gauge_brightness", "10");
            a.set("gauge_dim", "1");
        }
        brightnessRow(Math.max(1, Math.min(10, num("gauge_brightness", 10))), new Level() {
            @Override public void set(int level) { a.set("gauge_brightness", String.valueOf(level)); }
        });
    }

    // ---- Auto and Night Drive

    private void musicResponse() {
        r.setting("Music response");
        String[][] opts = {
            {"0", "Subtle", "Gentle pulses on the bar's strong beats, and a new color every two bars (8 beats) or so."},
            {"1", "Balanced", "Pulses on the bar's strong beats, a new color every bar (4 beats), and another for each new part of the song."},
            {"2", "Expressive", "A new color every other beat or so, and strong pulses where there is room for them."}};
        r.choice(opts, a.store.car("auto_intensity", "1"), new Rows.Choice() {
            @Override public void chose(String v) { a.store.setCar("auto_intensity", v); }
        });
    }

    private void drivingNote() {
        boolean calm = !"0".equals(a.store.car("auto_drive_calm", "1"));
        r.setting("While driving");
        TextView t = Look.words(a, calm ? "Calmer: steadier whenever the car isn't in Park. Change it in Settings"
                : "The same as in Park. Change it in Settings", 16, Look.link);
        Look.linked(t);
        t.setGravity(Gravity.CENTER_VERTICAL);
        t.setMinHeight(Look.dp(Rows.LINE_DP));
        t.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { a.goPlace(Modes.SETTINGS); }
        });
        r.add(t, 0);
    }

    private void nightDrive() {
        carUnits(Dial.SPEED);
        gaugeColours(Dial.SPEED);
        range(Dial.SPEED);
        withMusic("Off: the color comes in four steps and the brightness stays steady. On, every color shows, and the music moves the brightness.");
    }

    private void drivePulse() {
        r.setting("Color");
        View strip = new View(a);
        strip.setBackgroundDrawable(driveModeStrip(8));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, Look.dp(32));
        lp.topMargin = Look.dp(8);
        r.column.addView(strip, lp);
        r.explain("The car's own drive-mode color: it changes when you switch between Eco, Normal, Sport and the "
                + "other drive modes.");
        musicBrightness();
        fineTuning();
    }

    // ---- gauges

    /** the gauge's unit is always the car's: older settings named mph or km/h, so they are set back to auto */
    private void carUnits(Dial d) {
        if (d.unitKey == null || "auto".equals(cfg().get(d.unitKey))) return;
        Store.put(new File(a.store.settings, d.unitKey), "auto");
        cfg().put(d.unitKey, "auto");
    }

    private void gauge(Dial d) {
        carUnits(d);
        gaugeColours(d);
        range(d);
        gaugeBrightness();
        if (d == Dial.SPEED && !a.fast()) fastRow("Off: the color comes in four steps. On, it takes every color in between.");
    }

    // the range's slider and the drive's graph on screen: a new colour goes to both
    private Slider rangeSlider;
    private DriveGraph rangeGraph;

    private void gaugeColours(final Dial d) {
        final int[] colours = d.colours(cfg());
        if (gaugeCell < 0 || gaugeCell >= colours.length) gaugeCell = 0;
        int[] rgb = new int[colours.length];
        for (int i = 0; i < rgb.length; i++) rgb[i] = Wheel.rgb(colours[i]);
        final ColourGrid[] grid = new ColourGrid[1];
        r.setting("Colors");
        final Rows.Cells cells = r.cells(d.colourNames, null, rgb, gaugeCell, new Rows.Pick() {
            @Override public void picked(int i) { gaugeCell = i; grid[0].select(colours[i]); }
        });
        r.full();
        grid[0] = r.palette(colours[gaugeCell], new Rows.Pick() {
            @Override public void picked(int i) {
                a.set(d.colourKeys[gaugeCell], String.valueOf(i));
                colours[gaugeCell] = i;
                cells.colour(gaugeCell, Wheel.rgb(i));
                rangeSlider.colours(d.shades(SHADES, d.low(cfg()), d.high(cfg()), colours));
                rangeGraph.setColours(colours);
            }
        });
    }

    private static final int SHADES = 48;

    private String rangeText(Dial d, int lo, int hi, boolean km) {
        return d.show(lo) + " to " + d.with(d.show(hi), km);
    }

    /** where the high colour comes: at the end of the range below, or at the limit on the car's own sign, or a little over it */
    private void speedLimit(final boolean km) {
        String unit = Dial.SPEED.unit(km), comes = "The high speed color comes ", none = " While it shows none, your speed range counts.";
        String[][] opts = {
            {"-1", "Off", "Your speed range sets the colors on every road."},
            {"0", "At the limit", comes + "at the speed limit your car shows." + none},
            {"5", null, null}, {"10", null, null}};
        for (int i = 2; i < opts.length; i++) {
            String over = Integer.parseInt(opts[i][0]) * (km ? 2 : 1) + " " + unit + " over";
            opts[i][1] = over;
            opts[i][2] = comes + over + " the speed limit your car shows." + none;
        }
        r.setting("Speed limit");
        r.choice(opts, String.valueOf(num("speed_limit", -1)), new Rows.Choice() {
            @Override public void chose(String v) {
                a.set("speed_limit", v);
                rangeGraph.followLimit(Dial.SPEED.over(cfg(), km));
            }
        });
    }

    /** the readings the colours stretch over: the slider shows them, and the drive so far under it */
    private void range(final Dial d) {
        final boolean km = Dial.carKm();
        boolean tripBased = "trip".equals(cfg().get("eff_source"));
        if (d == Dial.EFFICIENCY) {
            r.setting("Based on");
            r.choice(new String[][] {{"trip", "This trip"}, {"average", "The car's average"}}, tripBased ? "trip" : "average",
                    new Rows.Choice() {
                        @Override public void chose(String v) { a.set("eff_source", v); a.redraw(); }
                    });
        }
        if (d == Dial.SPEED) speedLimit(km);
        r.setting(d.rangeTitle);
        int lo = d.low(cfg()), hi = d.high(cfg());
        final TextView span = Look.words(a, rangeText(d, Math.max(d.min, Math.min(d.max, lo)), Math.max(d.min, Math.min(d.max, hi)), km), 18, Look.text);
        final Slider s = Slider.span(a, d.min, d.max, d.step, lo, hi, 1);
        s.colours(d.shades(SHADES, lo, hi, d.colours(cfg())));
        r.sliderRow(span, 176, s);
        a.nowLine = r.explain(d == Dial.EFFICIENCY && tripBased ? LightsActivity.tripWait(km) : "Now: waiting for the car");
        a.nowDial = d;
        r.setting("This drive");
        final DriveGraph graph = new DriveGraph(a, d, km, tripBased, lo, hi, d.colours(cfg()));
        graph.followLimit(d.over(cfg(), km));
        graph.load();
        r.column.addView(graph, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, Look.dp(180)));
        a.watchGraph(graph);
        rangeSlider = s;
        rangeGraph = graph;
        s.watch(new Slider.Watcher() {
            @Override public void sliding(int l, int h) {
                span.setText(rangeText(d, l, h, km));
                s.colours(d.shades(SHADES, l, h, d.colours(cfg())));
                graph.setRange(l, h);
            }

            @Override public void released(int l, int h) {
                a.set(d.highKey, String.valueOf(h));
                a.set(d.lowKey, String.valueOf(l));
            }
        });
    }

    // ---- effects

    private void effect(String key) {
        final boolean alternate = key.equals("alternate"), breathe = key.equals("breathe");
        final int c1 = Math.max(0, Math.min(63, num("effect_color1", 48)));
        final int c2 = num("effect_color2", -1) < 0 ? -1 : Math.min(63, num("effect_color2", -1));
        if (key.equals("rainbow")) {
            r.setting("Colors");
            List<Integer> path = new ArrayList<Integer>();
            for (int i = 0; i < 64; i++) if (!Wheel.pale(i)) path.add(Wheel.rgb(i));
            int[] cs = new int[path.size()];
            for (int i = 0; i < cs.length; i++) cs[i] = path.get(i);
            r.strip(cs, 32, 8);
            r.explain("Each of the car's " + cs.length + " colors in turn, in the wheel's order. The pale ones are "
                    + "left out.");
        } else if (alternate || (breathe && c2 >= 0)) {
            if (breathe) twoColours(c1, c2);
            if (effectCell > 1) effectCell = 0;
            final String[] keys = {"effect_color1", "effect_color2"};
            final int[] shown = {c1, c2 >= 0 ? c2 : c1};
            final ColourGrid[] grid = new ColourGrid[1];
            r.setting("Colors");
            final Rows.Cells cells = r.cells(new String[] {"First color", "Second color"}, null,
                    new int[] {Wheel.rgb(shown[0]), Wheel.rgb(shown[1])}, effectCell, new Rows.Pick() {
                        @Override public void picked(int i) { effectCell = i; grid[0].select(shown[i]); }
                    });
            r.full();
            grid[0] = r.palette(shown[effectCell], new Rows.Pick() {
                @Override public void picked(int i) {
                    a.set(keys[effectCell], String.valueOf(i));
                    shown[effectCell] = i;
                    cells.colour(effectCell, Wheel.rgb(i));
                }
            });
        } else {
            if (breathe) twoColours(c1, c2);
            r.full();
            r.palette(c1, new Rows.Pick() {
                @Override public void picked(int i) { a.set("effect_color1", String.valueOf(i)); }
            });
        }
        if (!key.equals("solid")) {
            r.setting("Speed");
            // the daemon's periods: Alternate 12, 6 or 2.4 s for both colours; Breathe 8, 5 or 2.5 s; Rainbow 90, 45, 20 s
            String[] pace = alternate ? new String[] {"Each color stays 6 s", "Each color stays 3 s", "Each color stays 1.2 s"}
                    : breathe ? new String[] {"One breath every 8 s", "One breath every 5 s", "One breath every 2.5 s"}
                    : new String[] {"Through the colors in 90 s", "Through the colors in 45 s", "Through the colors in 20 s"};
            boolean calm = !"0".equals(a.store.car("auto_drive_calm", "1"));
            String fast = pace[2] + (calm ? ". While driving it runs at Medium (Calmer while driving)." : ".");
            r.choice(new String[][] {{"0", "Slow", pace[0] + "."}, {"1", "Medium", pace[1] + "."}, {"2", "Fast", fast}},
                    String.valueOf(Math.max(0, Math.min(2, num("effect_speed", 1)))), new Rows.Choice() {
                        @Override public void chose(String v) { a.set("effect_speed", v); }
                    });
        }
        if (breathe) levels("Depth", "How far each breath dims: 100% fades to the lowest level, 0% stays steady.");
        else levels(null, null);
    }

    /** Breathe's second colour: turned on, it starts opposite the first on the wheel (not a pale one) */
    private void twoColours(final int c1, int c2) {
        r.setting("Two colors");
        r.toggleRow("Two colors", "Each breath takes the other color, swapped while the light is at its dimmest.",
                c2 >= 0, new CompoundButton.OnCheckedChangeListener() {
                    @Override public void onCheckedChanged(CompoundButton b, boolean on) {
                        int other = -1;
                        if (on) {
                            other = (c1 + 32) % 64;
                            while (Wheel.pale(other) && other != c1) other = (other + 1) % 64;
                            effectCell = 0;
                        }
                        a.set("effect_color2", String.valueOf(other));
                        a.redraw();
                    }
                });
    }

    // ---- fine-tuning

    private View fineRow;

    private void fineTuning() {
        r.setting("Fine-tuning");
        LinearLayout row = new LinearLayout(a);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.addView(Look.words(a, "How beats are found and how fast the light reacts. The presets come already tuned.", 15, Look.muted), Rows.share(0, 0));
        TextView b = Look.button(a, fineTuning ? "Hide" : "Show", false);
        b.setContentDescription(fineTuning ? "Hide fine-tuning" : "Show fine-tuning");
        b.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) {
                fineTuning = !fineTuning;
                a.redraw();
                if (fineTuning) a.scrollTo(fineRow);          // what opened is below the screen's edge
            }
        });
        LinearLayout.LayoutParams bp = new LinearLayout.LayoutParams(Look.dp(120), Look.dp(Rows.LINE_DP));
        bp.leftMargin = Look.dp(24);
        row.addView(b, bp);
        r.add(row, 0);
        fineRow = row;
        if (!fineTuning) return;
        r.full();
        LiveMeter m = new LiveMeter(a);
        LinearLayout.LayoutParams mp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, Look.dp(84));
        mp.topMargin = Look.dp(10);
        r.column.addView(m, mp);
        a.meter = m;
        a.configureMeter();
        response();
    }

    private final List<View> tiles = new ArrayList<View>();

    /** the tiles so far, two to a row */
    private void flushTiles() {
        for (int i = 0; i < tiles.size(); i += 2) {
            LinearLayout row = new LinearLayout(a);
            row.setBaselineAligned(false);
            row.addView(tiles.get(i), Rows.share(0, 0));
            row.addView(i + 1 < tiles.size() ? tiles.get(i + 1) : new View(a), Rows.share(0, 24));
            r.add(row, 0);
        }
        tiles.clear();
    }

    private TextView tileValue;

    /** a tile: title, the value with a hint beside it, then its slider; the caller fills the value */
    private LinearLayout tile(String title, String hint, Slider s) {
        LinearLayout t = new LinearLayout(a);
        t.setOrientation(LinearLayout.VERTICAL);
        TextView head = Look.words(a, title, 16, Look.text);
        head.setPadding(0, Look.dp(10), 0, 0);
        t.addView(head);
        LinearLayout line = new LinearLayout(a);
        line.setGravity(Gravity.CENTER_VERTICAL);
        tileValue = Look.words(a, "", 18, Look.text);
        tileValue.setTypeface(Typeface.DEFAULT_BOLD);
        line.addView(tileValue);
        TextView h = Look.words(a, hint, 14, Look.muted);
        h.setSingleLine(true);
        h.setEllipsize(TextUtils.TruncateAt.END);
        h.setPadding(Look.dp(14), 0, 0, 0);
        line.addView(h, Rows.share(0, 0));
        t.addView(line);
        t.addView(s, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, Look.dp(42)));
        tiles.add(t);
        return t;
    }

    private void numberTile(String title, final String key, int fallback, int min, int max, int step, String unit,
                            String hint) {
        int v = Math.max(min, Math.min(max, num(key, fallback)));
        Slider s = Slider.level(a, min, max, step, v);
        tile(title, hint, s);
        final TextView value = tileValue;
        final String after = unit.equals("%") ? unit : " " + unit;
        value.setText(v + after);
        s.watch(new Slider.Watcher() {
            @Override public void sliding(int lo, int hi) { value.setText(hi + after); }
            @Override public void released(int lo, int hi) { a.set(key, String.valueOf(hi)); }
        });
    }

    private void response() {
        String m = mode();
        boolean spectrum = m.equals("spectrum"), pulse = m.equals("pulse");
        r.heading("Light");
        if (spectrum) {
            numberTile("Color smoothing", "band_smoothing_ms", 120, 0, 600, 10, "ms", "Lower reacts faster, higher is calmer");
            numberTile("Color stickiness", "switch_margin", 30, 0, 200, 5, "%",
                    "How much louder a band must be to take over");
        }
        numberTile("Fastest light change", "min_interval_ms", 100, 50, 1000, 10, "ms",
                "The shortest time between two lamp changes");
        if (!pulse && !oneLevel(cfg()))
            numberTile("Brightness swing", "loudness_range_db", 12, 3, 24, 1, "dB", "Lower makes the brightness more dramatic");
        flushTiles();
        if (spectrum) bandSensitivity();
        if (!beatsMatter(cfg())) return;
        r.heading("Beat detection");
        numberTile("Beat sensitivity", "sensitivity", 150, 105, 500, 5, "%",
                "Lower catches softer beats too");
        numberTile("Shortest beat gap", "min_beat_ms", 300, 100, 1000, 10, "ms", "Beats closer than this are ignored");
        numberTile("Beat average", "beat_avg_ms", 1500, 200, 5000, 100, "ms",
                "How much recent music a beat is measured against");
        if (pulse) numberTile("Glow", "pulse_decay", 60, 0, 99, 1, "%", "Higher fades more slowly");
        else if (flashing(cfg()) && !m.equals("beat")) numberTile("Flash length", "flash_ms", 350, 50, 1000, 10, "ms", "How long each flash holds");
        int lo = Math.max(20, Math.min(480, num("beat_low_hz", 40)));
        int hi = Math.max(lo + 20, Math.min(500, num("beat_high_hz", 150)));
        Slider s = Slider.span(a, 20, 500, 5, lo, hi, 4);
        tile("Beat range", "Kick and bass up to 150 Hz, snare up to 400", s);
        final TextView value = tileValue;
        value.setText(lo + " to " + hi + " Hz");
        s.watch(new Slider.Watcher() {
            @Override public void sliding(int l, int h) { value.setText(l + " to " + h + " Hz"); }
            @Override public void released(int l, int h) {
                a.set("beat_high_hz", String.valueOf(h));
                a.set("beat_low_hz", String.valueOf(l));
            }
        });
        flushTiles();
    }

    private void bandSensitivity() {
        r.heading("Band sensitivity");
        final List<Bands.Band> bands = bandList();
        String[] titles = Bands.titles(bands);
        r.add(bandCells(bands, 10, new Rows.Pick() {
            @Override public void picked(int i) { bandSel = i; a.redraw(); }
        }), 10);
        final Bands.Band sel = bands.get(bandSel);
        int p = Bands.boostPosition(sel.boost);
        Slider s = Slider.level(a, 0, 60, 1, p);
        tile(titles[bandSel] + " sensitivity", "Raise a band that never lights up; lower one that wins too often", s);
        final TextView value = tileValue;
        value.setText("\u00d7" + Bands.boostAt(p));
        s.watch(new Slider.Watcher() {
            @Override public void sliding(int lo, int hi) { value.setText("\u00d7" + Bands.boostAt(hi)); }
            @Override public void released(int lo, int hi) { sel.boost = Bands.boostAt(hi); saveBands(bands); }
        });
        flushTiles();
    }

    // ---- Settings, About, licenses

    private void settings() {
        a.header("Settings", "How Ambient+ works in this car, whatever the mode");
        r.setting("Fast light changes");
        r.toggleRow("Fast light changes", "For the beat and the lively modes: up to 2 changes a second. Off, at most 120 an hour. Your car "
                + "may save each one to memory that wears out. This isn't confirmed, and it's being tested.", a.fast(), new CompoundButton.OnCheckedChangeListener() {
                    @Override public void onCheckedChanged(CompoundButton b, boolean on) {
                        if (on) a.redraw();        // the switch shows what is set: it stays off until the question is answered
                        a.turnFast(on);
                    }
                });
        if (a.fast()) {     // what these two set only shows with fast light changes
            r.setting("Light timing");
            timing();
            calmerDriving();
        }
        if (Host.NEMESIS) otherPlayers();      // HMG-API has this switch on its own page for Ambient+
        r.setting("Highlight color");
        highlightChoice();
        r.setting("Help");
        r.actions(r.action("Lamp check and report", "Shows whether Ambient+ can control your lamp, and saves a report to a "
                + "USB stick if one is plugged in", new View.OnClickListener() {
                    @Override public void onClick(View v) { a.openLampCheck(); }
                }), r.action("About Ambient+", "Version, license and open-source notices", new View.OnClickListener() {
                    @Override public void onClick(View v) { a.goPlace(Modes.ABOUT); }
                }));
    }

    private void calmerDriving() {
        r.setting("Calmer while driving");
        r.toggleRow("Calmer while driving", "Less movement at the edge of your sight: whenever the car isn't in Park, Auto "
                + "and Night Drive pulse more softly and change color at most every other bar, Pedal fades more slowly as "
                + "you ease off, and effects run no faster than Medium.", !"0".equals(a.store.car("auto_drive_calm", "1")),
                new CompoundButton.OnCheckedChangeListener() {
                    @Override public void onCheckedChanged(CompoundButton b, boolean on) { a.store.setCar("auto_drive_calm", on ? "1" : "0"); }
                });
    }

    private void otherPlayers() {
        r.setting("Other players");
        r.toggleRow("Album art from other players", "Also uses the cover of what plays on the head unit itself (USB, "
                + "Bluetooth, an app), when its player has one to give; many don't. CarPlay's and Android Auto's "
                + "covers are used either way.", "1".equals(a.store.car("players_art", "0")),
                new CompoundButton.OnCheckedChangeListener() {
                    @Override public void onCheckedChanged(CompoundButton b, boolean on) { a.store.setCar("players_art", on ? "1" : "0"); }
                });
    }

    private static String timingText(int ms) {
        return ms == 0 ? "On the beat" : Math.abs(ms) + " ms " + (ms > 0 ? "earlier" : "later");
    }

    private void timing() {
        int ms = Math.max(-100, Math.min(200, Store.num(a.store.car("auto_lead_ms", "40"), 40)));
        final TextView value = Look.words(a, timingText(ms), 18, Look.text);
        Slider s = Slider.level(a, -100, 200, 10, ms);
        s.watch(new Slider.Watcher() {
            @Override public void sliding(int lo, int hi) { value.setText(timingText(hi)); }
            @Override public void released(int lo, int hi) { a.store.setCar("auto_lead_ms", String.valueOf(hi)); }
        });
        r.sliderRow(value, 150, s);
        LinearLayout row = new LinearLayout(a);
        row.setGravity(Gravity.CENTER_VERTICAL);
        TextView steps = Look.words(a, a.timingTestOn
                ? "Move the slider until each flash lands on a click (at 120 BPM, every other one gets a flash): right is earlier, left is later. With nothing playing, "
                + "the light flashes once a second by itself: the test works, but there is nothing to line it up with."
                : "The lamp and the speakers don't react equally fast. To line them up in this car:\n"
                + "1. Play a steady click track over CarPlay: search for \"metronome 120 BPM\".\n"
                + "2. Come back here, start the test (3 minutes) and wait 15 seconds while it finds the beat.\n"
                + "3. Move the slider until each flash lands on a click: right is earlier, left is later.", 15, Look.muted);
        steps.setLineSpacing(0, 1.1f);
        row.addView(steps, Rows.share(0, 0));
        TextView b = Look.button(a, a.timingTestOn ? "Stop the test" : "Start the test", a.timingTestOn);
        b.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) {
                if (a.timingTestOn) a.stopTimingTest(); else a.startTimingTest();
                a.redraw();
            }
        });
        LinearLayout.LayoutParams bp = new LinearLayout.LayoutParams(Look.dp(180), Look.dp(52));
        bp.leftMargin = Look.dp(24);
        row.addView(b, bp);
        r.add(row, 0);
    }

    private void highlightChoice() {
        LinearLayout card = new LinearLayout(a);
        card.setOrientation(LinearLayout.VERTICAL);
        r.add(card, 0);
        a.highlightCard = card;
        fillHighlightCard();
    }

    /** the choices and the chosen one's line; filled again when another is picked, the rest of the page left as it is */
    void fillHighlightCard() {
        LinearLayout card = a.highlightCard;
        if (card == null) return;
        card.removeAllViews();
        LinearLayout row = new LinearLayout(a);
        row.setBaselineAligned(false);
        String line = "";
        for (int i = 0; i < Accent.CHOICES.length; i++) {
            final String[] ch = Accent.CHOICES[i];
            boolean sel = ch[0].equals(Look.accentKey);
            LinearLayout cell = new LinearLayout(a);
            cell.setOrientation(LinearLayout.VERTICAL);
            cell.setGravity(Gravity.CENTER_HORIZONTAL);
            cell.setPadding(Look.dp(6), Look.dp(6), Look.dp(6), Look.dp(6));
            Look.Plate plate = new Look.Plate(Look.card, Look.outline, 10, 0);
            if (sel) plate.picked();
            cell.setBackgroundDrawable(plate);
            View sw = new View(a);
            if (ch[0].equals(Accent.LIGHT)) {
                int first = Look.lightRgb >= 0 ? Accent.derive(Look.lightRgb, Look.night)[0] : 0xFFE7483B;
                GradientDrawable g = new GradientDrawable(GradientDrawable.Orientation.LEFT_RIGHT,
                        new int[] {first, 0xFFF7A531, 0xFF1A8CF0, 0xFF9B6BFF});
                g.setCornerRadius(Look.dp(6));
                sw.setBackgroundDrawable(g);
            } else {
                int rgb = ch[0].equals(Accent.CAR) ? -1 : Integer.parseInt(ch[2], 16);
                sw.setBackgroundDrawable(Look.box(Accent.derive(rgb, Look.night)[0], 0, 0, 6));
            }
            cell.addView(sw, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, Look.dp(26)));
            TextView name = Look.words(a, ch[1], 15, sel ? Look.text : Look.muted);
            if (sel) name.setTypeface(Typeface.DEFAULT_BOLD);
            name.setSingleLine(true);
            name.setGravity(Gravity.CENTER);
            name.setPadding(0, Look.dp(4), 0, 0);
            cell.addView(name);
            cell.setContentDescription("Highlight color " + ch[1] + (sel ? ", selected" : ""));
            cell.setOnClickListener(new View.OnClickListener() {
                @Override public void onClick(View v) { a.chooseAccent(ch[0]); }
            });
            row.addView(cell, Rows.share(0, i == 0 ? 0 : 8));
            if (sel) line = ch[0].equals(Accent.LIGHT)
                    ? "The ambient light's color, changing along with it"
                    : ch[0].equals(Accent.CAR) ? "Teal, as in the car's own menus (the default)"
                    : ch[1] + " for what is chosen or on, and for what you can touch";
        }
        card.addView(row, Rows.wide(0));
        TextView t = Look.words(a, line, 15, Look.muted);
        t.setPadding(0, Look.dp(6), 0, 0);
        card.addView(t, Rows.wide(0));
    }

    private void about() {
        a.header("About Ambient+", "Version " + a.versionName());
        r.para("Ambient+ lights your car's ambient lighting from your music, your driving, or both. It runs on the head "
                + "unit through " + Host.NAME + " and changes nothing in the car's own software: removing it in "
                + Host.NAME + " puts everything back.");
        r.setting("License");
        // the GPL's appropriate legal notices: the license, no warranty, where the source and the full text are
        r.para("Ambient+ is free software under the GNU General Public License, version 3 or later "
                + "(GPL-3.0-or-later). You may share and change it under the license's terms; whoever you give a copy "
                + "to is entitled to its source code, published with each release as ambient-plus-v" + a.versionName()
                + "-source.tar.gz. It comes with no warranty, to the extent the law allows. The full license: "
                + "gnu.org/licenses/gpl-3.0.");
        r.setting("Trademarks");
        r.para("Kia, Hyundai, CarPlay and Android Auto are trademarks of their owners, who don't make or endorse Ambient+.");
        r.full();
        r.actions(r.action("Open-source licenses", "The licenses of the code Ambient+ includes", new View.OnClickListener() {
            @Override public void onClick(View v) { a.goPlace(Modes.LICENSES); }
        }), r.action("Back to Settings", null, new View.OnClickListener() {
            @Override public void onClick(View v) { a.goPlace(Modes.SETTINGS); }
        }));
    }

    /** the code from others compiled into Ambient+, with its license word for word (from the projects' own files) */
    private void licenses() {
        a.header("Open-source licenses", "Code from others that Ambient+ includes, and its license");
        r.heading("tinyalsa (audio capture)");
        license("licenses/tinyalsa.txt");
        r.heading("stb_image (reading album art)");
        license("licenses/stb_image.txt");
        r.actions(r.action("Back to About", null, new View.OnClickListener() {
            @Override public void onClick(View v) { a.goPlace(Modes.ABOUT); }
        }));
    }

    private void license(String asset) {
        String s = a.store.asset(asset);
        TextView t = Look.words(a, s != null ? s : "(This copy of the app is missing " + asset + ".)", 13, Look.muted);
        t.setTypeface(Typeface.MONOSPACE);
        t.setPadding(0, Look.dp(2), 0, Look.dp(8));
        r.add(t, 0);
    }
}
