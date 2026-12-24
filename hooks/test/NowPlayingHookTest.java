package ambientplus.hooks;

import android.content.ContentResolver;
import android.content.Context;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.SystemClock;
import com.tcc.iap2.Iap2NotiMsg;
import com.tcc.iap2.TestMsgs;
import hmgapi.hook.LoadedApp;
import hmgapi.hook.MethodHook;
import hmgapi.hook.ModContext;
import hmgapi.hook.Points;

import java.util.ArrayList;
import java.util.List;

/**
 * Off-car tests of the hook as DiPO would run it (AmbientPlusHooks, NowPlayingHook), on stand-ins for Android and
 * HMG-API (hooks/test/jvm): it never changes DiPO's call, does its work on its own thread, never lets anything escape
 * that thread, keeps its queue bounded, and follows the setting.
 */
public final class NowPlayingHookTest {
    static int checks, fails;

    static void check(String what, boolean ok) {
        checks++;
        if (!ok) { fails++; System.out.println("FAIL " + what); }
    }

    /** the app's provider, recorded */
    static final class App extends ContentResolver {
        final List<String> calls = new ArrayList<String>();
        boolean installed = true;
        RuntimeException fail;
        @Override
        public Bundle call(Uri uri, String method, String arg, Bundle extras) {
            if (!installed) throw new IllegalArgumentException("Unknown URI " + uri);
            if (fail != null) throw fail;
            check("every call names CarPlay as its source", "carplay".equals(extras.getString("source")));
            calls.add(method + (extras != null && extras.getByteArray("art") != null ? " " + extras.getByteArray("art").length : ""));
            Bundle r = new Bundle();
            r.putBoolean("ok", true);
            return r;
        }
    }

    static byte[] jpeg(int n, int seed) {
        byte[] b = new byte[n];
        for (int i = 0; i < n; i++) b[i] = (byte) (i * 7 + seed);
        b[0] = (byte) 0xff; b[1] = (byte) 0xd8; b[2] = (byte) 0xff;
        return b;
    }

    static Iap2NotiMsg cover(byte[] art) {
        Iap2NotiMsg m = TestMsgs.msg();
        Object g = TestMsgs.group(m);
        TestMsgs.add(g, 1, 5, new String[] { "Title" });
        TestMsgs.add(g, 26, 7, art);
        TestMsgs.add(TestMsgs.top(m), 0, 9, TestMsgs.groups(g));
        return m;
    }

    /** DiPO calls notify: the hook's before, as HMG-API would; checks DiPO's call is untouched */
    static void notify(MethodHook h, int what, Object msg) throws Throwable {
        Object[] args = { what, 0, 0, msg };
        Object[] was = args.clone();
        MethodHook.Param p = new MethodHook.Param(new Object(), args);
        h.before(p);
        boolean same = !p.resultSet;
        for (int i = 0; i < args.length; i++) same &= args[i] == was[i];
        check("DiPO's notify untouched (args, result)", same);
    }

