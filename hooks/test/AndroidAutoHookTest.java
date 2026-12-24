// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.hooks;

import android.content.ContentResolver;
import android.content.Context;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.SystemClock;
import hmgapi.hook.Bridge;
import hmgapi.hook.LoadedApp;
import hmgapi.hook.MethodHook;
import hmgapi.hook.ModContext;
import hmgapi.hook.Points;

import java.lang.reflect.Member;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.Enumeration;
import java.util.List;

/**
 * Off-car tests of the Android Auto hook as GPM would run it, on stand-ins for Android, HMG-API and the Android Auto
 * library: it takes only the song's method, never changes GPM's call, works on its own thread, tells a song without a
 * cover from a cover still on its way, follows the setting, and logs no title, artist or album.
 */
public final class AndroidAutoHookTest {
    static int checks, fails;
    static final String LIB = AaMetadata.PACKAGE;

    static void check(String what, boolean ok) {
        checks++;
        if (!ok) { fails++; System.out.println("FAIL " + what); }
    }

    static final class App extends ContentResolver {
        final List<String> calls = new ArrayList<String>();
        @Override
        public Bundle call(Uri uri, String method, String arg, Bundle extras) {
            check("every call names Android Auto as its source", "androidauto".equals(extras.getString("source")));
            calls.add(method + (extras.getByteArray("art") != null ? " " + extras.getByteArray("art").length : ""));
            Bundle r = new Bundle();
            r.putBoolean("ok", true);
            return r;
        }
        String last() { return calls.isEmpty() ? "" : calls.get(calls.size() - 1); }
    }

    /** a class loader with Dalvik's fields, as names() reads them */
    static final class Dex {
        final List<String> names;
        Dex(String... n) { names = Arrays.asList(n); }
        public Enumeration<String> entries() { return Collections.enumeration(names); }
    }
    static final class Element { final Dex dexFile; Element(Dex d) { dexFile = d; } }
    static final class PathList { final Element[] dexElements; PathList(Element... e) { dexElements = e; } }
    static class BaseLoader extends ClassLoader {
        final PathList pathList;
        BaseLoader(PathList p) { super(AndroidAutoHookTest.class.getClassLoader()); pathList = p; }
    }
    static final class AppLoader extends BaseLoader { AppLoader(PathList p) { super(p); } }

    static byte[] jpeg(int n, int seed) {
        byte[] b = new byte[n];
        for (int i = 0; i < n; i++) b[i] = (byte) (i * 7 + seed);
        b[0] = (byte) 0xff; b[1] = (byte) 0xd8; b[2] = (byte) 0xff;
        return b;
    }

    static MethodHook hook;

    static void song(String title, byte[] art) throws Throwable {
        Object[] args = { title, "Secret Artist", "Secret Album", art, "Secret List", 200, 0 };
        Object[] was = args.clone();
        MethodHook.Param p = new MethodHook.Param(new Object(), args);
        hook.before(p);
        check("GPM's call untouched", !p.resultSet && Arrays.equals(args, was));
    }

