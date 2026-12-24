// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import android.app.Service;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.IBinder;
import android.os.Process;
import android.os.SystemClock;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;

/**
 * On NEMESIS: the covers of CarPlay and Android Auto. The car's two apps for them announce each song to the whole head
 * unit (a broadcast, for the car's own home screen), its cover with it. This only listens: nothing in either app is
 * hooked, changed or asked, and only what a system app or root sends is taken.
 *
 * It's part of the app because Android gives broadcasts only to apps, not to a helper such as LampBridge. ambientd has it
 * started, and asks again every minute while a music mode takes its colours from covers (src/players.c); LEASE after the
 * last time it ends by itself. No other app can start it. All its work is on a thread of its own, away from the screen's,
 * and nothing that goes wrong here may end the app.
 */
public final class PhoneArt extends Service {
    static final long LEASE = 5 * 60000;

    private static final String CARPLAY = "com.hkmc.dipoaudio.widgetupdate";
    private static final String CARPLAY_LINK = "com.hkmc.dipoaudio.dealermodeupdate";
    private static final String CARPLAY_WIRELESS_GONE = "android.intent.action.telechips.carplay.over.wireless.disconnected";
    private static final String ANDROID_AUTO = "com.hkmc.gpmaudio.widgetupdate";
    private static final String ANDROID_AUTO_GONE = "com.telechips.android.gpm.finish";
    /** held by system apps only, and root needs none */
    private static final String FROM_SYSTEM = "android.permission.DEVICE_POWER";
    /** next to the covers, what this has to say, for ambientd's report: a few lines, never a title, an artist or an album */
    private static final String NOTES = "heard";
    private static final int NOTE_LINES = 60;

    private HandlerThread thread;
    private Handler handler;
    private Link carplay, androidAuto;
    private int notes;
    private boolean odd, listening;

    private final BroadcastReceiver ear = new BroadcastReceiver() {
        @Override
        public void onReceive(Context c, Intent i) {
            try {
                heard(i);
            } catch (Throwable t) {
                if (!odd) note("can't read an announcement: " + t);      // said once
                odd = true;
            }
        }
    };

    private final Runnable end = new Runnable() {
        @Override public void run() { stopSelf(); }
    };

    @Override
    public void onCreate() {
        thread = new HandlerThread("covers", Process.THREAD_PRIORITY_BACKGROUND);
        thread.start();
        handler = new Handler(thread.getLooper());
        handler.post(new Runnable() {
            @Override public void run() { begin(); }
        });
        String how = "listening";
        try {
            IntentFilter f = new IntentFilter();
            for (String a : new String[] {CARPLAY, CARPLAY_LINK, CARPLAY_WIRELESS_GONE, ANDROID_AUTO, ANDROID_AUTO_GONE}) f.addAction(a);
            registerReceiver(ear, f, FROM_SYSTEM, handler);     // begin() comes first there
            listening = true;
        } catch (Throwable t) {
            how = "can't listen: " + t;
        }
        final String said = how;
        handler.post(new Runnable() {
            @Override public void run() { note(said); }
        });
    }

    @Override
    public int onStartCommand(Intent i, int flags, int id) {
        handler.removeCallbacks(end);
        handler.postDelayed(end, listening ? LEASE : 0);       // not listening: a new try with ambientd's next request
        return START_NOT_STICKY;
    }

    @Override
    public void onDestroy() {
        if (listening) unregisterReceiver(ear);
        handler.removeCallbacksAndMessages(null);
        handler.post(new Runnable() {
            @Override
            public void run() {         // nobody follows the songs from here on
                clear(ArtStore.CARPLAY);
                clear(ArtStore.ANDROID_AUTO);
                note("ended");
                thread.quit();
            }
        });
    }

    @Override
    public IBinder onBind(Intent i) {
        return null;
    }

