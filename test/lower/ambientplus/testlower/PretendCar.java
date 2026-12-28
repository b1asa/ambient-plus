// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.testlower;

import android.os.Binder;
import android.os.IBinder;
import android.os.Looper;
import android.os.Parcel;

/** A pretend car's settings service on the emulator, in a process of its own: PretendCar MODE COLOURS SPEED R G B. It prints
 *  every change it's sent. "slow" as a seventh argument: it takes 5 s over each call. */
public final class PretendCar extends Binder {
    private static final String TYPE = "com.hkmc.usm.IUSMService";
    private final int[] s = new int[6];
    private boolean slow;

    public static void main(String[] a) throws Exception {
        PretendCar car = new PretendCar();
        for (int i = 0; i < 6; i++) car.s[i] = Integer.parseInt(a[i]);
        car.slow = a.length > 6;
        Class.forName("android.os.ServiceManager").getMethod("addService", String.class, IBinder.class)
                .invoke(null, "com.hkmc.micom.usm", car);
        System.out.println("there");
        Looper.prepareMainLooper();
        Looper.loop();
    }

    @Override protected boolean onTransact(int code, Parcel data, Parcel reply, int flags) {
        if (code > 100) return false;
        data.enforceInterface(TYPE);
        if (slow) try { Thread.sleep(5000); } catch (InterruptedException e) { return false; }
        reply.writeNoException();
        if (code >= 61 && code <= 66) { reply.writeInt(s[code - 61]); return true; }
        if (code == 21) s[2] = data.readInt();
        else if (code == 34) s[1] = s[0] = data.readInt();
        else if (code == 57 && data.readInt() == 2) for (int i = 3; i < 6; i++) s[i] = data.readInt();
        else System.out.println("a call nobody should make: " + code);
        System.out.println(s[0] + " " + s[1] + " " + s[2] + " " + s[3] + " " + s[4] + " " + s[5]);
        return true;
    }
}
