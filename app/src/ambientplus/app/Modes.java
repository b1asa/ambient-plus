// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import java.util.Map;

/**
 * The modes (how the light behaves), the places in the rail that hold them, and the built-in presets. A mode is the
 * `mode` setting, except that Pulse in the car's drive-mode colour (pulse_color -2) is a mode of its own.
 */
final class Modes {
    static final int MUSIC = 0, DRIVING = 1, HYBRID = 2, EFFECTS = 3, SETTINGS = 4, ABOUT = 5, LICENSES = 6;
    static final String[] PLACE = {"Music", "Driving", "Hybrid", "Effects", "Settings", "About", "Licenses"};

    /** per place with modes: {key, name, what it does} */
    static final String[][][] TABLE = {
        {{"auto", "Auto", "Colors from the album art that move with the beat and the song's big moments"},
         {"spectrum", "Frequencies", "Bass, mids and highs each get a color; the loudest lights the cabin"},
         {"pulse", "Pulse", "One color that brightens on the beat"},
         {"beat", "Color Steps", "A new color on the beat, stepping around the wheel"},
         {"christmas", "Christmas", "Red, green, gold and snow white that dance to your music, and fairy lights without it"}},
        {{"speed", "Speed", "The color changes with your speed"},
         {"power", "Power", "The color shows how hard the motor pulls, or how much it regenerates"},
         {"pedal", "Pedal", "The color follows the accelerator as you press it"},
         {"efficiency", "Efficiency", "The color shows how efficiently you drive"}},
        {{"nightdrive", "Night Drive", "Your speed picks the color; the music moves the brightness"},
         {"drivepulse", "Drive Mode Pulse", "The car's drive-mode color, brightening on the beat"}},
        {{"solid", "Solid", "One steady color"},
         {"alternate", "Alternate", "Two colors taking turns"},
         {"breathe", "Breathe", "Slowly brightens and dims, in one color or two"},
         {"rainbow", "Rainbow", "Travels through all of the car's colors"}}};

    /** shipped in the APK's assets/presets; each mode's own is the one named after its key */
    static final String[] BUILT_IN = {"auto", "spectrum", "gentle", "kick", "album", "pulse", "beat", "speed", "power", "pedal", "efficiency", "nightdrive", "drivepulse", "solid", "alternate", "breathe", "rainbow", "christmas"};

    private Modes() { }

    static String key(Map<String, String> cfg) {
        String m = cfg.containsKey("mode") ? cfg.get("mode") : "beat";
        if (m.equals("pulse") && Store.num(cfg.get("pulse_color"), -1) == -2) return "drivepulse";
        return m;
    }

    static int placeOf(String key) {
        for (int p = DRIVING; p <= EFFECTS; p++)
            for (String[] r : TABLE[p]) if (r[0].equals(key)) return p;
        return MUSIC;
    }

    /** a place's modes as its mode bar lists them: Christmas only while it's offered (Season) */
    static String[][] listed(int place, boolean christmas) {
        String[][] all = TABLE[place];
        if (christmas || !all[all.length - 1][0].equals(Season.MODE)) return all;
        return java.util.Arrays.copyOf(all, all.length - 1);
    }

    private static String[] row(String key) {
        for (String[][] place : TABLE)
            for (String[] r : place) if (r[0].equals(key)) return r;
        return new String[] {key, key, ""};
    }

    static String name(String key) { return row(key)[1]; }

    static String about(String key, boolean fast) {
        if (!fast) for (String[] r : CALM) if (r[0].equals(key)) return r[1];
        return row(key)[2];
    }

    /** what a mode does while fast light changes are off, where that's different */
    private static final String[][] CALM = {
        {"auto", "Colors from the album art that change with each song and its big moments"},
        {"christmas", "Red, green, gold and snow white that change with your music, and slowly without it"},
        {"speed", "The color changes with your speed, in four steps"},
        {"nightdrive", "While music plays, your speed picks the color, in four steps"}};

    /** the modes that need fast light changes: without them the service leaves the owner's light on (mode_waits) */
    static boolean quick(String key) {
        for (String k : QUICK) if (k.equals(key)) return true;
        return false;
    }

    private static final String[] QUICK = {"spectrum", "pulse", "beat", "power", "pedal", "drivepulse", "alternate", "breathe", "rainbow"};

    static boolean isEffect(String key) { return placeOf(key) == EFFECTS; }

    /** the built-in preset a mode starts from the first time it is picked */
    static String ownPreset(String key) { return "b:" + key; }

    /** what a preset is called on its chip */
    static String presetName(String id) {
        String n = id.length() > 2 ? id.substring(2) : id;
        if (id.startsWith("c:")) return n;
        if (n.equals("spectrum")) return "Warm";
        if (n.equals("kick")) return "Kick Flash";
        if (n.equals("album")) return "Album Art";
        if (n.equals("pulse")) return "Soft Pulse";
        if (n.equals("beat")) return "Cinematic";
        if (n.equals("nightdrive")) return "Night Drive";
        if (n.equals("drivepulse")) return "Drive Mode Pulse";
        return n.isEmpty() ? n : Character.toUpperCase(n.charAt(0)) + n.substring(1);
    }
}
