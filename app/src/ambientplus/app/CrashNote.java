// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import java.io.File;
import java.io.PrintWriter;
import java.io.StringWriter;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;

/**
 * The app's last crash, kept in files/diag/crash so the full report can hold it. Android then goes on as it always
 * does: this only writes the note. One file, replaced by the next crash; it leaves the car only in a report.
 */
final class CrashNote implements Thread.UncaughtExceptionHandler {
    static final int MAX = 3500;
    private static boolean watching;

    private final File file;
    private final String version;
    private final Thread.UncaughtExceptionHandler next;

    private CrashNote(File file, String version, Thread.UncaughtExceptionHandler next) {
        this.file = file;
        this.version = version;
        this.next = next;
    }

    static synchronized void watch(File files, String version) {
        if (watching) return;
        watching = true;
        Thread.setDefaultUncaughtExceptionHandler(new CrashNote(new File(new File(files, "diag"), "crash"), version,
                Thread.getDefaultUncaughtExceptionHandler()));
    }

    static String text(String when, String version, String thread, Throwable t) {
        StringWriter w = new StringWriter();
        t.printStackTrace(new PrintWriter(w, true));
        String s = when + ", version " + version + ", thread " + thread + "\n" + w;
        return s.length() > MAX ? s.substring(0, MAX) + "\n(cut)" : s;
    }

    @Override public void uncaughtException(Thread thread, Throwable t) {
        try {
            file.getParentFile().mkdirs();
            Store.put(file, text(new SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.ROOT).format(new Date()), version,
                    thread.getName(), t));
        } catch (Throwable ignored) {
            // the note isn't worth a second crash
        } finally {
            if (next != null) next.uncaughtException(thread, t);
        }
    }
}
