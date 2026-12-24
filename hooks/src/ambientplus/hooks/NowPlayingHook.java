package ambientplus.hooks;

import hmgapi.hook.LoadedApp;
import hmgapi.hook.MethodHook;
import hmgapi.hook.ModContext;
import hmgapi.hook.Points;

/**
 * Album art from CarPlay, in DiPO (the car's CarPlay app), which gets the phone's Now Playing over iAP2: on USB
 * CarPlay by itself, on wireless CarPlay when the wireless CarPlay mod asks again ("now_playing"). The car shows the
 * cover in its split screen; how it arrives in DiPO isn't documented, so this looks in every iAP2 notification
 * (ArtScan) and passes on what it finds (ArtRelay).
 *
 * - dipo.iap2_listener.notify, observe: the notification is only read, and only handed to this hook's own thread
 *   (ambientplus-art): DiPO's thread returns at once. Its arguments and result are never touched; HMG-API undoes any
 *   change an observe hook makes, and catches anything it throws (DiPO's method still runs).
 * - dipo.iap2_listener.disconnected, observe: a phone's session ended (1 USB, 5 the wireless CarPlay channel): the
 *   cover goes CLEAR_MS later, unless one came again meanwhile.
 * - The cover goes to the Ambient+ app through its content provider (ArtProvider); the app keeps it where ambientd
 *   looks (files/nowplaying/art).
 * - The "carplay_art" setting (on by default) turns it off at once; so does turning Ambient+ off.
 */
final class NowPlayingHook {
    private NowPlayingHook() {}

    static final String NOTIFY = "dipo.iap2_listener.notify", DISCONNECTED = "dipo.iap2_listener.disconnected";
    static final String TAG = "album art";
    static final long CLEAR_MS = 10000;   // the wireless mod's re-attach and Now Playing restart take a few seconds
    /** the sessions that carry Now Playing (as the wireless mod numbers them): 1 USB, 5 the CarPlay channel */
    static final int SESSION_USB = 1, SESSION_CARPLAY = 5;

    static ArtWorker worker;
    static ArtRelay relay;
    static Runnable clearLater;

    static boolean on() {
        ArtWorker w = worker;
        return w != null && w.mod.enabled() && w.mod.settingBoolean("carplay_art", true);
    }

    static void install(final ModContext m, LoadedApp app) {
        if (worker != null) {   // once per process
            worker.mod = m;
            return;
        }
        if (app.context == null) {
            m.log(TAG + ": DiPO has no context: off");
            return;
        }
        if (!Points.has(NOTIFY)) {
            m.log(TAG + ": this car's map has no " + NOTIFY + ": off");
            return;
        }
        worker = new ArtWorker(m, "ambientplus-art", TAG);
        relay = new ArtRelay(new ArtProvider(m, app.context, "carplay", TAG));
        clearLater = clears("the phone's session ended");
        m.hook(app.classLoader, NOTIFY, new MethodHook() {
            @Override
            protected void beforeHookedMethod(Param p) {
                if (!on()) return;
                final Object[] a = p.args;
                if (a.length < 4 || !(a[0] instanceof Integer) || !(a[1] instanceof Integer) || !(a[2] instanceof Integer)) return;
                final int what = (Integer) a[0], a1 = (Integer) a[1], a2 = (Integer) a[2];
                final Object msg = a[3];
                worker.offer("a notification", new Runnable() {
                    @Override
                    public void run() {
                        if (on() && relay.notified(what, a1, a2, msg)) worker.cancel(clearLater);
                    }
                });
            }
        });
        if (Points.has(DISCONNECTED)) {
            m.hook(app.classLoader, DISCONNECTED, new MethodHook() {
                @Override
                protected void beforeHookedMethod(Param p) {
                    if (p.args.length < 1 || !(p.args[0] instanceof Integer)) return;
                    int c = (Integer) p.args[0];
                    if (c == SESSION_USB || c == SESSION_CARPLAY) worker.later(clearLater, CLEAR_MS);
                }
            });
        }
        m.log(TAG + ": listening for CarPlay's Now Playing in DiPO" + (on() ? "" : " (off in settings)"));
    }

    static void settingsChanged(ModContext m) {
        if (worker == null) return;
        worker.mod = m;
        if (!on()) stopped("album art from CarPlay turned off");
    }

    static void stopped(String why) {
        if (worker != null) worker.handler.post(clears(why));
    }

    private static Runnable clears(final String why) {
        return worker.safe("clear", new Runnable() {
            @Override
            public void run() {
                relay.clear(why);
            }
        });
    }
}