    /** covers of an earlier drive go; one from this start of the head unit is still right, if Android ended us for memory */
    private void begin() {
        File mark = new File(getCacheDir(), "boot");
        String boot = Store.firstLine(new File("/proc/sys/kernel/random/boot_id")), was = Store.firstLine(mark);
        boolean same = boot != null && boot.equals(was);
        if (!same) {
            notes().delete();
            clear(ArtStore.CARPLAY);
            clear(ArtStore.ANDROID_AUTO);
            if (boot != null) write(mark, boot, false);
        }
        carplay = new Link(ArtStore.CARPLAY, "CarPlay", same);
        androidAuto = new Link(ArtStore.ANDROID_AUTO, "Android Auto", same);
    }

    /** About once a second while a song plays (its time), so what has no cover in it ends here. */
    private void heard(Intent i) {
        String a = i.getAction();
        if (CARPLAY.equals(a)) {
            if (i.hasExtra("artwork_raw_image")) carplay.song(i.getByteArrayExtra("artwork_raw_image"));
            else if (!i.getBooleanExtra("valid_media", true)) carplay.gone();
        } else if (ANDROID_AUTO.equals(a)) {
            if (i.hasExtra("artwork_raw_image")) androidAuto.song(i.getByteArrayExtra("artwork_raw_image"));
        } else if (CARPLAY_LINK.equals(a)) {
            if (!i.getBooleanExtra("is_cp_connected", true)) carplay.gone();
        } else if (CARPLAY_WIRELESS_GONE.equals(a)) {
            carplay.gone();
        } else if (ANDROID_AUTO_GONE.equals(a)) {
            androidAuto.gone();
        }
    }

    private boolean clear(String source) {
        return hand("clear", null, source);
    }

    /** to our own provider, which also takes the other players' covers, one at a time */
    private boolean hand(String what, byte[] art, String source) {
        try {
            Bundle b = new Bundle();
            b.putString("source", source);
            if (art != null) b.putByteArray("art", art);
            Bundle r = getContentResolver().call(Uri.parse("content://" + NowPlayingProvider.AUTHORITY), what, null, b);
            return r != null && r.getBoolean("ok", false);
        } catch (Throwable t) {
            return false;
        }
    }

    private File notes() {
        File dir = new File(getFilesDir(), "nowplaying");
        dir.mkdirs();
        return new File(dir, NOTES);
    }

    private void note(String line) {
        Log.i(NowPlayingProvider.TAG, "covers: " + line);
        if (notes++ < NOTE_LINES) write(notes(), String.format("%tF %<tT %s", System.currentTimeMillis(), line), true);
    }

    private static void write(File f, String line, boolean more) {
        try {
            FileOutputStream o = new FileOutputStream(f, more && f.length() < 16384);
            try {
                o.write((line + "\n").getBytes("UTF-8"));
            } finally {
                o.close();
            }
        } catch (IOException e) {
            // only a note
        }
    }

    /** one phone link, on this service's thread */
    private final class Link implements PhoneCover.Out, Runnable {
        private final String source, name;
        private final PhoneCover cover;
        private boolean idle, told;

        Link(String source, String name, boolean left) {
            this.source = source;
            this.name = name;
            cover = new PhoneCover(this, left);
        }

        void song(byte[] art) {
            idle = false;
            if (!told) note(name + " announces its songs: " + (art == null ? "this one without a cover" : art.length + " bytes with this one"));
            told = true;
            cover.song(SystemClock.elapsedRealtime(), art);
            now();
        }

        void gone() {
            if (idle) return;       // said again every second, or by both announcements
            idle = true;
            cover.gone(SystemClock.elapsedRealtime());
            now();
        }

        private void now() {
            handler.removeCallbacks(this);
            run();
        }

        @Override
        public void run() {
            long wait = cover.tick(SystemClock.elapsedRealtime());
            if (wait >= 0) handler.postDelayed(this, Math.max(wait, 50));
        }

        @Override
        public boolean send(byte[] art) {
            if (!hand("art", art, source)) return false;
            (this == carplay ? androidAuto : carplay).cover.replaced();
            return true;
        }

        @Override public boolean clear() { return PhoneArt.this.clear(source); }
        @Override public void log(String line) { note(name + ": " + line); }
    }
}
