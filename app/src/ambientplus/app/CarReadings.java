// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import android.content.ComponentName;
import android.content.Intent;
import android.os.IBinder;
import android.os.Parcel;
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
 * What the car says, for ambientd, from the head unit's own services. Only read, and only when asked: "7 hev.71" on file 3,
 * a motor or trip value, is answered "7 hev.71 1234" on file 4, and "7 speed.limit" with "7 speed.limit 45", the number on the
 * car's speed-limit sign ("speed.sign": with the frame it comes from). On NEMESIS also "8 speed" with "8 speed 43.2" (km/h),
 * "9 gear.park" with "9 gear.park 1" (0 out of Park) and "10 pedal.accel" with "10 pedal.accel 12.55" (the car's own
 * number). "-" when the car doesn't say. A thread of its own in the lamp's helper (LampBridge), so a slow answer never
 * holds up the light. Everything the car's software has of its own is found by name while running.
 * "0 covers" is no question: it has Android start the app's PhoneArt, and only a failure is answered, "0 " and what it was.
 */
final class CarReadings extends Thread {
    /** a service that isn't there, or failed, is looked for again only after this */
    private static final long REST = 10000;

    private static IBinder serviceOf(String name) throws Exception {
        IBinder b = (IBinder) Class.forName("android.os.ServiceManager").getMethod("getService", String.class).invoke(null, name);
        if (b == null) throw new IllegalStateException("no " + name);
        return b;
    }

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
            IBinder b = serviceOf(service);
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

    private static final String CAN = "tm_hscan_service", CAN_STUB = "com.hkmc.telematics.hscan.tm_interface.ITM_HSCANService$Stub",
            CAN_JAR = "/system/framework/com.hkmc.ext.hcan.jar";
    private final Source speed = new Source(CAN, CAN_STUB, CAN_JAR, "getCarSpeed", (byte) 0);
    private final Source pedal = new Source(CAN, CAN_STUB, CAN_JAR, "getAccelPdlVal");
    private final Source park = new Source("com.hkmc.micom.system", "com.hkmc.micom.ISystemService$Stub", null, "getGearPStatus");
    private final SpeedSign sign = new SpeedSign();
    private IBinder ev;
    private String evToken;
    private long evRestUntil;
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
        if (name.equals("speed.limit")) return sign.answer();
        if (name.equals("speed.sign")) return sign.look();
        sign.rest();
        if (name.equals("speed")) return speedText(speed.read());
        if (name.equals("gear.park")) return parkText(park.read());
        if (name.equals("pedal.accel")) return pedalText(pedal.read());
        if (name.startsWith("hev.")) return motor(Integer.parseInt(name.substring(4)));
        return "-";
    }

    /** getHEVStatus(flag), as `service call com.hkmc.micom.hev 3 i32 flag` asks it; "?" when it can't be asked from here */
    private String motor(int flag) {
        long now = SystemClock.elapsedRealtime();
        if (now < evRestUntil) return "?";
        Parcel data = Parcel.obtain(), reply = Parcel.obtain();
        try {
            if (ev == null) {
                IBinder b = serviceOf("com.hkmc.micom.hev");
                evToken = b.getInterfaceDescriptor();
                ev = b;
            }
            data.writeInterfaceToken(evToken);
            data.writeInt(flag);
            if (!ev.transact(3, data, reply, 0)) throw new IllegalStateException("not answered");
            reply.readException();
            return motorText(reply.dataAvail() < 4 ? -1 : reply.readInt());
        } catch (Throwable t) {
            ev = null;
            evRestUntil = now + REST;
            return "?";
        } finally {
            data.recycle();
            reply.recycle();
        }
    }

    /** -1 is the car's "none" */
    static String motorText(int v) {
        return v == -1 ? "-" : String.valueOf(v);
    }

    /** km/h; "-" for what no car drives */
    static String speedText(Number kmh) {
        double v = kmh == null ? -1 : kmh.doubleValue();
        return v >= 0 && v <= 400 ? String.valueOf(Math.round(v * 100) / 100.0) : "-";
    }

    /** percent, or 0 to 255: ambientd finds out which; "-" for neither */
    static String pedalText(Number p) {
        double v = p == null ? -1 : p.doubleValue();
        return v >= 0 && v <= 255.5 ? String.valueOf(Math.round(v * 100) / 100.0) : "-";
    }

    /** the car says 1 in Park */
    static String parkText(Number p) {
        return p == null ? "-" : p.intValue() == 1 ? "1" : "0";
    }
}
