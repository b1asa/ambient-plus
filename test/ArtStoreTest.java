package ambientplus.app;

import java.io.File;
import java.nio.file.Files;
import java.util.Arrays;

/** Off-car tests of ArtStore: the cover the app keeps for ambientd, from CarPlay, Android Auto and other players. */
public final class ArtStoreTest {
    static int checks, fails;

    static void check(String what, boolean ok) {
        checks++;
        if (!ok) { fails++; System.out.println("FAIL " + what); }
    }

    static byte[] jpeg(int n) {
        byte[] b = new byte[n];
        b[0] = (byte) 0xff; b[1] = (byte) 0xd8; b[2] = (byte) 0xff;
        for (int i = 3; i < n; i++) b[i] = (byte) i;
        return b;
    }

    static File art, info;

    /** the cover ambientd sees: its size and source, or "none" */
    static String shown() throws Exception {
        if (!art.exists()) return info.exists() ? "info without art" : "none";
        return art.length() + " " + new String(Files.readAllBytes(info.toPath())).trim();
    }

    public static void main(String[] a) throws Exception {
        File dir = new File(Files.createTempDirectory("ap-artstore").toFile(), "nowplaying");
        final boolean[] same = {false};
        final int[] looks = {0};
        ArtStore s = new ArtStore(dir, new ArtStore.Look() {
            @Override
            public boolean same(byte[] x, byte[] y) { looks[0]++; return same[0]; }
        });
        art = new File(dir, "art");
        info = new File(dir, "info");
        check("a JPEG kept (folder made)", s.put(jpeg(5000), "carplay") && art.length() == 5000);
        check("info says where from", new String(Files.readAllBytes(info.toPath())).equals("source=carplay\n"));
        check("replaced whole", s.put(jpeg(3000), "carplay") && shown().equals("3000 source=carplay"));
        check("not an image: refused", !s.put(new byte[5000], "carplay") && shown().equals("3000 source=carplay"));
        check("too small: refused", !s.put(jpeg(ArtStore.MIN - 1), "carplay"));
        check("too big: refused", !s.put(jpeg(ArtStore.MAX + 1), "carplay") && shown().equals("3000 source=carplay"));
        check("null: refused", !s.put(null, "carplay"));
        check("a source it doesn't know: refused", !s.put(jpeg(2000), "../Car\nPlay") && !s.put(jpeg(2000), null) && !s.clear("other"));
        check("one source: never compared", looks[0] == 0);
        for (String f : dir.list()) check("no temporary files left: " + f, !f.endsWith(".tmp"));

        // CarPlay is paused, a USB song plays, then stops
        check("another player: its cover shows", s.put(jpeg(4000), "player") && shown().equals("4000 source=player") && looks[0] == 1);
        check("it stops: CarPlay's comes back", s.clear("player") && shown().equals("3000 source=carplay"));
        check("... whole", Arrays.equals(Files.readAllBytes(art.toPath()), jpeg(3000)));
        check("the player clears again: nothing changes", s.clear("player") && shown().equals("3000 source=carplay"));

        // the newest cover shows; the phone goes while the player still plays
        s.put(jpeg(4000), "player");
        check("a new cover from the phone shows", s.put(jpeg(3100), "carplay") && shown().equals("3100 source=carplay"));
        check("the phone goes: the player's comes back", s.clear("carplay") && shown().equals("4000 source=player"));
        check("both gone: none", s.clear("player") && shown().equals("none"));

        // the same picture told twice (the phone link's app also tells Android its song)
        s.put(jpeg(3000), "carplay");
        same[0] = true;
        long t = art.lastModified();
        check("the same picture: nothing changes", s.put(jpeg(2500), "player") && shown().equals("3000 source=carplay") && art.lastModified() == t);
        check("the phone goes: the player's copy shows", s.clear("carplay") && shown().equals("2500 source=player"));
        same[0] = false;
        s.clear("player");

        // from one phone link to the other
        s.put(jpeg(3000), "carplay");
        s.put(jpeg(3500), "androidauto");
        check("Android Auto after CarPlay", shown().equals("3500 source=androidauto"));
        check("CarPlay's late goodbye doesn't take Android Auto's cover", s.clear("carplay") && shown().equals("3500 source=androidauto"));
        s.put(jpeg(4000), "player");
        s.clear("player");
        check("... nor the copy kept of it", shown().equals("3500 source=androidauto"));
        check("Android Auto goes: none (CarPlay's is long over)", s.clear("androidauto") && shown().equals("none"));

        // the cover an earlier Ambient+ left: art and info only
        Files.write(art.toPath(), jpeg(3000));
        Files.write(info.toPath(), "source=carplay\n".getBytes());
        check("left by an earlier version: cleared like any other", s.clear("carplay") && shown().equals("none"));
        check("clearing nothing is fine", s.clear("carplay") && s.clear("player") && dir.list().length == 0);
        dir.delete();
        dir.getParentFile().delete();
        System.out.println("art store tests: " + checks + " checks, " + fails + " failed");
        System.exit(fails == 0 ? 0 : 1);
    }
}
