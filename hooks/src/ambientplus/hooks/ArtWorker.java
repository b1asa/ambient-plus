// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.hooks;

import android.os.Handler;
import android.os.HandlerThread;

import java.util.concurrent.atomic.AtomicInteger;

import hmgapi.hook.ModContext;

/**
 * The thread a hook does its work on, so the car app's own thread returns at once. It catches everything: an exception
 * escaping a Runnable here would end the car app's process (HMG-API catches what a hook method throws, not what its
 * threads do). At most MAX_PENDING messages wait; more are dropped (the thread is stuck).
 */
final class ArtWorker {
    static final int MAX_PENDING = 16;

    final Handler handler;
    final AtomicInteger pending = new AtomicInteger();
    volatile ModContext mod;
    private final String tag;
    private volatile boolean dropping, faulted;

    ArtWorker(ModContext mod, String thread, String tag) {
        this.mod = mod;
        this.tag = tag;
        HandlerThread t = new HandlerThread(thread, android.os.Process.THREAD_PRIORITY_BACKGROUND);
        t.start();
        handler = new Handler(t.getLooper());
    }

    /** wraps work so nothing escapes it; the first fault is logged */
    Runnable safe(final String what, final Runnable work) {
        return new Runnable() {
            @Override
            public void run() {
                try {
                    work.run();
                } catch (Throwable t) {
                    if (faulted) return;
                    faulted = true;
                    mod.error(tag + ": " + what + " failed (it carries on; logged once)", t);
                }
            }
        };
    }

    void post(String what, Runnable work) {
        handler.post(safe(what, work));
    }

    /** a message from the car app: dropped when too many wait already */
    void offer(String what, Runnable work) {
        if (pending.incrementAndGet() > MAX_PENDING) {
            pending.decrementAndGet();
            if (!dropping) {
                dropping = true;
                mod.log(tag + ": its thread is behind: messages skipped");
            }
            return;
        }
        final Runnable guarded = safe(what, work);
        handler.post(new Runnable() {
            @Override
            public void run() {
                pending.decrementAndGet();
                dropping = false;
                guarded.run();
            }
        });
    }

    /** work (made by safe) in ms from now, instead of any earlier wait for it */
    void later(Runnable work, long ms) {
        handler.removeCallbacks(work);
        handler.postDelayed(work, ms);
    }

    void cancel(Runnable work) {
        handler.removeCallbacks(work);
    }
}
