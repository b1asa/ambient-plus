// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.hooks;

import java.lang.reflect.Method;
import java.util.List;

import hmgapi.hook.Bridge;
import hmgapi.hook.LoadedApp;
import hmgapi.hook.MethodHook;
import hmgapi.hook.ModContext;
import hmgapi.hook.Points;

/**
 * Album art from Android Auto, in GPM (the car's Android Auto app), wired and wireless.
 *
 * - The library's song-info method (AaMetadata finds it) is only listened to: the hook hands its arguments to its own
 *   thread (ambientplus-art) and GPM's returns at once. Nothing is changed. It isn't an HMG-API hook point, so
 *   HMG-API's own guard doesn't cover it: on() is checked here, and this code never writes to the call.
 * - A song without a cover clears the last one NO_COVER_MS later: the phone may send the texts first, then the cover.
 * - gpm.receiver.destroy and gpm.receiver_service.disconnected, observe: the connection ended; the cover goes CLEAR_MS
 *   later, unless one came again meanwhile (a reconnect).
 * - The "androidauto_art" setting (on by default) turns it off at once; so does turning Ambient+ off.
 * No song title, artist or album is kept, passed on or logged.
 */
final class AndroidAutoHook {
    private AndroidAutoHook() {}

    static final String DESTROYED = "gpm.receiver.destroy", DISCONNECTED = "gpm.receiver_service.disconnected";
    static final long CLEAR_MS = 10000, NO_COVER_MS = 5000;
    static final String TAG = "album art (Android Auto)";

    static ArtWorker worker;
    static ArtRelay relay;
    static Runnable clearLater, noCover;
    /** the song (a hash of its texts) the cover came with, and the one waited for without a cover */
    private static int song, waiting;
    private static boolean saidCover, saidNone;

    static boolean on() {
        ArtWorker w = worker;
        return w != null && w.mod.enabled() && w.mod.settingBoolean("androidauto_art", true);
    }

    static void install(final ModContext m, final LoadedApp app) {
        if (worker != null) {   // once per process
            worker.mod = m;
            return;
        }
        if (app.context == null) {
            m.log(TAG + ": the Android Auto app has no context: off");
            return;
        }
        worker = new ArtWorker(m, "ambientplus-art", TAG);
        relay = new ArtRelay(new ArtProvider(m, app.context, "androidauto", TAG));
        clearLater = clears("the phone's connection ended");
        noCover = clears("this song has no cover");
        MethodHook ended = new MethodHook() {
            @Override
            protected void beforeHookedMethod(Param p) {
                worker.later(clearLater, CLEAR_MS);
            }
        };
        if (Points.has(DESTROYED)) m.hook(app.classLoader, DESTROYED, ended);
        if (Points.has(DISCONNECTED)) m.hook(app.classLoader, DISCONNECTED, ended);
        worker.post("looking for the song information", new Runnable() {   // off GPM's main thread: it is starting up
            @Override
            public void run() {
                listen(AaMetadata.names(app.classLoader), app.classLoader);
            }
        });
    }

    /** on the hook's thread: finds the method among these classes and listens to it */
    static void listen(List<String> names, ClassLoader cl) {
        ModContext m = worker.mod;
        AaMetadata.Search s = AaMetadata.search(cl, names);
        Method found = s.method;
        if (found == null) {
            m.log(TAG + ": off: " + s.fits + " methods fit in the " + s.classes + " classes of this car's Android Auto library"
                    + (s.near.isEmpty() ? "; it has nothing about media" : "; about media it has " + s.near));
            return;
        }
        Bridge.hookMethod(found, new MethodHook() {
            @Override
            protected void beforeHookedMethod(Param p) {
                if (!on()) return;
                final Object[] a = p.args.clone();
                worker.offer("a song", new Runnable() {
                    @Override
                    public void run() {
                        if (on()) song(a);
                    }
                });
            }
        });
        m.log(TAG + ": listening to " + AaMetadata.shape(found.getDeclaringClass(), found) + (on() ? "" : " (off in settings)"));
    }

    private static void song(Object[] a) {
        byte[] art = null;
        int key = 7;
        for (Object o : a) {
            if (o instanceof byte[] && art == null) art = (byte[]) o;
            else if (o instanceof String) key = key * 31 + o.hashCode();
        }
        if (art != null && art.length >= ArtScan.MIN_IMAGE && ArtScan.imageKind(art) != null) {
            if (!saidCover) {
                saidCover = true;
                worker.mod.log(TAG + ": the phone sends covers");
            }
            song = key;
            waiting = 0;
            worker.cancel(noCover);
            worker.cancel(clearLater);
            relay.cover(art, "the song information");
            return;
        }
        if (!saidNone) {
            saidNone = true;
            worker.mod.log(TAG + ": a song came without a cover ("
                    + (art == null || art.length == 0 ? "none" : art.length + " bytes, not a JPEG or PNG") + ")");
        }
        if (relay.haveArt && key != song && key != waiting) {
            waiting = key;
            worker.later(noCover, NO_COVER_MS);
        }
    }

    static void settingsChanged(ModContext m) {
        if (worker == null) return;
        worker.mod = m;
        if (!on()) stopped("album art from Android Auto turned off");
    }

    static void stopped(String why) {
        if (worker != null) worker.handler.post(clears(why));
    }

    private static Runnable clears(final String why) {
        return worker.safe("clear", new Runnable() {
            @Override
            public void run() {
                waiting = 0;
                relay.clear(why);
            }
        });
    }
}
