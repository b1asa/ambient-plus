// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import android.content.Context;

import java.io.BufferedReader;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * The settings folder and the presets. files/settings/ holds one value per file and is what the daemon (root) reads:
 * it is the only record of the current values. files/active says which preset they came from ("b:name" built in,
 * "c:name" the owner's own; a trailing * when edited since). files/presets/ holds the owner's presets,
 * files/overrides/ a built-in saved over (the shipped one stays in the APK), and files/last-MODE the preset last used
 * in each mode.
 */
final class Store {
    static final String PUBLIC = Host.PUBLIC;
    static final String FIRST_RUN = "b:auto";

    private final Context context;
    final File files, settings, custom, overrides;
    final Map<String, String> cfg = new LinkedHashMap<String, String>();
    String active = "";
    boolean edited;

    Store(Context c) {
        context = c;
        files = c.getFilesDir();
        settings = new File(files, "settings");
        custom = new File(files, "presets");
        overrides = new File(files, "overrides");
        settings.mkdirs();
        custom.mkdirs();
        overrides.mkdirs();
    }

    /** the playing song's cover (ArtStore) */
    static File cover(Context c) {
        return new File(c.getFilesDir(), "nowplaying/art");
    }

    // ---- files

    /** the first line, trimmed; null when missing or unreadable */
    static String firstLine(File f) {
        try {
            BufferedReader r = new BufferedReader(new InputStreamReader(new FileInputStream(f), "UTF-8"));
            try {
                String s = r.readLine();
                return s == null ? null : s.trim();
            } finally {
                r.close();
            }
        } catch (IOException e) {
            return null;
        }
    }

    /** writes value and a newline through a temporary file renamed over the target */
    static boolean put(File f, String value) {
        File tmp = new File(f.getParentFile(), "." + f.getName() + ".tmp");
        try {
            FileOutputStream o = new FileOutputStream(tmp);
            try { o.write((value + "\n").getBytes("UTF-8")); } finally { o.close(); }
        } catch (IOException e) {
            tmp.delete();
            return false;
        }
        if (tmp.renameTo(f)) return true;
        f.delete();                      // a file left by root can't always be replaced: remove it, then rename
        if (tmp.renameTo(f)) return true;
        tmp.delete();
        return false;
    }

    static int num(String s, int fallback) {
        if (s == null) return fallback;
        try { return Integer.parseInt(s.trim()); } catch (NumberFormatException e) { return fallback; }
    }

    String asset(String path) {
        try {
            InputStream in = context.getAssets().open(path);
            try { return slurp(in); } finally { in.close(); }
        } catch (IOException e) {
            return null;
        }
    }

    private static String slurp(InputStream in) throws IOException {
        ByteArrayOutputStream b = new ByteArrayOutputStream();
        byte[] buf = new byte[8192];
        for (int n; (n = in.read(buf)) > 0; ) b.write(buf, 0, n);
        return b.toString("UTF-8");
    }

    // ---- settings

    /** this car's and its owner's own settings: no preset writes, reads or removes them */
    static boolean carSetting(String key) {
        return key.equals("auto_lead_ms") || key.equals("auto_intensity") || key.equals("auto_drive_calm")
                || key.equals("lamp_test") || key.equals("players_art") || key.equals("fast_changes") || key.equals("fast_rate");
    }

    private static boolean outsidePresets(String key) {
        return key.equals("enabled") || key.equals("debug") || key.equals("palette") || carSetting(key);
    }

    /** a car setting, its default when the file is missing or empty */
    String car(String key, String fallback) {
        String v = firstLine(new File(settings, key));
        return v == null || v.isEmpty() ? fallback : v;
    }

    void setCar(String key, String value) {
        put(new File(settings, key), value);
    }

    /** reads the settings and the active preset; applies the first-run preset, or a shipped built-in that changed */
    void load() {
        cfg.clear();
        File[] fs = settings.listFiles();
        if (fs != null) {
            Arrays.sort(fs);
            for (File f : fs) {
                String k = f.getName();
                if (k.startsWith(".") || outsidePresets(k) || !f.isFile()) continue;
                String v = firstLine(f);
                if (v != null) cfg.put(k, v);
            }
        }
        String a = firstLine(new File(files, "active"));
        edited = a != null && a.endsWith("*");
        if (edited) a = a.substring(0, a.length() - 1);
        active = a == null || a.length() < 3 ? "" : a;
        if (cfg.isEmpty()) {
            apply(FIRST_RUN);
        } else if (active.startsWith("b:") && !edited) {
            Map<String, String> shipped = read(active);
            if (!shipped.isEmpty() && !shipped.equals(cfg)) apply(active);
        }
    }

    /** one value changed by hand: written at once, and the preset is now edited */
    void set(String key, String value) {
        put(new File(settings, key), value);
        cfg.put(key, value);
        edited = true;
        saveActive();
    }

    private void writeAll() {
        File[] fs = settings.listFiles();
        if (fs != null)
            for (File f : fs) {
                String k = f.getName();
                if (!k.startsWith(".") && !outsidePresets(k) && !cfg.containsKey(k)) f.delete();
            }
        for (Map.Entry<String, String> e : cfg.entrySet()) put(new File(settings, e.getKey()), e.getValue());
    }

    private void saveActive() {
        put(new File(files, "active"), active + (edited ? "*" : ""));
    }

    // ---- presets

    List<String> ids() {
        List<String> out = new ArrayList<String>();
        for (String b : Modes.BUILT_IN) out.add("b:" + b);
        List<String> own = new ArrayList<String>();
        String[] names = custom.list();
        if (names != null)
            for (String n : names) if (n.endsWith(".conf") && !n.startsWith(".")) own.add(n.substring(0, n.length() - 5));
        Collections.sort(own, String.CASE_INSENSITIVE_ORDER);
        for (String n : own) out.add("c:" + n);
        return out;
    }

    private static String nameOf(String id) {
        return id.length() > 2 ? id.substring(2) : "";
    }

    /** a preset's values (empty when it can't be read); keys outside presets are dropped */
    Map<String, String> read(String id) {
        Map<String, String> out = new LinkedHashMap<String, String>();
        String text;
        try {
            File own = id.startsWith("c:") ? new File(custom, nameOf(id) + ".conf") : new File(overrides, nameOf(id) + ".conf");
            if (own.isFile() || id.startsWith("c:")) {
                InputStream in = new FileInputStream(own);
                try { text = slurp(in); } finally { in.close(); }
            } else if (id.startsWith("b:")) {
                text = asset("presets/" + nameOf(id) + ".conf");
                if (text == null) return out;
            } else {
                return out;
            }
        } catch (IOException e) {
            return out;
        }
        return presetValues(text);
    }

    /** a preset file's key=value lines, in order; comments, other lines and keys outside presets (the on/off switch,
     *  debug, the wheel, the car's own settings) are dropped, so applying a preset never changes them */
    static Map<String, String> presetValues(String text) {
        Map<String, String> out = new LinkedHashMap<String, String>();
        for (String raw : text.split("\n")) {
            String line = raw.trim();
            int eq = line.indexOf('=');
            if (line.startsWith("#") || eq <= 0) continue;
            String k = line.substring(0, eq);
            if (!outsidePresets(k)) out.put(k, line.substring(eq + 1));
        }
        return out;
    }

    boolean apply(String id) {
        Map<String, String> m = read(id);
        if (m.isEmpty()) return false;
        cfg.clear();
        cfg.putAll(m);
        active = id;
        edited = false;
        writeAll();
        saveActive();
        remember(Modes.key(cfg), id);
        return true;
    }

    private String text() {
        StringBuilder b = new StringBuilder();
        for (Map.Entry<String, String> e : cfg.entrySet()) {
            if (b.length() > 0) b.append('\n');
            b.append(e.getKey()).append('=').append(e.getValue());
        }
        return b.toString();
    }

    /** Save: the edits go into the preset they were made to (a built-in's into its override) */
    void saveOver() {
        File dir = active.startsWith("c:") ? custom : overrides;
        put(new File(dir, nameOf(active) + ".conf"), text());
        edited = false;
        saveActive();
    }

    void saveAs(String name) {
        String n = clean(name);
        if (n.isEmpty()) n = freeName();
        put(new File(custom, n + ".conf"), text());
        active = "c:" + n;
        edited = false;
        saveActive();
        remember(Modes.key(cfg), active);
    }

    boolean hasOverride() {
        return active.startsWith("b:") && new File(overrides, nameOf(active) + ".conf").isFile();
    }

    void dropOverride() {
        new File(overrides, nameOf(active) + ".conf").delete();
    }

    void deleteOwn(String id) {
        new File(custom, nameOf(id) + ".conf").delete();
    }

    /** a preset name made safe as a file name */
    static String clean(String name) {
        StringBuilder b = new StringBuilder();
        for (char ch : name.toCharArray()) if (ch != '/' && ch != '\\' && ch >= 0x20 && ch != 0x7F) b.append(ch);
        String s = b.toString().trim();
        while (s.startsWith(".")) s = s.substring(1).trim();
        while (s.endsWith("*")) s = s.substring(0, s.length() - 1).trim();
        if (s.length() > 40) s = s.substring(0, 40).trim();
        return s;
    }

    String freeName() {
        for (int n = 1; ; n++) if (!new File(custom, "My preset " + n + ".conf").exists()) return "My preset " + n;
    }

    /** the preset last used in a mode, if it still exists and still is that mode; else the mode's own built-in */
    String lastFor(String mode) {
        String id = firstLine(new File(files, "last-" + mode));
        if (id != null && ids().contains(id) && mode.equals(Modes.key(read(id)))) return id;
        return Modes.ownPreset(mode);
    }

    private void remember(String mode, String id) {
        put(new File(files, "last-" + mode), id);
    }

    /** presets listed for a mode, in list order: those of the mode, and the active one whatever it reads as */
    List<String> idsFor(final String mode) {
        List<String> out = new ArrayList<String>();
        for (String id : ids()) if (id.equals(active) || mode.equals(Modes.key(read(id)))) out.add(id);
        if (!active.isEmpty() && !out.contains(active)) out.add(0, active);
        return out;
    }
}
