// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import android.app.Activity;
import android.graphics.Rect;
import android.graphics.Typeface;
import android.graphics.drawable.ColorDrawable;
import android.os.Bundle;
import android.os.Handler;
import android.os.SystemClock;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.CompoundButton;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.util.ArrayList;
import java.util.Calendar;
import java.util.List;

/**
 * The one screen: the rail (the master switch, the places, the Now panel) and the page (the place's modes, a line on
 * the current one with its presets beside it, and the page body from Pages). The settings files are the truth: the
 * daemon applies a change within half a second, and the screen reloads them whenever it comes back.
 */
public final class LightsActivity extends Activity {
    private static final int[] RAIL_PLACES = {Modes.MUSIC, Modes.DRIVING, Modes.HYBRID, Modes.EFFECTS, Modes.SETTINGS};
    private static final int[] RAIL_ICONS = {Icons.MUSIC, Icons.DRIVING, Icons.HYBRID, Icons.EFFECTS, Icons.SETTINGS};
    private static final int TIMING_TEST_S = 180;
    private static final int ART_TICK_MS = 500, FOLLOW_MS = 100;
    static final int MODE_GAP_DP = 10;
    private static final int PRESETS_MAX_DP = 700;      // the presets scroll beyond this, so the line beside them stays readable

    final Handler handler = new Handler();
    Store store;
    private Pages pages;

    // the shell
    private final List<View[]> railItems = new ArrayList<View[]>();
    private Toggle master;
    private NowPanel now;
    private TextView title, hint, banner;
    private LinearLayout modeBar, about, presetRow;
    private HorizontalScrollView presetScroll;
    private ScrollView scroller;
    private LinearLayout column;
    private LampCheckPage lampCheck;
    private Snowfall snow;
    private final Season season = new Season();

    // what the page on screen shows live (reset on every redraw)
    LiveMeter meter;
    TextView nowLine, awayLine;
    Dial nowDial;
    LinearLayout artCard, highlightCard;
    Garland garland;
    boolean artAuto;
    long artStamp;
    private DriveGraph graph;
    private long graphReloadedFor;

    // live state
    private MeterLink link;
    private long lastMusic = -10000;
    private int changeWait, park = -1;       // seconds until a change that is waiting can go out; Park: 1, 0, -1 for not known
    private long changesAt = -10000;         // when the service last said so: it does each second
    private final GaugeReadings readings = new GaugeReadings();   // each gauge's last reading, as shown
    boolean timingTestOn;
    private boolean resumed, following;
    private long followed;

    @Override protected void onCreate(Bundle saved) {
        Look.load(this);
        setTheme(Look.night ? android.R.style.Theme_Holo_NoActionBar : android.R.style.Theme_Holo_Light_NoActionBar);
        super.onCreate(saved);
        store = new Store(this);
        CrashNote.watch(store.files, versionName());
        boolean usedBefore = new File(store.files, "active").isFile();      // every version writes it when first opened
        Wheel.choose(store.settings);
        store.load();
        pages = new Pages(this);
        build();
        afterUpdate(usedBefore);
    }

    @Override protected void onResume() {
        super.onResume();
        resumed = true;
        if (lampCheck == null) {
            Wheel.choose(store.settings);
            store.load();
            master.setChecked(!"0".equals(Store.firstLine(new File(store.settings, "enabled"))));
            refreshPresets();
            redraw();
        }
        startLink();
        handler.removeCallbacks(nowTick);
        handler.post(nowTick);
        if (lampCheck != null) lampCheck.resume();
        letItSnow();
    }

    /** back leads out of a page opened from Settings before it leaves the app */
    @Override public void onBackPressed() {
        if (lampCheck != null || Pages.place == Modes.ABOUT) goPlace(Modes.SETTINGS);
        else if (Pages.place == Modes.LICENSES) goPlace(Modes.ABOUT);
        else super.onBackPressed();
    }

    @Override protected void onPause() {
        resumed = false;
        handler.removeCallbacks(artTick);
        stopTimingTest();
        handler.removeCallbacks(nowTick);
        stopLink();
        if (lampCheck != null) lampCheck.pause();
        snow.stop();
        rememberLight();
        super.onPause();
    }

    String versionName() {
        try {
            return getPackageManager().getPackageInfo(getPackageName(), 0).versionName;
        } catch (Exception e) {
            return "";
        }
    }

