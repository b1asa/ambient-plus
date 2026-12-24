// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import android.net.LocalSocket;
import android.net.LocalSocketAddress;
import android.os.Handler;
import android.os.Looper;

import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStreamReader;

/**
 * The daemon's live lines, from the abstract local socket "ambient-plus.meter": the meter, the lamp's colour, the
 * gauge readings and the drive's new rows. One thread while the screen is up; on any error, end of stream or 3 s of
 * silence (the daemon restarting) it reconnects after 500 ms. Lines are handed over on the main thread.
 */
final class MeterLink extends Thread {
    interface Sink {
        void line(String s);
    }

    private final Handler main = new Handler(Looper.getMainLooper());
    private final Sink sink;
    private volatile boolean stopped;

    MeterLink(Sink sink) {
        super("meter-link");
        this.sink = sink;
        setDaemon(true);
    }

    /** stops at the next line or read timeout */
    void finish() {
        stopped = true;
        interrupt();
    }

    @Override public void run() {
        while (!stopped) {
            LocalSocket s = new LocalSocket();
            try {
                s.connect(new LocalSocketAddress("ambient-plus.meter"));
                s.setSoTimeout(3000);             // the lamp's line comes every second, music or not
                BufferedReader r = new BufferedReader(new InputStreamReader(s.getInputStream(), "UTF-8"));
                for (String line; !stopped && (line = r.readLine()) != null; ) {
                    final String l = line;
                    main.post(new Runnable() {
                        @Override public void run() { if (!stopped) sink.line(l); }
                    });
                }
            } catch (IOException ignored) {
                // reconnect below
            } finally {
                try { s.close(); } catch (IOException ignored) { }
            }
            if (stopped) return;
            try { Thread.sleep(500); } catch (InterruptedException e) { return; }
        }
    }
}
