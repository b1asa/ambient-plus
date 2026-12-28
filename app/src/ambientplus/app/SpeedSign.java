// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import android.os.Binder;
import android.os.IBinder;
import android.os.Parcel;
import android.os.RemoteException;
import android.os.SystemClock;

/**
 * The speed limit the car shows on its cluster and HUD, for ambientd. No service of the car's has a call to ask for it, but
 * the cluster keeps telling the head unit what its sign shows, and the car's raw data service passes the cluster's frames
 * on to whoever registers. So this registers, only listens, and is gone again a minute after the last question.
 * All of it is found by name: on a car where a part is missing or different, there is no limit, and nothing is sent.
 */
final class SpeedSign extends Binder {
    private static final String SERVICE = "com.hkmc.micom.IMicomDataService", CALLBACK = "com.hkmc.micom.IMicomDataCallback";
    /** the cluster's frames, and of those the one with the sign, by its two numbers */
    private static final byte CLUSTER = (byte) 0x8f, FRAME_HIGH = (byte) 0x8d, FRAME_LOW = 0x2d;
    /** where in that frame the sign is: the number on it; 255 for none */
    private static final int SIGN = 14;
    private static final String NAME = "ambient-plus";
    /** the cluster repeats the frame several times a second: one this old says nothing any more */
    private static final long STALE_MS = 10000;
    private static final long UNASKED_MS = 60000, AGAIN_MS = 10000, FIRST_MS = 700;

    private IBinder car;                    // while registered
    private int register, unregister, event;
    private long asked, tried = -AGAIN_MS;
    private String wrong = "not asked yet";
    private volatile byte[] frame;
    private volatile long heard;

    /** the number on the sign ("45", in the unit the car shows); "-" for none */
    String answer() {
        listen();
        byte[] f = frame;
        return f == null || SystemClock.elapsedRealtime() - heard > STALE_MS ? "-" : text(f);
    }

    /** for the report: the answer and the frame it comes from, or why there is none. Waits a moment for the first one */
    String look() {
        listen();
        if (car == null) return "none (" + wrong + ")";
        for (long end = SystemClock.elapsedRealtime() + FIRST_MS; frame == null && SystemClock.elapsedRealtime() < end; )
            SystemClock.sleep(20);
        byte[] f = frame;
        if (f == null) return "none (registered, no frame)";
        StringBuilder b = new StringBuilder(answer()).append(' ');
        for (int i = 0; i < f.length && i < 32; i++) b.append(String.format("%02x", f[i] & 0xff));
        return b.toString();
    }

    /** from time to time, whatever else is asked: nobody has asked for the limit in a while, so stop listening */
    void rest() {
        if (car == null || SystemClock.elapsedRealtime() - asked < UNASKED_MS) return;
        try {
            tell(unregister);
        } catch (Throwable t) {
            // the car's service is gone, and what it knew of us with it
        }
        car = null;
        frame = null;
    }

    private void listen() {
        long now = SystemClock.elapsedRealtime();
        asked = now;
        if (car != null && car.isBinderAlive() || now - tried < AGAIN_MS) return;
        tried = now;
        car = null;
        frame = null;
        try {
            Class<?> hears = Class.forName(CALLBACK);
            register = LowerLight.number(SERVICE, "registerCallback", boolean.class, String.class, byte.class, hears);
            unregister = LowerLight.number(SERVICE, "unregisterCallback", boolean.class, String.class, byte.class, hears);
            event = LowerLight.number(CALLBACK, "onEvent", void.class, byte.class, byte.class, byte.class, byte[].class);
            if (register == 0 || unregister == 0 || event == 0) throw new IllegalStateException("not the calls it's taken for");
            String name = (String) Class.forName("com.hkmc.Service").getField("MICOMDATA_SERVICE").get(null);
            car = (IBinder) Class.forName("android.os.ServiceManager").getMethod("getService", String.class).invoke(null, name);
            if (car == null) throw new IllegalStateException("no " + name);
            if (!tell(register)) throw new IllegalStateException("refused");
        } catch (Throwable t) {
            car = null;
            wrong = String.valueOf(t.getCause() != null ? t.getCause() : t).replace('\n', ' ');
            if (wrong.length() > 90) wrong = wrong.substring(0, 90);
        }
    }

    private boolean tell(int call) throws RemoteException {
        Parcel data = Parcel.obtain(), reply = Parcel.obtain();
        try {
            data.writeInterfaceToken(SERVICE);
            data.writeString(NAME);
            data.writeByte(CLUSTER);
            data.writeStrongBinder(this);
            if (!car.transact(call, data, reply, 0)) return false;
            reply.readException();
            return reply.readInt() != 0;
        } finally {
            data.recycle();
            reply.recycle();
        }
    }

    /** a frame of the cluster's, on one of Android's own threads */
    @Override
    protected boolean onTransact(int code, Parcel data, Parcel reply, int flags) throws RemoteException {
        if (code != event || event == 0) return super.onTransact(code, data, reply, flags);
        data.enforceInterface(CALLBACK);
        byte from = data.readByte(), high = data.readByte(), low = data.readByte();
        if (from == CLUSTER && high == FRAME_HIGH && low == FRAME_LOW) {
            byte[] f = data.createByteArray();
            if (f != null) {
                heard = SystemClock.elapsedRealtime();
                frame = f;
            }
        }
        if (reply != null) reply.writeNoException();
        return true;
    }

    /** signs are in fives, whatever the unit: anything else isn't one */
    static String text(byte[] f) {
        int v = f.length > SIGN ? f[SIGN] & 0xff : 0;
        return v >= 5 && v <= 160 && v % 5 == 0 ? String.valueOf(v) : "-";
    }
}