    // ---- the shell

    private void build() {
        railItems.clear();
        getWindow().setBackgroundDrawable(new ColorDrawable(Look.background));   // the one full-screen layer: the theme's is replaced
        LinearLayout root = new LinearLayout(this);

        LinearLayout rail = new LinearLayout(this);
        rail.setOrientation(LinearLayout.VERTICAL);
        rail.setBackgroundColor(Look.rail);
        rail.setPadding(Look.dp(12), Look.dp(10), Look.dp(12), Look.dp(12));
        LinearLayout head = new LinearLayout(this);
        head.setGravity(Gravity.CENTER_VERTICAL);
        head.setPadding(Look.dp(6), 0, 0, 0);
        TextView name = Look.words(this, "Ambient+", 20, Look.text);
        name.setTypeface(Typeface.DEFAULT_BOLD);
        name.setSingleLine(true);
        name.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { nameTapped(); }
        });
        head.addView(name, Rows.share(0, 0));
        master = new Toggle(this, !"0".equals(Store.firstLine(new File(store.settings, "enabled"))),
                "Turn Ambient+ on or off");
        master.setOnCheckedChangeListener(new CompoundButton.OnCheckedChangeListener() {
            @Override public void onCheckedChanged(CompoundButton b, boolean on) {
                Store.put(new File(store.settings, "enabled"), on ? "1" : "0");
                refreshRail();
                if (awayLine != null) awayLine.setText(pages.awayLine(Modes.key(store.cfg)));
                handler.removeCallbacks(nowTick);
                if (resumed) handler.post(nowTick);
            }
        });
        head.addView(master, Rows.own(8));
        rail.addView(head, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, Look.dp(48)));
        for (int i = 0; i < RAIL_PLACES.length; i++) railItem(rail, RAIL_PLACES[i], RAIL_ICONS[i], i == 0 ? 10 : 4);
        rail.addView(new View(this), new LinearLayout.LayoutParams(1, 0, 1));
        now = new NowPanel(this);
        rail.addView(now);
        root.addView(rail, new LinearLayout.LayoutParams(Look.dp(232), ViewGroup.LayoutParams.MATCH_PARENT));

        LinearLayout page = new LinearLayout(this);
        page.setOrientation(LinearLayout.VERTICAL);
        page.setPadding(Look.dp(24), Look.dp(10), Look.dp(40), 0);
        title = Look.words(this, "", 22, Look.text);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        title.setPadding(0, Look.dp(8), 0, 0);
        page.addView(title);
        banner = Look.words(this, BLOCKED, 15, Look.dangerText);
        banner.setBackgroundDrawable(Look.box(Look.danger, 0, 0, 10));
        banner.setPadding(Look.dp(14), Look.dp(8), Look.dp(14), Look.dp(8));
        banner.setVisibility(View.GONE);
        LinearLayout.LayoutParams wp = Rows.wide(0);
        wp.bottomMargin = Look.dp(8);
        page.addView(banner, wp);
        modeBar = new LinearLayout(this);
        modeBar.setBaselineAligned(false);     // the bold label's baseline pushed the others down, past the bar's edge
        page.addView(modeBar, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, Look.dp(52)));
        // what the mode does, and its presets beside it: when an edit brings Save, nothing under it moves
        about = new LinearLayout(this);
        about.setGravity(Gravity.CENTER_VERTICAL);
        about.setBaselineAligned(false);
        hint = Look.words(this, "", 16, Look.muted);
        hint.setMaxLines(2);
        hint.setEllipsize(TextUtils.TruncateAt.END);
        about.addView(hint, Rows.share(0, 0));
        presetScroll = new HorizontalScrollView(this);
        presetScroll.setHorizontalScrollBarEnabled(false);
        presetRow = new LinearLayout(this);
        presetRow.setBaselineAligned(false);
        presetRow.setGravity(Gravity.CENTER_VERTICAL);
        presetScroll.addView(presetRow, new ViewGroup.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, Look.dp(44)));
        about.addView(presetScroll, new LinearLayout.LayoutParams(0, Look.dp(44)));
        LinearLayout.LayoutParams ap = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, Look.dp(44));
        ap.topMargin = Look.dp(4);
        page.addView(about, ap);
        scroller = new ScrollView(this) {
            // the edges fade into a plain colour: without one, Android draws the whole page into a layer first
            @Override public int getSolidColor() { return Look.background; }
        };
        scroller.setVerticalFadingEdgeEnabled(true);
        scroller.setFadingEdgeLength(Look.dp(18));
        column = new LinearLayout(this);
        column.setOrientation(LinearLayout.VERTICAL);
        column.setPadding(0, 0, 0, Look.dp(20));
        scroller.addView(column);
        LinearLayout.LayoutParams sp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1);
        page.addView(scroller, sp);
        root.addView(page, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1));
        snow = new Snowfall(this, new Snowfall.Settling() {
            @Override public void depth(float share) { now.setSnow(christmasOn() ? share : 0); }
        });
        FrameLayout all = new FrameLayout(this);
        all.addView(root);
        all.addView(snow);
        setContentView(all);
        ((FrameLayout) findViewById(android.R.id.content)).setForeground(null);   // the light theme's shadow of a missing title bar
    }

    private void railItem(LinearLayout rail, final int place, int icon, int topDp) {
        LinearLayout item = new LinearLayout(this);
        item.setGravity(Gravity.CENTER_VERTICAL);
        item.setPadding(Look.dp(14), 0, Look.dp(14), 0);
        item.setBackgroundDrawable(new Look.Plate(0, 0, 25, 0));
        View ic = new View(this);
        ic.setBackgroundDrawable(new Icons(icon, Look.text, Look.density));
        item.addView(ic, new LinearLayout.LayoutParams(Look.dp(26), Look.dp(26)));
        TextView label = Look.words(this, Modes.PLACE[place], 18, Look.text);
        label.setPadding(Look.dp(14), 0, 0, 0);
        item.addView(label, Rows.share(0, 0));
        TextView inUse = Look.linked(Look.words(this, "", 14, Look.link));
        inUse.setTypeface(Typeface.DEFAULT_BOLD);
        item.addView(inUse);
        item.setContentDescription(Modes.PLACE[place]);
        item.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { goPlace(place); }
        });
        item.setTag(place);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, Look.dp(50));
        lp.topMargin = Look.dp(topDp);
        rail.addView(item, lp);
        railItems.add(new View[] {item, ic, label, inUse});
    }

    /** the place on screen, and the one whose mode lights the car: none while Ambient+ is off */
    private void refreshRail() {
        int on = Pages.current(store.cfg), live = master.isChecked() ? Modes.placeOf(Modes.key(store.cfg)) : -1;
        if (on == Modes.ABOUT || on == Modes.LICENSES || lampCheck != null) on = Modes.SETTINGS;
        for (View[] v : railItems) {
            int place = (Integer) v[0].getTag();
            final boolean sel = place == on;
            final Look.Plate plate = (Look.Plate) v[0].getBackground();
            final Icons icon = (Icons) v[1].getBackground();
            Look.tint(v[0], new Runnable() {
                @Override public void run() {
                    plate.paint(sel ? Look.railOn : 0, 0);
                    icon.colour(sel ? Look.accent : Look.text);
                }
            });
            ((TextView) v[2]).setTypeface(sel ? Typeface.DEFAULT_BOLD : Typeface.DEFAULT);
            ((TextView) v[3]).setText(place == live ? "In use" : "");
        }
    }

    private static final String BLOCKED = "Another lighting mod is installed, so Ambient+ is leaving the lamp alone. To use "
            + "Ambient+, remove that mod in HMG-API.";
    private static final String RESTARTS = "The head unit restarted soon after Ambient+ started, several times in a row. To "
            + "be safe, Ambient+ has paused and leaves the lamp alone. To try again, switch it off and on at the top left.";
    private static final String FULL = "The head unit's storage is full, so Ambient+ has paused. It starts by itself once "
            + "there is room.";

    private boolean blocked() {
        return new File(Store.PUBLIC, "blocked").exists();
    }

    /** why the service has paused itself (only on NEMESIS: src/nemesis.c), else null */
    private String resting() {
        return Host.NEMESIS ? Store.firstLine(new File(Store.PUBLIC, "resting")) : null;
    }

    private void showBanner() {
        String why = blocked() ? BLOCKED : null;
        if (why == null) {
            String rest = resting();
            if (rest != null) why = rest.equals("full") ? FULL : RESTARTS;
        }
        if (why != null && !why.contentEquals(banner.getText())) banner.setText(why);
        banner.setVisibility(why != null ? View.VISIBLE : View.GONE);
    }

    /** a page's title (null where the mode bar says it) and the line under it (null for none) */
    void header(String t, String h) {
        title.setText(t);
        title.setVisibility(t == null ? View.GONE : View.VISIBLE);
        hint.setText(h);
        about.setVisibility(h == null ? View.GONE : View.VISIBLE);
    }

    void hideModes() {
        modeBar.setVisibility(View.GONE);
    }

    /** the place's modes as equal buttons; the one in use is filled */
    void showModes(String[][] modes, String current) {
        modeBar.setVisibility(View.VISIBLE);
        modeBar.removeAllViews();
        for (int i = 0; i < modes.length; i++) {
            final String key = modes[i][0];
            TextView b = Look.button(this, modes[i][1], key.equals(current));
            b.setOnClickListener(new View.OnClickListener() {
                @Override public void onClick(View v) { pickMode(key); }
            });
            modeBar.addView(b, Rows.share(52, i == 0 ? 0 : MODE_GAP_DP));
        }
    }

    /** the page body again, from the current values */
    void redraw() {
        handler.removeCallbacks(artTick);
        column.removeAllViews();
        artCard = null;
        highlightCard = null;
        garland = null;
        nowLine = null;
        awayLine = null;
        nowDial = null;
        graph = null;
        meter = null;
        refreshRail();
        letItSnow();
        showBanner();
        if (lampCheck != null) {
            header("Lamp check", "Tests the lamp, then saves a report you can keep");
            hideModes();
            presetScroll.setVisibility(View.GONE);
            column.addView(lampCheck);
            return;
        }
        pages.fill(column);
    }

    boolean turnedOn() {
        return master.isChecked();
    }

    /** brings a row of the page to its top, once the page is laid out */
    void scrollTo(final View row) {
        scroller.post(new Runnable() {
            @Override public void run() {
                if (row.getParent() == null) return;
                Rect at = new Rect(0, 0, 1, 1);
                scroller.offsetDescendantRectToMyCoords(row, at);
                scroller.smoothScrollTo(0, at.top - Look.dp(20));       // clear of the fading edge
            }
        });
    }

    void goPlace(int place) {
        closeLampCheck();
        Pages.place = place;
        refreshPresets();
        redraw();
        scroller.scrollTo(0, 0);
    }

    void openLampCheck() {
        lampCheck = new LampCheckPage(this, store.files, new LampCheckPage.Exit() {
            @Override public void close() { goPlace(Modes.SETTINGS); }
        });
        refreshPresets();
        redraw();
        scroller.scrollTo(0, 0);
    }

    private void closeLampCheck() {
        if (lampCheck == null) return;
        lampCheck.pause();
        lampCheck = null;
    }

    // ---- presets

    private TextView chip(String label, boolean active, boolean action) {
        TextView t = Look.press(this, label, 16, new Look.Plate(Look.card, Look.outline, 20, 0));
        t.setPadding(Look.dp(16), 0, Look.dp(16), 0);
        if (active) Look.choose(t, true);
        else if (action) Look.linked(t);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, Look.dp(40));
        lp.leftMargin = Look.dp(8);
        presetRow.addView(t, lp);
        return t;
    }

    /** the current mode's presets, on its own place (Music, Driving, Hybrid), when there is something to pick or save */
    private void refreshPresets() {
        presetRow.removeAllViews();
        String key = Modes.key(store.cfg);
        int sec = Pages.current(store.cfg);
        boolean show = lampCheck == null && sec == Modes.placeOf(key) && sec <= Modes.HYBRID, own = store.active.startsWith("c:");
        List<String> ids = show ? store.idsFor(key) : new ArrayList<String>();
        show &= ids.size() > 1 || store.edited || own || store.hasOverride();
        presetScroll.setVisibility(show ? View.VISIBLE : View.GONE);
        if (!show) return;
        TextView label = Look.words(this, "Presets", 16, Look.muted);
        label.setPadding(Look.dp(24), 0, Look.dp(4), 0);
        presetRow.addView(label);
        for (final String id : ids) {
            chip(Modes.presetName(id), id.equals(store.active), false).setOnClickListener(new View.OnClickListener() {
                @Override public void onClick(View v) { pickPreset(id); }
            });
        }
        if (store.edited) {
            chip("Save", false, true).setOnClickListener(new View.OnClickListener() {
                @Override public void onClick(View v) { store.saveOver(); refreshPresets(); }
            });
            chip("Save as new\u2026", false, true).setOnClickListener(new View.OnClickListener() {
                @Override public void onClick(View v) { askName(null); }
            });
        }
        if (own) chip("Delete", false, true).setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { askDelete(); }
        });
        else if (store.hasOverride()) chip("Reset", false, true).setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { askReset(); }
        });
        presetRow.measure(View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED),
                View.MeasureSpec.makeMeasureSpec(Look.dp(44), View.MeasureSpec.EXACTLY));
        presetScroll.getLayoutParams().width = Math.min(presetRow.getMeasuredWidth(), Look.dp(PRESETS_MAX_DP));
        presetScroll.requestLayout();
    }

    private void pickPreset(String id) {
        if (id.equals(store.active) && !store.edited) return;
        if (store.edited) askUnsaved(id); else switchTo(id);
    }

    /** a mode brings back the preset last used with it (or its own built-in): picking a mode never edits a preset */
    void pickMode(String key) {
        if (key.equals(Modes.key(store.cfg))) return;
        String target = store.lastFor(key);
        if (store.edited) askUnsaved(target); else switchTo(target);
    }

    private void switchTo(String id) {
        if (!store.apply(id)) return;
        Pages.place = -1;
        closeLampCheck();
        refreshPresets();
        redraw();
        scroller.scrollTo(0, 0);
    }

    private void askUnsaved(final String then) {
        new Ask(this, "Save changes to " + Modes.presetName(store.active) + "?", "If you don't save them, your changes are lost.")
                .answer("Discard", false, new Runnable() {
                    @Override public void run() { switchTo(then); }
                })
                .answer("Save as new", false, new Runnable() {
                    @Override public void run() { askName(then); }
                })
                .answer("Save", true, new Runnable() {
                    @Override public void run() { store.saveOver(); switchTo(then); }
                })
                .show();
    }

    /** Save as new: a name, then (if given) the preset to switch to once saved */
    private void askName(final String then) {
        Ask q = new Ask(this, "Save preset as", null);
        final EditText field = q.field(store.active.startsWith("c:") ? store.active.substring(2) : store.freeName());
        q.answer("Cancel", false, null).answer("Save", true, new Runnable() {
            @Override public void run() {
                store.saveAs(field.getText().toString());
                if (then != null) switchTo(then);
                else { refreshPresets(); redraw(); }
            }
        }).show();
    }

    private void askDelete() {
        final String own = Modes.ownPreset(Modes.key(store.cfg));
        new Ask(this, "Delete " + Modes.presetName(store.active) + "?", "The lights switch to " + Modes.presetName(own) + ".")
                .answer("Cancel", false, null)
                .answer("Delete", true, new Runnable() {
                    @Override public void run() { store.deleteOwn(store.active); switchTo(own); }
                })
                .show();
    }

    private void askReset() {
        new Ask(this, "Reset " + Modes.presetName(store.active) + "?",
                "Your saved changes to it are removed, and it goes back to how it was shipped.")
                .answer("Cancel", false, null)
                .answer("Reset", true, new Runnable() {
                    @Override public void run() { store.dropOverride(); switchTo(store.active); }
                })
                .show();
    }

    // ---- fast light changes

    boolean fast() { return "1".equals(store.car("fast_changes", "0")); }

    private static final String WEAR = "Lively modes change the light thousands of times an hour. Your car may save each change to "
            + "memory that wears out over time. This isn't confirmed. If it's true, the damage would be permanent.";
    private static final String RISKS = "\u2022 Your car may save every light change to memory that wears out over time. This isn't "
            + "confirmed.\n"
            + "\u2022 If it's true, the damage would be permanent. Turning this off later wouldn't undo it, and a part of your car could "
            + "need replacing.\n"
            + "\u2022 With this on, there can be up to 7,200 light changes an hour. With it off, there are at most 120.\n"
            + "\u2022 You use this at your own risk.";
    private static final String PARK_FIRST = "Fast light changes can only be turned on in Park.";

    /** off comes at once; on only after two questions, the second with the risks one by one, and in Park */
    void turnFast(boolean on) {
        if (!on) { setFast(false); return; }
        if (parkFirst()) return;
        new Ask(this, "Turn on fast light changes?", WEAR)
                .answer("Keep it calm", true, null)
                .answer("Continue", false, new Runnable() {
                    @Override public void run() { if (!parkFirst()) askRisks(); }
                })
                .show();
    }

    /** the answers are the other way round from the first question's, so a quick second tap in the same place keeps it calm */
    private void askRisks() {
        new Ask(this, "Are you sure? These are the risks", RISKS)
                .answer("I accept the risk", false, new Runnable() {
                    @Override public void run() { if (!parkFirst()) setFast(true); }
                })
                .answer("Keep it calm", true, null)
                .show();
    }

    /** out of Park: says that it has to wait */
    private boolean parkFirst() {
        if (!outOfPark()) return false;
        Toast.makeText(this, PARK_FIRST, Toast.LENGTH_LONG).show();
        return true;
    }

    /** what the service said about changes and Park is still true: it says it each second, and not at all when it isn't running */
    private boolean told() { return SystemClock.uptimeMillis() - changesAt < 4000; }

    private boolean outOfPark() { return park == 0 && told(); }

    private void setFast(boolean on) {
        if (!on) stopTimingTest();
        store.setCar("fast_changes", on ? "1" : "0");
        redraw();
        handler.removeCallbacks(nowTick);
        if (resumed) handler.post(nowTick);
    }

    /**
     * The message about fast light changes, for an owner who had an earlier version: once, when the app is first opened after
     * the update, and never again. That is written down before it's shown, and when it can't be, the message waits: a restart
     * or the next update never brings it back. A first install only writes it down.
     */
    private void afterUpdate(boolean usedBefore) {
        if (getSharedPreferences("ui", MODE_PRIVATE).getBoolean("fast_told", false)) return;
        if (!getSharedPreferences("ui", MODE_PRIVATE).edit().putBoolean("fast_told", true).commit() || !usedBefore) return;
        handler.post(new Runnable() {
            @Override public void run() {
                if (isFinishing()) return;
                String key = Modes.key(store.cfg);
                new Ask(LightsActivity.this, "Please read: fast light changes are " + (fast() ? "on" : "off"),
                        updateNote(fast(), Modes.quick(key) ? Modes.name(key) : null))
                        .answer("Got it", true, null)
                        .answer("Open Settings", false, new Runnable() {
                            @Override public void run() { goPlace(Modes.SETTINGS); }
                        })
                        .staysOpen()
                        .show();
            }
        });
    }

    /** what that message says. waits: the mode in use when it's one that needs fast light changes, else null */
    static String updateNote(boolean on, String waits) {
        String s = "Your car may save every light change to memory that wears out over time. This isn't confirmed. If it's true, the "
                + "damage would be permanent.\n\n";
        if (on) return s + "You turned on Fast light changes in an earlier version, and it's still on: up to 2 light changes a second. "
                + "You can turn it off at any time in Settings > Fast light changes.";
        s += "So pulsing with the beat and the lively modes need a switch: Settings > Fast light changes. It's off, and the light "
                + "changes at most 120 times an hour.";
        return waits == null ? s : s + "\n\n" + waits + ", the mode you're using, needs it too. Your own light stays on until you turn it on.";
    }

    // ---- Christmas (Season)

    private boolean christmasOn() {
        return Season.MODE.equals(Modes.key(store.cfg));
    }

    boolean christmasOffered() {
        return Season.offered(Calendar.getInstance(), unpacked(), Modes.key(store.cfg));
    }

    private boolean unpacked() {
        return getSharedPreferences("ui", MODE_PRIVATE).getBoolean("christmas", false);
    }

    /** five quick taps on the name: out of season Christmas comes out of its box, or goes back in; in season it's out */
    private void nameTapped() {
        if (!season.tap(SystemClock.uptimeMillis())) return;
        boolean inSeason = Season.open(Calendar.getInstance()), out = inSeason || !unpacked();
        if (!inSeason) getSharedPreferences("ui", MODE_PRIVATE).edit().putBoolean("christmas", out).commit();
        Toast.makeText(this, out ? "Ho ho ho! Christmas is under Music." : "Christmas is packed away until December.",
                Toast.LENGTH_LONG).show();
        if (!out) { redraw(); return; }
        goPlace(Modes.MUSIC);
        snow.fall(false);                  // a short fall; with Christmas in use it's snowing already
    }

    /** it snows for as long as Christmas is in use and the app is in front, driving or not */
    private void letItSnow() {
        if (christmasOn() && resumed) snow.fall(true);
        else if (snow.steady()) snow.stop();
        if (!snow.falling()) now.setSnow(christmasOn() ? 1 : 0);
    }

    int lampRgb() { return now.lampRgb(); }

    int lampLevel() { return now.lampLevel(); }

    /** one value changed on the page: written at once; the first change brings Save beside the presets */
    void set(String key, String value) {
        boolean first = !store.edited;
        store.set(key, value);
        if (first) refreshPresets();       // listing them reads every preset's file
        configureMeter();
    }

    // ---- the live lines

    private void startLink() {
        stopLink();
        link = new MeterLink(new MeterLink.Sink() {
            @Override public void line(String s) { onLine(s); }
        });
        link.start();
    }

    private void stopLink() {
        if (link != null) link.finish();
        link = null;
    }

    /** a drive graph on screen: a fresh connection, so the daemon sends the rows the file doesn't have yet */
    void watchGraph(DriveGraph g) {
        graph = g;
        if (resumed) startLink();
    }

    void configureMeter() {
        if (meter == null) return;
        java.util.Map<String, String> cfg = store.cfg;
        String mode = cfg.get("mode");
        boolean spectrum = "spectrum".equals(mode);
        List<Bands.Band> bands = Bands.parse(cfg.get("bands"));
        if (bands.isEmpty()) bands = Bands.parse(Bands.DEFAULT);
        int[] colours = new int[spectrum ? bands.size() : 0];
        for (int i = 0; i < colours.length; i++) colours[i] = Wheel.band(bands.get(i).colour);
        meter.configure(spectrum, Pages.beatsMatter(cfg), !"pulse".equals(mode) && !Pages.oneLevel(cfg), colours,
                Bands.titles(bands), Store.num(cfg.get("switch_margin"), 30), Store.num(cfg.get("sensitivity"), 150),
                Store.num(cfg.get("loudness_range_db"), 12));
    }

    private void onLine(String s) {
        if (s.startsWith("hist")) { historyLine(s); return; }
        if (s.startsWith("lamp ")) {
            String[] p = s.split(" ");
            if (p.length < 3) return;
            try { now.setLamp(Integer.parseInt(p[1], 16), Integer.parseInt(p[2])); } catch (NumberFormatException ignored) { }
            if (garland != null) garland.setLamp(now.lampRgb(), now.lampLevel());
            followLight();
            return;
        }
        if (s.startsWith("changes ")) {
            String[] p = s.split(" ");
            if (p.length > 2) { changeWait = Store.num(p[1], 0); park = Store.num(p[2], -1); changesAt = SystemClock.uptimeMillis(); }
            return;
        }
        if (s.startsWith("speed ") || s.startsWith("power ") || s.startsWith("pedal ") || s.startsWith("eff ")) { gaugeLine(s); return; }
        lastMusic = SystemClock.uptimeMillis();
        if (meter != null) meter.feed(s);
    }

    private void historyLine(String s) {
        if (graph == null) return;
        if (s.startsWith("histdrive ")) {
            long start;
            try { start = Long.parseLong(s.substring(10).trim()); } catch (NumberFormatException e) { return; }
            if (start != 0 && start != graph.start() && start != graphReloadedFor) {
                graphReloadedFor = start;
                redraw();
            }
        } else if (s.startsWith("hist ") && graph.add(s.substring(5))) {
            graph.invalidate();
        }
    }

    /** Efficiency from this trip needs its first stretch: 0.5 km, or 0.3 mi */
    static String tripWait(boolean km) {
        return "Now: counting the trip's first " + (km ? "0.5 km" : "0.3 mi");
    }

    private void gaugeLine(String s) {
        Dial d = GaugeReadings.dialOf(s);
        if (d == null) return;
        boolean km = Dial.carKm();
        String now = readings.take(s, km);
        if (nowLine == null || nowDial != d) return;
        if (GaugeReadings.waiting(s)) nowLine.setText(tripWait(km));
        else if (now != null) nowLine.setText("Now: " + now + GaugeReadings.limit(s));
    }

    /** the Now panel's line and the banner, every 2 s */
    private final Runnable nowTick = new Runnable() {
        @Override public void run() {
            String key = Modes.key(store.cfg);
            boolean off = "0".equals(Store.firstLine(new File(store.settings, "enabled")));
            boolean music = SystemClock.uptimeMillis() - lastMusic < 3000;
            Dial d = Dial.of(key);
            String s;
            if (off) s = "Off: the car's own ambient light";
            else if (blocked()) s = "Left to the other lighting mod";
            else if (resting() != null) s = "Paused for safety";
            else if (Modes.quick(key) && !fast()) s = "Waiting for fast light changes";
            else if (changeWait > 0 && told()) s = "Keeping this color, next change in " + waitText(changeWait);
            else if (d != null) {
                String v = readings.of(d);
                s = Modes.name(key) + ": " + (v != null ? v : "waiting for the car");
            } else if (key.equals(Season.MODE)) s = music ? "Following the music" : "Fairy lights";
            else if (Modes.isEffect(key)) s = Modes.name(key) + " effect";
            else if (key.equals("nightdrive")) s = music ? "Music" + (readings.of(Dial.SPEED) != null ? ", " + readings.of(Dial.SPEED) : "") : "Waiting for music";
            else s = music ? "Following the music" : "Waiting for music";
            now.setStatus(s);
            showBanner();
            handler.postDelayed(this, 2000);
        }
    };

    /** "20 s", in tens, or "3 min" */
    static String waitText(int seconds) {
        return seconds <= 90 ? (seconds + 9) / 10 * 10 + " s" : (seconds + 59) / 60 + " min";
    }

    // ---- album art

    private final Runnable artTick = new Runnable() {
        @Override public void run() {
            if (artCard == null) return;
            if (Pages.artStamp(Store.cover(LightsActivity.this)) != artStamp) pages.fillArtCard();
            handler.postDelayed(this, ART_TICK_MS);
        }
    };

    void startArtTick() {
        handler.removeCallbacks(artTick);
        handler.postDelayed(artTick, ART_TICK_MS);
    }

    // ---- the timing test

    private final Runnable timingTestEnd = new Runnable() {
        @Override public void run() { stopTimingTest(); redraw(); }
    };

    void startTimingTest() {
        if ("0".equals(Store.firstLine(new File(store.settings, "enabled")))) {
            Toast.makeText(this, "Turn Ambient+ on first: the test flashes the light.", Toast.LENGTH_LONG).show();
            return;
        }
        store.setCar("lamp_test", "timing " + (System.currentTimeMillis() / 1000 + TIMING_TEST_S));
        timingTestOn = true;
        handler.removeCallbacks(timingTestEnd);
        handler.postDelayed(timingTestEnd, TIMING_TEST_S * 1000L);
    }

    void stopTimingTest() {
        handler.removeCallbacks(timingTestEnd);
        if (!timingTestOn) return;
        timingTestOn = false;
        store.setCar("lamp_test", "off");
    }

    // ---- the highlight colour

    void chooseAccent(String key) {
        if (key.equals(Look.accentKey)) return;
        getSharedPreferences("ui", MODE_PRIVATE).edit().putString("accent", key).commit();
        int light = now.lampRgb();
        Look.highlight(key, light >= 0 ? light : Look.lightRgb);
        rememberLight();
        pages.fillHighlightCard();
        Look.retint(getWindow().getDecorView());
    }

    /** the light's colour last followed, for the next start: until the daemon says what the lamp shows */
    private void rememberLight() {
        if (Look.lightRgb < 0) return;
        getSharedPreferences("ui", MODE_PRIVATE).edit().putInt("light_rgb", Look.lightRgb).commit();
    }

    /**
     * Match light: the highlight takes the lamp's colour at every change, as the daemon reports it: at once, or with
     * changes closer than a tenth of a second together. Only colours change on screen (Look.retint), so nothing moves
     * under a finger.
     */
    private void followLight() {
        if (following || !Look.accentKey.equals(Accent.LIGHT) || now.lampRgb() == Look.lightRgb) return;
        following = true;
        handler.postAtTime(new Runnable() {
            @Override public void run() {
                following = false;
                followed = SystemClock.uptimeMillis();
                int rgb = now.lampRgb();
                if (rgb < 0 || !Look.accentKey.equals(Accent.LIGHT)) return;
                if (Look.highlight(Accent.LIGHT, rgb)) Look.retint(getWindow().getDecorView());
            }
        }, followed + FOLLOW_MS);
    }
}
