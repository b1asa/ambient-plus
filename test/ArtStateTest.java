package ambientplus.app;

/** Off-car test of ArtState (the app's reading of ambientd's art_state). ./build.sh test runs it. */
public class ArtStateTest {
    static int fails;

    static void check(boolean ok, String what) {
        if (!ok) { fails++; System.out.println("FAIL: " + what); }
    }

    public static void main(String[] a) {
        ArtState s = ArtState.parse("state=on\npalette=ART 2 0 1:703:1e3cdc 28:297:fa8c14\ninfo=\"Song\" by Band (carplay)\n");
        check(s.showing(), "on with colours shows");
        check(s.colours.size() == 2 && s.colours.get(0)[0] == 1 && s.colours.get(0)[1] == 703 && s.colours.get(1)[0] == 28, "two colours, main first");
        check(s.caption().equals("From \"Song\" by Band (carplay)"), "caption: " + s.caption());

        s = ArtState.parse("state=on\npalette=ART 1 0 5:1000:ffffff\ninfo=\n");
        check(s.caption().equals("From the album art"), "no info: " + s.caption());

        s = ArtState.parse("state=grey\npalette=ART 0 1\ninfo=\n");
        check(!s.showing() && s.caption().contains("black, white or grey"), "grey");
        s = ArtState.parse("state=failed\npalette=ART 0 0\ninfo=\n");
        check(!s.showing() && s.caption().contains("couldn't be read"), "failed");
        s = ArtState.parse("");
        check(!s.showing() && s.state.equals("none") && s.caption().startsWith("No album art yet"), "empty file");
        s = ArtState.read(new java.io.File("/nonexistent/art_state"));
        check(!s.showing() && s.state.equals("none"), "missing file");

        // whatever is in the file, only sane colours come out
        s = ArtState.parse("state=on\npalette=ART 9 0 64:100:000000 -1:5:000000 x:y:z 3 7:2000:000000 2:-5:000000 9:500:00ff00\n");
        check(s.colours.size() == 1 && s.colours.get(0)[0] == 9, "bad entries skipped: " + s.colours.size());
        StringBuilder many = new StringBuilder("state=on\npalette=ART 20 0");
        for (int i = 0; i < 20; i++) many.append(' ').append(i).append(":50:000000");
        check(ArtState.parse(many.toString()).colours.size() == 8, "at most 8 colours");
        check(!ArtState.parse("state=on\npalette=NOPE 1 0 3:100:000000\n").showing(), "not an ART line");

        // a black-and-white cover: white and what goes with it, and said so
        s = ArtState.parse("state=on\npalette=ART 3 1 35:600:9f9f9f 61:250:0a78f0 9:150:7814f0\ninfo=\"Mono\" by Band\nauto=1 35:600 61:250 9:150\n");
        check(s.showing() && s.achromatic && s.colours.size() == 3 && s.colours.get(0)[2] == 0 && s.colours.get(1)[2] == 1 && s.colours.get(2)[2] == 1,
              "black and white: white its own, two added");
        check(s.caption().equals("This album art is black and white, so the light is white, plus 2 colors that go with it"), "black and white with two: " + s.caption());
        check(s.added() == 2 && s.autoCaption().equals(s.caption()), "the same in Auto: " + s.autoCaption());
        // white alone (at most one colour asked for)
        s = ArtState.parse("state=on\npalette=ART 1 1 35:1000:9f9f9f\ninfo=\"Mono\" by Band\nauto=1 35:1000\n");
        check(s.showing() && s.achromatic && s.colours.size() == 1 && s.colours.get(0)[0] == 35, "black and white: lit white");
        check(s.caption().equals("This album art is black and white, so the light is white"), "black and white caption: " + s.caption());
        check(s.autoColours.size() == 1 && s.added() == 0 && s.autoCaption().equals(s.caption()), "black and white in Auto: " + s.autoCaption());

        // Auto's colours: the cover's two, then two it added, and the caption counts them
        s = ArtState.parse("state=on\npalette=ART 2 0 1:703:1e3cdc 28:297:fa8c14\ninfo=\"Song\" by Band\nauto=2 1:703 28:297 5:149 40:149\n");
        check(!s.achromatic && s.autoColours.size() == 4 && s.added() == 2, "Auto's four colours: " + s.autoColours.size() + ", added " + s.added());
        check(s.autoColours.get(0)[2] == 0 && s.autoColours.get(1)[2] == 0 && s.autoColours.get(2)[2] == 1 && s.autoColours.get(3)[0] == 40,
              "the cover's first, then the added");
        check(s.autoCaption().equals("From \"Song\" by Band, plus 2 colors that go with them"), "Auto caption: " + s.autoCaption());
        check(s.caption().equals("From \"Song\" by Band"), "the other modes' caption is unchanged: " + s.caption());
        s = ArtState.parse("state=on\npalette=ART 1 0 28:1000:fa8c14\ninfo=\nauto=1 28:600 25:200 31:200\n");
        check(s.autoCaption().equals("From the album art, plus 2 colors that go with them"), "one colour: " + s.autoCaption());
        // no cover: your own colour and its companions; the owner's white alone
        s = ArtState.parse("state=none\npalette=ART 0 0\ninfo=\nauto=1 22:450 18:180 26:180 54:180\n");
        check(!s.showing() && s.autoColours.size() == 4, "own colours shown in Auto");
        check(s.autoCaption().equals("No album art right now: your own ambient color, plus 3 colors that go with it"), "own: " + s.autoCaption());
        s = ArtState.parse("state=grey\npalette=ART 0 1\ninfo=\nauto=1 22:450 18:180\n");
        check(s.autoCaption().equals("This album art is black, white or grey: your own ambient color, plus 1 color that goes with it"),
              "grey on a wheel with no white: " + s.autoCaption());
        s = ArtState.parse("state=none\npalette=ART 0 0\ninfo=\nauto=1 35:1000\n");
        check(s.autoCaption().equals("No album art right now: your own ambient color"), "own white: " + s.autoCaption());
        // an older daemon, or outside Auto: no auto line, nothing from it; nonsense in it is dropped
        check(ArtState.parse("state=on\npalette=ART 1 0 5:1000:ffffff\ninfo=\n").autoColours.isEmpty(), "no auto line");
        check(ArtState.parse("state=on\nauto=\n").autoColours.isEmpty(), "empty auto line");
        check(ArtState.parse("state=on\nauto=x 1:2\n").autoColours.isEmpty(), "auto line without a count");
        s = ArtState.parse("state=on\nauto=1 99:5 3:100 4:-2 5:50\n");
        check(s.autoColours.size() == 2 && s.autoColours.get(0)[0] == 3 && s.autoColours.get(1)[2] == 1, "bad Auto entries skipped");

        System.out.println(fails == 0 ? "art state tests passed" : "art state tests: " + fails + " failed");
        if (fails != 0) System.exit(1);
    }
}
