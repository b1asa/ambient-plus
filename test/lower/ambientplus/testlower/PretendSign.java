// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.testlower;

import android.os.Binder;
import android.os.IBinder;
import android.os.Parcel;

/** A pretend car's raw data service on the emulator: PretendSign LIMIT. To whoever registers for the cluster it sends a frame of
 *  another kind and the one with the sign, five times a second. LIMIT "refuse": it takes nobody. "quiet": it never sends. It
 *  prints who came and went, and any call nobody should make. */
public final class PretendSign extends Binder {
    private static String how;
    private static volatile IBinder to;

    public static void main(String[] a) throws Exception {
        how = a[0];
        Class.forName("android.os.ServiceManager").getMethod("addService", String.class, IBinder.class)
                .invoke(null, "ap.test.frames", new PretendSign());
        System.out.println("there");
        for (;; Thread.sleep(200)) {
            if (to == null || how.equals("quiet")) continue;
            byte[] other = new byte[24], sign = new byte[24];
            java.util.Arrays.fill(other, (byte) 60);
            sign[14] = (byte) Integer.parseInt(how);
            send((byte) 0x8d, (byte) 0x2c, other);
            send((byte) 0x8d, (byte) 0x2d, sign);
        }
    }

    private static void send(byte high, byte low, byte[] frame) {
        Parcel data = Parcel.obtain(), reply = Parcel.obtain();
        try {
            data.writeInterfaceToken("com.hkmc.micom.IMicomDataCallback");
            data.writeByte((byte) 0x8f);
            data.writeByte(high);
            data.writeByte(low);
            data.writeByteArray(frame);
            to.transact(41, data, reply, 0);
            reply.readException();
        } catch (Exception e) {
            System.out.println("the listener is gone: " + e);
            to = null;
        } finally {
            data.recycle();
            reply.recycle();
        }
    }

    @Override protected boolean onTransact(int code, Parcel data, Parcel reply, int flags) {
        if (code > 100) return false;
        data.enforceInterface("com.hkmc.micom.IMicomDataService");
        String tag = data.readString();
        int cid = data.readByte() & 0xff;
        IBinder who = data.readStrongBinder();
        if (code == 23) System.out.println("came " + tag + " " + cid);
        else if (code == 29) System.out.println("went " + tag + " " + cid + " " + who.equals(to));
        else System.out.println("a call nobody should make: " + code);
        boolean takes = !how.equals("refuse");
        to = code == 23 && takes ? who : null;
        reply.writeNoException();
        reply.writeInt(takes ? 1 : 0);
        return true;
    }
}