    public static void main(String[] a) throws Throwable {
        ModContext mod = new ModContext();
        Context ctx = new Context();
        App app = new App();
        ctx.resolver = app;
        AmbientPlusHooks entry = new AmbientPlusHooks();

        // other apps: nothing
        entry.appLoaded(mod, new LoadedApp("com.android.launcher3", "com.android.launcher3", null, ctx));
        check("not in other apps", mod.hooks.isEmpty() && HandlerThread.made == 0);
        // a car whose map lacks the point: off, said once
        entry.appLoaded(mod, new LoadedApp(AmbientPlusHooks.DIPO, AmbientPlusHooks.DIPO, null, ctx));
        check("no point on this car: no hooks", mod.hooks.isEmpty() && mod.logs.get(mod.logs.size() - 1).contains("has no"));
        // DiPO's other processes: nothing
        Points.mapped.add(NowPlayingHook.NOTIFY);
        Points.mapped.add(NowPlayingHook.DISCONNECTED);
        entry.appLoaded(mod, new LoadedApp(AmbientPlusHooks.DIPO, AmbientPlusHooks.DIPO + ":remote", null, ctx));
        check("not in DiPO's other processes", mod.hooks.isEmpty());
        // DiPO: two hooks, one thread
        entry.appLoaded(mod, new LoadedApp(AmbientPlusHooks.DIPO, AmbientPlusHooks.DIPO, null, ctx));
        check("DiPO: hooks on the two points", mod.hooks.containsKey(NowPlayingHook.NOTIFY) && mod.hooks.containsKey(NowPlayingHook.DISCONNECTED)
                && mod.hooks.size() == 2);
        check("one thread of its own", HandlerThread.made == 1);
        entry.appLoaded(mod, new LoadedApp(AmbientPlusHooks.DIPO, AmbientPlusHooks.DIPO, null, ctx));
        check("loaded again: nothing more", mod.hooks.size() == 2 && HandlerThread.made == 1);
        MethodHook notify = mod.hooks.get(NowPlayingHook.NOTIFY), disc = mod.hooks.get(NowPlayingHook.DISCONNECTED);
        Handler h = Handler.last;

        // a cover: nothing on DiPO's thread, then sent from the hook's own
        notify(notify, 77, cover(jpeg(30000, 1)));
        check("DiPO's thread does no work", app.calls.isEmpty() && h.queue.size() == 1);
        check("nothing escapes", h.runAll() == null);
        check("cover sent to the app", app.calls.size() == 1 && app.calls.get(0).equals("art 30000"));
        notify(notify, 77, cover(jpeg(30000, 1)));
        h.runAll();
        check("the same cover: not again", app.calls.size() == 1);

        // odd calls from DiPO: no work, no exception
        MethodHook.Param odd = new MethodHook.Param(null, new Object[] { "x" });
        notify.before(odd);
        check("odd arguments: nothing queued", h.queue.isEmpty() && !odd.resultSet);
        notify(notify, 5, null);
        check("null message: nothing escapes", h.runAll() == null);
        notify(notify, 5, "not a message");
        check("a message of another class: nothing escapes", h.runAll() == null);

        // a fault inside the work (here: logging throws): caught on the thread, logged once
        mod.throwOnLog = mod.logs.size();
        notify(notify, 90, cover(jpeg(20000, 2)));   // a new kind: logged, and that log throws
        Throwable esc = h.runAll();
        check("a fault on the hook's thread is caught (DiPO's process lives)", esc == null);
        check("... and logged", mod.logs.get(mod.logs.size() - 1).startsWith("E album art: a notification failed"));
        // the app missing, or failing: nothing escapes
        app.installed = false;
        notify(notify, 77, cover(jpeg(25000, 3)));
        check("app not installed: nothing escapes", h.runAll() == null);
        app.installed = true;
        app.fail = new IllegalStateException("provider died");
        notify(notify, 77, cover(jpeg(25000, 3)));
        check("provider failing: nothing escapes", h.runAll() == null);
        app.fail = null;
        notify(notify, 77, cover(jpeg(25000, 3)));
        h.runAll();
        check("app back: cover sent", app.calls.get(app.calls.size() - 1).equals("art 25000"));

        // a stuck thread: at most MAX_PENDING wait, the rest dropped (logged once)
        int logs = mod.logs.size();
        for (int i = 0; i < ArtWorker.MAX_PENDING + 10; i++) notify(notify, 77, cover(jpeg(1000, 10 + i)));
        check("queue bounded", h.queue.size() == ArtWorker.MAX_PENDING);
        int dropLogs = 0;
        for (int i = logs; i < mod.logs.size(); i++) if (mod.logs.get(i).contains("behind")) dropLogs++;
        check("drop logged once", dropLogs == 1);
        h.runAll();
        check("pending back to 0", NowPlayingHook.worker.pending.get() == 0);

        // a session ends: the cover goes 10 s later, unless one comes again
        int before = app.calls.size();
        disc.before(new MethodHook.Param(null, new Object[] { 4 }));
        check("Bluetooth session (4): no clear", h.delayed.isEmpty());
        disc.before(new MethodHook.Param(null, new Object[] { 5 }));
        check("CarPlay channel (5) ended: clear waits", h.delayed.size() == 1 && app.calls.size() == before);
        notify(notify, 77, cover(jpeg(1000, 10 + ArtWorker.MAX_PENDING - 1)));   // the same cover as last
        h.runAll();
        check("a cover again: the clear is called off", h.delayed.isEmpty());
        disc.before(new MethodHook.Param(null, new Object[] { 1 }));
        SystemClock.now += NowPlayingHook.CLEAR_MS;
        check("USB (1) ended, nothing came: cleared", h.runDelayed() == null && app.calls.get(app.calls.size() - 1).equals("clear"));

        // the setting off: nothing is read, the cover is cleared at once
        notify(notify, 77, cover(jpeg(3000, 50)));
        h.runAll();
        mod.carplayArt = false;
        entry.onSettingsChanged(mod);
        h.runAll();
        check("setting off: cleared", app.calls.get(app.calls.size() - 1).equals("clear"));
        notify(notify, 77, cover(jpeg(3000, 51)));
        check("setting off: DiPO's notifications not even queued", h.queue.isEmpty());
        mod.carplayArt = true;
        entry.onSettingsChanged(mod);
        notify(notify, 77, cover(jpeg(3000, 51)));
        h.runAll();
        check("setting on again: works", app.calls.get(app.calls.size() - 1).equals("art 3000"));
        // the mod off: cleared; HMG-API's own guard passes its hooks straight through while off
        mod.on = false;
        entry.onEnabled(mod, false);
        h.runAll();
        check("mod off: cleared", app.calls.get(app.calls.size() - 1).equals("clear"));

        System.out.println("album art hook (as in DiPO) tests: " + checks + " checks, " + fails + " failed");
        System.exit(fails == 0 ? 0 : 1);
    }
}
