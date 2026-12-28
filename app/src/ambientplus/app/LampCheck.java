// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import java.util.LinkedHashMap;
import java.util.Map;

/**
 * What the lamp check found, from the daemon's result file (key=value lines) and the owner's answers ("yes", "no",
 * or null when not asked): a verdict, and a short plain-text summary for the QR code. Nothing is sent anywhere; the
 * summary leaves the car only if the owner scans the code. Plain Java, tested on the Mac.
 */
final class LampCheck {
    static final int SHARE_MAX = 650;

    final String kind, heading, detail;
    private final Map<String, String> r;
    private final String sawColour, sawBrightness;

    LampCheck(Map<String, String> result, String sawColour, String sawBrightness) {
        r = result;
        this.sawColour = sawColour;
        this.sawBrightness = sawBrightness;
        String restore = "1".equals(r.get("restored")) ? "" : "\n\nThe lamp didn't confirm that your own color came "
                + "back. If it looks wrong, set it again in Settings > Vehicle > Lights > Ambient light.";
        if (!r.containsKey("stage")) {
            kind = "no service";
            heading = "The Ambient+ service didn't answer";
            detail = "Nothing was tested. Check that Ambient+ is turned on in " + Host.NAME + ", restart the head "
                    + "unit, and try again.";
        } else if ("missing".equals(r.get("svc"))) {
            kind = "no lamp service";
            heading = "This head unit has no lamp service";
            detail = "The service Ambient+ uses to control the light doesn't exist on this head unit, so support for "
                    + "this car has to be added." + restore;
        } else if ("yes".equals(sawColour) && "yes".equals(sawBrightness)) {
            kind = "lamp ok";
            heading = "The lights work with Ambient+";
            String other = otherWheel();
            String peak = get("peak");
            String audio = peak.equals("none") || peak.equals("?")
                    ? "The light responds. No music has reached Ambient+ since the head unit started: play some music "
                      + "and run this again if the lights don't follow it."
                    : "The light responds. The loudest music heard was " + peak + " dB, and anything below "
                      + get("silence") + " dB counts as silence. If the lights still don't follow the music, send this "
                      + "report.";
            detail = (other == null ? "" : "This car takes " + make(other) + "'s colors, not " + make(get("wheel"))
                    + "'s. Ambient+ uses them from now on.\n\n") + audio + lower() + missing() + restore;
        } else {
            boolean colourSeen = "yes".equals(sawColour), brightSeen = "yes".equals(sawBrightness);
            String what = !colourSeen && !brightSeen ? "color and brightness" : !colourSeen ? "color" : "brightness";
            kind = what + " not changing";
            heading = "The " + what + " didn't change";
            String why;
            if ("0".equals(r.get("reply"))) {
                why = "The lamp never answered, so Ambient+ can't tell what it did. This car may control its light "
                        + "another way.";
            } else if ((!colourSeen && all(get("c"))) || (!brightSeen && all(get("b")))) {
                why = "The car reported the change, but you didn't see it. The light itself may be set differently, "
                        + "or this car may use another control.";
            } else {
                StringBuilder b = new StringBuilder();
                if (!colourSeen && get("c").startsWith("0/"))
                    b.append(all(get("c2")) ? "The lamp ignored " + make(get("wheel")) + "'s colors and reported "
                            + make(get("wheel2")) + "'s, but you didn't see them."
                            : get("c2").startsWith("0/") ? "The lamp ignored both Kia's and Hyundai's colors; this car "
                            + "may use different factory colors."
                            : "The lamp ignored the test colors; this car may use different factory colors.");
                if (!brightSeen && !all(get("b")))
                    b.append(b.length() > 0 ? " " : "").append("The lamp didn't take the test brightness levels.");
                why = b.length() > 0 ? b.toString() : "The lamp took only some of the test values.";
            }
            detail = why + lower() + restore;
        }
    }

    /** the wheel to use from now on: the lamp refused every color of the one in use, took all of this, and it was seen */
    String otherWheel() {
        String w = get("wheel2");
        return "yes".equals(sawColour) && get("c").startsWith("0/") && all(get("c2"))
                && (w.equals("kia") || w.equals("hyundai")) ? w : null;
    }