    public static void main(String[] a) throws Throwable {
        // the search
        List<String> all = Arrays.asList(LIB + "PhoneStatus", LIB + "MediaListenerImpl", LIB + "MediaPlaybackStatus$Listener",
                LIB + "NoSuchClass", LIB + "MediaPlaybackStatus");
        ClassLoader here = AndroidAutoHookTest.class.getClassLoader();
        AaMetadata.Search s = AaMetadata.search(here, all);
        check("the library's own entry is found", s.method != null && s.method.getName().equals("mediaPlaybackMetadataCallback") && s.fits == 1);
        s = AaMetadata.search(here, Arrays.asList(LIB + "MediaListenerImpl"));
        check("with no such entry, the one listener", s.method != null && s.method.getName().equals("onMediaMetadata"));
        s = AaMetadata.search(here, Arrays.asList(LIB + "PhoneStatus"));
        check("a caller's name and photo: never", s.method == null && s.fits == 0);
        s = AaMetadata.search(here, Arrays.asList(LIB + "MediaListenerImpl", LIB + "MediaListenerImpl"));
        check("two that fit: none used", s.method == null && s.fits == 2);
        s = AaMetadata.search(here, Arrays.asList("com.tcc.iap2.TestMsgs"));
        check("other packages aren't looked at", s.classes == 0);
        AppLoader cl = new AppLoader(new PathList(new Element(null), new Element(new Dex("com.other.App", LIB + "PhoneStatus")),
                new Element(new Dex(LIB + "MediaPlaybackStatus"))));
        check("class names read from the app's dex files", AaMetadata.names(cl).equals(Arrays.asList(LIB + "PhoneStatus", LIB + "MediaPlaybackStatus")));
        check("another kind of class loader: no names, no exception", AaMetadata.names(here).isEmpty());

        // a car whose library has nothing of the kind: off, and the log says what there was
        ModContext mod = new ModContext();
        Context ctx = new Context();
        App app = new App();
        ctx.resolver = app;
        AmbientPlusHooks entry = new AmbientPlusHooks();
        Points.mapped.add(AndroidAutoHook.DESTROYED);
        Points.mapped.add(AndroidAutoHook.DISCONNECTED);
        entry.appLoaded(mod, new LoadedApp(AmbientPlusHooks.GPM, AmbientPlusHooks.GPM,
                new AppLoader(new PathList(new Element(new Dex(LIB + "PhoneStatus")))), ctx));
        Handler h = Handler.last;
        check("GPM's start isn't held up: the search waits for the hook's thread", h.queue.size() == 1 && HandlerThread.made == 1);
        check("nothing escapes", h.runAll() == null);
        check("no method: nothing hooked, said once", Bridge.hooked.isEmpty() && mod.logs.size() == 1 && mod.logs.get(0).contains("off: 0 methods fit in the 1 classes"));
        check("CarPlay's hook isn't in GPM", NowPlayingHook.worker == null);

        // this car's
        AndroidAutoHook.listen(AaMetadata.names(cl), cl);
        check("one method hooked", Bridge.hooked.size() == 1);
        for (Member m : Bridge.hooked.keySet()) check("the song's", m.getName().equals("mediaPlaybackMetadataCallback"));
        check("both ends of a connection observed", mod.hooks.size() == 2);
        entry.appLoaded(mod, new LoadedApp(AmbientPlusHooks.GPM, AmbientPlusHooks.GPM, cl, ctx));
        check("loaded again: nothing more", HandlerThread.made == 1 && h.queue.isEmpty());
        hook = Bridge.hooked.values().iterator().next();

        song("Secret One", jpeg(30000, 1));
        check("GPM's thread does no work", app.calls.isEmpty() && h.queue.size() == 1);
        h.runAll();
        check("the cover goes to the app", app.calls.size() == 1 && app.last().equals("art 30000"));
        song("Secret One", jpeg(30000, 1));
        song("Secret One", null);
        h.runAll();
        check("the same song again, with or without its cover: nothing", app.calls.size() == 1 && h.delayed.isEmpty());

        song("Secret Two", null);
        h.runAll();
        check("a new song without a cover: waits", h.delayed.size() == 1 && app.calls.size() == 1);
        song("Secret Two", new byte[0]);
        h.runAll();
        check("told again: one wait only", h.delayed.size() == 1);
        song("Secret Two", jpeg(20000, 2));
        h.runAll();
        check("its cover came after all", h.delayed.isEmpty() && app.last().equals("art 20000"));
        song("Secret Three", null);
        h.runAll();
        SystemClock.now += AndroidAutoHook.NO_COVER_MS;
        h.runDelayed();
        check("none came: cleared", app.last().equals("clear"));
        song("Secret Four", new byte[] { 1, 2, 3 });
        h.runAll();
        check("not a picture: ignored", app.last().equals("clear") && h.delayed.isEmpty());

        song("Secret Five", jpeg(9000, 5));
        h.runAll();
        for (MethodHook end : mod.hooks.values()) end.before(new MethodHook.Param(null, new Object[] { 0, false, 0 }));
        check("the connection ended, told twice: one wait", h.delayed.size() == 1 && app.last().equals("art 9000"));
        song("Secret Five", jpeg(9000, 5));
        h.runAll();
        check("back at once: kept", h.delayed.isEmpty() && app.last().equals("art 9000"));
        mod.hooks.get(AndroidAutoHook.DESTROYED).before(new MethodHook.Param(null, new Object[0]));
        SystemClock.now += AndroidAutoHook.CLEAR_MS;
        h.runDelayed();
        check("gone: cleared", app.last().equals("clear"));

        for (int i = 0; i < ArtWorker.MAX_PENDING + 10; i++) song("Secret " + i, jpeg(1000, i));
        check("queue bounded", h.queue.size() == ArtWorker.MAX_PENDING);
        h.runAll();

        mod.androidAutoArt = false;
        entry.onSettingsChanged(mod);
        h.runAll();
        check("setting off: cleared", app.last().equals("clear"));
        song("Secret Six", jpeg(9000, 6));
        check("setting off: not even queued", h.queue.isEmpty());
        mod.androidAutoArt = true;
        mod.carplayArt = false;
        entry.onSettingsChanged(mod);
        song("Secret Six", jpeg(9000, 6));
        h.runAll();
        check("on again, whatever CarPlay's setting: works", app.last().equals("art 9000"));
        mod.on = false;
        entry.onEnabled(mod, false);
        h.runAll();
        check("Ambient+ off: cleared", app.last().equals("clear"));
        song("Secret Seven", jpeg(9000, 7));
        check("Ambient+ off: the hook does nothing, without HMG-API's guard", h.queue.isEmpty());
        check("the library's class was never started by the search", System.getProperty("ap.test.started") == null);
        for (String l : mod.logs) check("no title, artist or album in the log: " + l, !l.contains("Secret"));

        System.out.println("album art hook (as in Android Auto) tests: " + checks + " checks, " + fails + " failed");
        System.exit(fails == 0 ? 0 : 1);
    }
}
