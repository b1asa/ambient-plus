// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import android.content.Context;
import android.graphics.Bitmap;
import android.media.AudioManager;
import android.media.MediaMetadataEditor;
import android.media.RemoteController;
import android.os.Binder;
import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.SystemClock;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.PrintStream;

/**
 * The cover of whatever plays on the head unit itself (USB, Bluetooth, an app), when its player tells Android: the same
 * standard way a lock screen shows it (RemoteController). Nothing in any player is hooked or changed.
 *
 * ambientd starts this class with app_process as root, which Android lets listen, and only while a music mode uses album
 * art. It hands covers to NowPlayingProvider, like the hooks. Each line it prints goes to ambientd's log; none holds a
 * title, an artist or an album. It ends when its stdin closes (ambientd stopped it, or is gone), taking its cover back.
 */
public final class PlayerArt {
    /** asked for at this size: enough for the colours and the app's page */
    private static final int SIZE = 320;
    private static final String AUTHORITY = "ambientplus.nowplaying";

    private static final PrintStream OUT = System.out;
    private static final IBinder TOKEN = new Binder();
    private static Handler handler;
    private static PlayerCover cover;
    private static boolean toldPlayer;

    private PlayerArt() { }

    public static void main(String[] args) {
        try {
            Looper.prepareMainLooper();
            Class<?> at = Class.forName("android.app.ActivityThread");
            Object thread = at.getMethod("systemMain").invoke(null);
            Context context = (Context) at.getMethod("getSystemContext").invoke(thread);
            handler = new Handler(Looper.getMainLooper());
            cover = new PlayerCover(new PlayerCover.Out() {
                @Override
                public boolean send(byte[] jpeg) {
                    Bundle b = new Bundle();
                    b.putByteArray("art", jpeg);
                    return call("art", b);
                }

                @Override
                public boolean clear() {
                    return call("clear", new Bundle());
                }

                @Override
                public void log(String line) {
                    print(line);
                }
            });
            call("clear", new Bundle());                // one left by a helper that was killed
            RemoteController remote = new RemoteController(context, new News(), Looper.getMainLooper());
            remote.setArtworkConfiguration(SIZE, SIZE);
            AudioManager audio = (AudioManager) context.getSystemService(Context.AUDIO_SERVICE);
            if (!audio.registerRemoteController(remote)) {
                print("Android doesn't let us listen to its players");
                System.exit(3);
            }
            print("listening for the head unit's own players");
            endWithStdin();
            Looper.loop();
        } catch (Throwable t) {
            Throwable c = t.getCause() != null ? t.getCause() : t;
            StringBuilder where = new StringBuilder();
            StackTraceElement[] at = c.getStackTrace();
            for (int i = 0; i < at.length && i < 5; i++) where.append(i == 0 ? " at " : " < ").append(at[i]);
            print("can't listen to the head unit's players: " + c + where);
        }
        System.exit(3);
    }

    private static void endWithStdin() {
        Thread t = new Thread("stdin") {
            @Override
            public void run() {
                try {
                    while (System.in.read() >= 0) { }
                } catch (IOException e) {
                    // closed
                }
                handler.post(new Runnable() {
                    @Override
                    public void run() {
                        cover.end();
                        System.exit(0);
                    }
                });
            }
        };
        t.setDaemon(true);
        t.start();
    }

    private static final Runnable TICK = new Runnable() {
        @Override
        public void run() {
            long wait = cover.tick(SystemClock.elapsedRealtime());
            if (wait >= 0) handler.postDelayed(this, Math.max(wait, 50));
        }
    };

    private static void tickNow() {
        handler.removeCallbacks(TICK);
        handler.post(TICK);
    }

    private static final class News implements RemoteController.OnClientUpdateListener {
        @Override
        public void onClientChange(boolean clearing) {
            cover.player(SystemClock.elapsedRealtime());
            toldPlayer = false;
            tickNow();
        }

        @Override
        public void onClientPlaybackStateUpdate(int state) {
            cover.state(SystemClock.elapsedRealtime(), state);
            tickNow();
        }

        @Override
        public void onClientPlaybackStateUpdate(int state, long changedAt, long position, float speed) {
            onClientPlaybackStateUpdate(state);
        }

        @Override
        public void onClientTransportControlUpdate(int flags) { }

        @Override
        public void onClientMetadataUpdate(RemoteController.MetadataEditor song) {
            byte[] jpeg = null;
            try {
                Bitmap b = song.getBitmap(MediaMetadataEditor.BITMAP_KEY_ARTWORK, null);
                if (b != null && !b.isRecycled()) {
                    ByteArrayOutputStream o = new ByteArrayOutputStream();
                    if (b.compress(Bitmap.CompressFormat.JPEG, 90, o)) jpeg = o.toByteArray();
                }
            } catch (Throwable t) {
                jpeg = null;                            // no cover then; the next song may have one
            }
            if (!toldPlayer) {
                toldPlayer = true;
                print("a player tells Android its song, " + (jpeg != null ? "with" : "without") + " a cover");
            }
            cover.song(SystemClock.elapsedRealtime(), jpeg);
            tickNow();
        }
    }

    /** Our app's provider, as a program that isn't an app reaches one (as Android's own "content" command does). */
    private static boolean call(String method, Bundle extras) {
        extras.putString("source", ArtStore.PLAYER);
        try {
            Object am = Class.forName("android.app.ActivityManagerNative").getMethod("getDefault").invoke(null);
            Class<?> iam = Class.forName("android.app.IActivityManager");
            Object holder = iam.getMethod("getContentProviderExternal", String.class, int.class, IBinder.class)
                    .invoke(am, AUTHORITY, 0, TOKEN);
            if (holder == null) return false;
            try {
                Object provider = holder.getClass().getField("provider").get(holder);
                Bundle r = (Bundle) Class.forName("android.content.IContentProvider")
                        .getMethod("call", String.class, String.class, String.class, Bundle.class)
                        .invoke(provider, null, method, null, extras);
                return r != null && r.getBoolean("ok", false);
            } finally {
                iam.getMethod("removeContentProviderExternal", String.class, IBinder.class).invoke(am, AUTHORITY, TOKEN);
            }
        } catch (Throwable t) {
            return false;
        }
    }

    private static synchronized void print(String line) {
        OUT.println(line);
        OUT.flush();
    }
}