    private static String make(String wheel) {
        return wheel.equals("hyundai") ? "Hyundai" : wheel.equals("kia") ? "Kia" : "the first make";
    }

    /** the modes this car gave no reading for; nothing when the service is too old to say */
    private String missing() {
        String what = "", modes = "";
        String[][] all = {{"speed", "none", "its speed", "Speed and Night Drive"}, {"pedal", "none", "its accelerator pedal", "Pedal"},
                {"ev", "0/", "its electric motors", "Power and Efficiency"}};
        for (String[] a : all) {
            if (!get(a[0]).startsWith(a[1])) continue;
            what += (what.isEmpty() ? "" : " or ") + a[2];
            modes += (modes.isEmpty() ? "" : ", and ") + a[3];
        }
        return what.isEmpty() ? "" : "\n\nThe car gave no reading for " + what + ", so " + modes + " may not work here.";
    }

    /** cars with a second light, low in the doors: that it didn't take the colors, though the lamp did */
    private String lower() {
        if (!r.containsKey("lc") || all(get("lc"))) return "";
        return "\n\nThe lower door lights " + (get("lc").startsWith("0/") ? "didn't take the test colors."
                : "took only some of the test colors.") + " Please send this report.";
    }

    /** a reading for the summary: "none" without the reason, which the full report holds */
    private String brief(String key) {
        String v = get(key);
        int more = v.indexOf(" (");
        return more > 0 ? v.substring(0, more) : v;
    }

    static Map<String, String> parse(String text) {
        Map<String, String> m = new LinkedHashMap<String, String>();
        if (text == null) return m;
        for (String line : text.split("\n")) {
            int eq = line.indexOf('=');
            if (eq > 0) m.put(line.substring(0, eq), line.substring(eq + 1).trim());
        }
        return m;
    }

    private String get(String key) {
        String v = r.get(key);
        return v == null ? "?" : v;
    }

    /** "taken/sent" with both the same */
    private static boolean all(String counts) {
        String[] p = counts.split("/");
        return p.length == 2 && p[0].equals(p[1]);
    }

    private static String answer(String a) {
        return a == null ? "?" : a;
    }

    String summary() {
        return "AP " + get("v") + (Host.NEMESIS ? " NEM " + get("nem") : " HMG " + get("hmg")) + "\n"
                + get("product") + "\n"
                + "saw colour " + answer(sawColour) + " brightness " + answer(sawBrightness) + "\n"
                + "lamp svc " + get("svc") + " reply " + get("reply") + " c " + get("c") + (r.containsKey("lc") ? " lc " + get("lc") : "") + " b " + get("b")
                + " restored " + get("restored") + "\n"
                + "user " + get("user") + " dim " + get("dim") + " dm " + get("dm") + " usm " + get("usm") + "\n"
                + "mode " + get("mode") + " on " + get("enabled") + " range " + get("range") + "\n"
                + "audio loop " + get("loop") + " rate " + get("rate") + " songs " + get("songs") + " peak "
                + get("peak") + " sent " + get("sent") + " chk " + get("chk") + "\n"
                + "wheel " + get("wheel") + (r.containsKey("c2") ? " c2 " + get("c2") : "") + " speed " + brief("speed")
                + " park " + brief("park") + (r.containsKey("pedal") ? " pedal " + brief("pedal") : "") + " ev " + get("ev") + " play " + get("play") + "\n"
                + (r.containsKey("limit") ? "limit " + brief("limit") + "\n" : "")
                + "mods " + get("mods");
    }

    String title() {
        String product = get("product");
        int dot = product.indexOf('.');
        return dot > 0 ? kind + " on " + product.substring(0, dot) : kind;
    }

    /** what the QR code holds: the title and the summary, shortened line by line to fit a phone's camera */
    String shareText() {
        String s = title() + "\n" + summary();
        while (s.length() > SHARE_MAX && s.lastIndexOf('\n') > 0) s = s.substring(0, s.lastIndexOf('\n'));
        return s;
    }
}
