// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import android.content.ComponentName;
import android.content.Intent;
import android.os.IBinder;
import android.os.ParcelFileDescriptor;
import android.os.SystemClock;

import dalvik.system.PathClassLoader;

import java.io.BufferedReader;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStreamReader;
import java.lang.reflect.Method;

/**
 * On NEMESIS: the car's speed and whether it is in Park, for ambientd, from the head unit's own two services for them.
 * Only read, and only when asked: "7 speed" on file 3 is answered "7 speed 43.2" (km/h) on file 4, "8 gear.park" with
 * "8 gear.park 1" (0 out of Park); "-" when the car doesn't say. A thread of its own in the lamp's helper (LampBridge), so
 * a slow answer never holds up the light. Everything the car's software has of its own is found by name while running.
 * "0 covers" is no question: it has Android start the app's PhoneArt, and only a failure is answered, "0 " and what it was.
 */
final class CarReadings extends Thread {
    /** a service that isn't there, or failed, is looked for again only after this */
    private static final long REST = 10000;

    /** one method, without arguments of note, of one of the car's services */
    private static final class Source {
        final String service, stub, jar, method;
        final Object[] args;
        Object proxy;
        Method call;
        long restUntil;

        Source(String service, String stub, String jar, String method, Object... args) {
            this.service = service;
            this.stub = stub;
            this.jar = jar;
            this.method = method;
            this.args = args;
        }

        /** the value, or null without one */
        Number read() {
            long now = SystemClock.elapsedRealtime();
            if (now < restUntil) return null;
            try {
                if (proxy == null) find();
                Object v = call.invoke(proxy, args);
                return v instanceof Boolean ? (Number) ((Boolean) v ? 1 : 0) : (Number) v;
            } catch (Throwable t) {
                proxy = null;
                restUntil = now + REST;
                return null;
            }
        }

        private void find() throws Exception {
            IBinder b = (IBinder) Class.forName("android.os.ServiceManager").getMethod("getService", String.class).invoke(null, service);
            if (b == null) throw new IllegalStateException("no " + service);
            Class<?> c;
            try {
                c = Class.forName(stub);
            } catch (ClassNotFoundException e) {
                if (jar == null) throw e;
                c = Class.forName(stub, true, new PathClassLoader(jar, CarReadings.class.getClassLoader()));
            }
            Object p = c.getMethod("asInterface", IBinder.class).invoke(null, b);
            Class<?>[] types = new Class<?>[args.length];
            for (int i = 0; i < types.length; i++) types[i] = byte.class;
            call = c.getMethod(method, types);
            call.setAccessible(true);
            proxy = p;
        }
    }

    private final Source speed = new Source("tm_hscan_service", "com.hkmc.telematics.hscan.tm_interface.ITM_HSCANService$Stub",
            "/system/framework/com.hkmc.ext.hcan.jar", "getCarSpeed", (byte) 0);
    private final Source park = new Source("com.hkmc.micom.system", "com.hkmc.micom.ISystemService$Stub", null, "getGearPStatus");
    private final ParcelFileDescriptor questions, answers;
    private final FileOutputStream out;
    /** what was last wrong with starting PhoneArt, so that it's said once */
    private String said;

    CarReadings() {
        super("readings");
        questions = ParcelFileDescriptor.adoptFd(3);
        answers = ParcelFileDescriptor.adoptFd(4);
        out = new FileOutputStream(answers.getFileDescriptor());
        setDaemon(true);
    }

    @Override
    public void run() {
        try {
            BufferedReader in = new BufferedReader(new InputStreamReader(new FileInputStream(questions.getFileDescriptor()), "UTF-8"), 256);
            for (String line; (line = in.readLine()) != null; ) {
                int sp = line.indexOf(' ');
                if (sp <= 0) continue;
                String name = line.substring(sp + 1);
                if (name.equals("covers")) listenForCovers();
                else write(line + " " + answer(name));
            }
        } catch (Throwable t) {
            // ambientd is gone; the lamp's side of the helper ends by itself
        }
    }

    private void write(String line) throws IOException {
        out.write((line + "\n").getBytes("UTF-8"));
    }

    /** as root, with Android's own call for it: a service that is closed to other apps */
    private void listenForCovers() throws IOException {
        String wrong = null;
        try {
            Intent i = new Intent().setClassName("lightvibes.app", "ambientplus.app.PhoneArt");
            Object am = Class.forName("android.app.ActivityManagerNative").getMethod("getDefault").invoke(null);
            for (Method m : Class.forName("android.app.IActivityManager").getMethods()) {
                if (!m.getName().equals("startService")) continue;
                // 4.4: who calls (nobody), what, its type, the user. Later ones also want the caller's package
                Object r = m.getParameterTypes().length == 4 ? m.invoke(am, null, i, null, 0) : m.invoke(am, null, i, null, "android", 0);
                if (r == null) wrong = "Android doesn't know it";
                else if (((ComponentName) r).getPackageName().startsWith("!")) wrong = "Android doesn't let it start";
            }
        } catch (Throwable t) {
            wrong = String.valueOf(t.getCause() != null ? t.getCause() : t).replace('\n', ' ');
        }
        if (wrong != null && !wrong.equals(said)) write("0 " + (wrong.length() > 200 ? wrong.substring(0, 200) : wrong));
        said = wrong;
    }

    private String answer(String name) {
        if (name.equals("speed")) return speedText(speed.read());
        if (name.equals("gear.park")) return parkText(park.read());
        return "-";
    }

    /** km/h; "-" for what no car drives */
    static String speedText(Number kmh) {
        double v = kmh == null ? -1 : kmh.doubleValue();
        return v >= 0 && v <= 400 ? String.valueOf(Math.round(v * 100) / 100.0) : "-";
    }

    /** the car says 1 in Park */
    static String parkText(Number p) {
        return p == null ? "-" : p.intValue() == 1 ? "1" : "0";
    }
}
