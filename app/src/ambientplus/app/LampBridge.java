// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import android.os.IBinder;
import android.os.Parcel;

import java.io.BufferedReader;
import java.io.InputStreamReader;
import java.io.PrintStream;

/**
 * The daemon's way to the lamp. The daemon starts this class with app_process (it lives in the APK so it can use
 * Android's binder) and writes one command a line on stdin:
 *   rgb R G B   colour (transaction 78: three 2-byte arrays, high byte first)
 *   cfg M D     lamp mode and its data (transaction 77: two ints)
 *   req         ask the lamp for its state (transaction 76; the reply shows in logcat)
 *   low R G B, lowcolours N, lowspeed N, low?   the lower light of cars with two (LowerLight). "low?" is answered with a
 *               line "lower ...", before the "ok"
 * A line ending in "sync" is answered "ok" once handled, whatever happened. "ready" is printed at the start.
 * Arguments: the light service's name (default com.hkmc.micom.system); then "ask", to answer questions about the car as
 * well (CarReadings).
 */
public final class LampBridge {
    private static final String TOKEN = "com.hkmc.micom.ISystemService";
    private static String serviceName = "com.hkmc.micom.system";
    private static IBinder lamp;
    private static LowerLight lower;

    private LampBridge() { }

    public static void main(String[] args) throws Exception {
        if (args.length > 0 && !args[0].trim().isEmpty()) serviceName = args[0].trim();
        lookUp();
        PrintStream out = System.out;
        out.println("ready");
        out.flush();
        if (args.length > 1 && args[1].equals("ask")) alongside();
        BufferedReader in = new BufferedReader(new InputStreamReader(System.in, "UTF-8"));
        for (String line; (line = in.readLine()) != null; ) {
            String trimmed = line.trim();
            if (trimmed.isEmpty()) continue;
            String[] w = trimmed.split("\\s+");
            try {
                if (w[0].startsWith("low")) low(w, out);
                else send(w);
            } catch (Exception e) {
                if (!w[0].startsWith("low")) lamp = null;      // looked up again before the next command
            }
            if (w[w.length - 1].equals("sync")) {
                out.println("ok");
                out.flush();
            }
        }
    }

    private static void low(String[] w, PrintStream out) {
        if (lower == null) {
            lower = new LowerLight();
            lower.start();
        }
        if (w[0].equals("low?")) out.println("lower " + lower.answer());
        else lower.take(w, w[w.length - 1].equals("sync"));
    }

    /** on a thread of its own; the lamp goes on without it if it fails */
    private static void alongside() {
        try {
            new CarReadings().start();
        } catch (Throwable t) {
            // the lamp alone, then
        }
    }

    /** ServiceManager is hidden from apps, hence reflection; a failure leaves no binder */
    private static void lookUp() {
        try {
            Object b = Class.forName("android.os.ServiceManager").getMethod("getService", String.class)
                    .invoke(null, serviceName);
            lamp = (IBinder) b;
        } catch (Throwable t) {
            lamp = null;
        }
    }

    private static void send(String[] w) throws Exception {
        int code;
        int[] ints;
        if (w[0].equals("rgb") && w.length >= 4) {
            code = 78;
            ints = new int[] {Integer.parseInt(w[1]), Integer.parseInt(w[2]), Integer.parseInt(w[3])};
        } else if (w[0].equals("cfg") && w.length >= 3) {
            code = 77;
            ints = new int[] {Integer.parseInt(w[1]), Integer.parseInt(w[2])};
        } else if (w[0].equals("req")) {
            code = 76;
            ints = new int[0];
        } else {
            return;
        }
        if (lamp == null || !lamp.isBinderAlive()) lookUp();
        if (lamp == null) return;             // no lamp service: the command is dropped
        Parcel data = Parcel.obtain(), reply = Parcel.obtain();
        try {
            data.writeInterfaceToken(TOKEN);
            for (int v : ints) {
                if (code == 78) data.writeByteArray(new byte[] {(byte) (v >> 8), (byte) v});
                else data.writeInt(v);
            }
            if (!lamp.transact(code, data, reply, 0)) {
                lamp = null;
                return;
            }
            reply.readException();
        } finally {
            data.recycle();
            reply.recycle();
        }
    }
}
