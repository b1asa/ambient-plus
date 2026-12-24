package ambientplus.app;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileReader;
import java.io.IOException;
import java.io.Reader;
import java.io.StringReader;
import java.util.ArrayList;
import java.util.List;

/**
 * What ambientd says about the playing song's album art (art_state in its public folder, Host.PUBLIC):
 * state=on|none|grey|failed|off, palette=ART n achromatic idx:share:rrggbb ..., info=<"title" by artist>, and in Auto,
 * auto=given idx:share ...: every colour Auto uses, the first `given` the cover's (or the owner's colour), the rest
 * added by Auto to go with them. A black-and-white cover is achromatic: the wheel's white is its own colour, and the one
 * or two after it were added to go with the white.
 * Plain Java (no Android), so test/ArtStateTest.java runs it on the Mac.
 */
final class ArtState {
    static final File FILE = new File(Host.PUBLIC, "art_state");

    final String state;
    final String info;
    final List<int[]> colours = new ArrayList<int[]>();   // {wheel index, share of the cover per mille[, 1 if added]}, main first
    final List<int[]> autoColours = new ArrayList<int[]>();   // Auto's: {wheel index, share, 1 if Auto added it}
    boolean achromatic;                                     // black, white or grey art (lit white where the wheel has one)

    private ArtState(String state, String info) {
        this.state = state;
        this.info = info;
    }

    static ArtState read(File f) {
        try {
            return parse(new FileReader(f));
        } catch (IOException e) {
            return new ArtState("none", "");
        }
    }

    /** the file as it is now, "" without one */
    static String text(File f) {
        StringBuilder b = new StringBuilder();
        try {
            FileReader r = new FileReader(f);
            try {
                char[] part = new char[1024];
                for (int n; (n = r.read(part)) > 0; ) b.append(part, 0, n);
            } finally {
                r.close();
            }
        } catch (IOException e) {
            return "";
        }
        return b.toString();
    }

    static ArtState parse(String text) {
        try {
            return parse(new StringReader(text));
        } catch (IOException e) {
            return new ArtState("none", "");
        }
    }

    private static ArtState parse(Reader in) throws IOException {
        String state = "none", info = "", palette = "", auto = "";
        BufferedReader r = new BufferedReader(in);
        try {
            String line;
            while ((line = r.readLine()) != null) {
                int eq = line.indexOf('=');
                if (eq <= 0) continue;
                String k = line.substring(0, eq), v = line.substring(eq + 1);
                if (k.equals("state")) state = v.trim();
                else if (k.equals("info")) info = v.trim();
                else if (k.equals("palette")) palette = v.trim();
                else if (k.equals("auto")) auto = v.trim();
            }
        } finally {
            r.close();
        }
        ArtState s = new ArtState(state, info);
        String[] parts = palette.split(" ");
        if (parts.length >= 3 && parts[0].equals("ART")) {
            s.achromatic = parts[2].equals("1");
            colours(parts, 3, s.colours, s.achromatic ? 1 : -1);
        }
        String[] a = auto.split(" ");
        try {
            if (a.length >= 2) colours(a, 1, s.autoColours, Integer.parseInt(a[0]));
        } catch (NumberFormatException ignored) {
            // no count: no Auto colours
        }
        return s;
    }

    /** idx:share[:rgb] entries from parts[from]; given >= 0: each also says whether it was added (past the first given) */
    private static void colours(String[] parts, int from, List<int[]> out, int given) {
        for (int i = from; i < parts.length && out.size() < 8; i++) {
            String[] f = parts[i].split(":");
            if (f.length < 2) continue;
            try {
                int idx = Integer.parseInt(f[0]), share = Integer.parseInt(f[1]);
                if (idx < 0 || idx >= 64 || share < 0 || share > 1000) continue;
                out.add(given < 0 ? new int[] {idx, share} : new int[] {idx, share, out.size() >= given ? 1 : 0});
            } catch (NumberFormatException ignored) {
                // not a colour: skipped
            }
        }
    }

    /** colours Auto added to go with the cover's (or the owner's) */
    int added() {
        int n = 0;
        for (int[] c : autoColours) n += c[2];
        return n;
    }

    /** colours to show: only while the daemon uses the cover */
    boolean showing() {
        return state.equals("on") && !colours.isEmpty();
    }

    /** ", plus 2 colors that go with ": nothing for none */
    private static String plus(int n) {
        return n == 0 ? "" : ", plus " + n + (n == 1 ? " color that goes" : " colors that go") + " with ";
    }

    private String white(int added) {
        return "This album art is black and white, so the light is white" + (added == 0 ? "" : plus(added) + "it");
    }

    String caption() {
        if (state.equals("on") && achromatic) return white(colours.size() - 1);
        if (state.equals("on")) return info.isEmpty() ? "From the album art" : "From " + info;
        if (state.equals("grey")) return "This album art is black, white or grey, so this mode's own colors are used";
        if (state.equals("failed")) return "This album art couldn't be read, so this mode's own colors are used";
        return "No album art yet: when a song with album art plays, its colors show here";
    }

    /** Auto's strip: the colours it uses, the added ones counted */
    String autoCaption() {
        int n = added();
        String plus = plus(n);
        if (state.equals("on") && achromatic) return white(n);
        if (state.equals("on")) return (info.isEmpty() ? "From the album art" : "From " + info) + (n == 0 ? "" : plus + "them");
        String own = n == 0 ? "your own ambient color" : "your own ambient color" + plus + "it";
        if (state.equals("grey")) return "This album art is black, white or grey: " + own;
        if (state.equals("failed")) return "This album art couldn't be read: " + own;
        return "No album art right now: " + own;
    }
}
