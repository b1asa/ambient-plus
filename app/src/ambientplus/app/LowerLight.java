// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import android.os.IBinder;
import android.os.Parcel;

import java.lang.reflect.Field;
import java.util.ArrayDeque;
import java.util.Iterator;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/**
 * The second light of cars that have two (the Ioniq 6: low in the doors). It isn't part of the light service: its colour
 * is one of the owner's vehicle settings, in the car's settings service. Its calls are found by name, and used only if they
 * take what is sent; a number is never guessed. The brightness is the light service's, for both.
 * A thread of its own, so that a slow answer never holds up the light everyone has. Of the colours that wait, only the
 * newest is sent.
 */
final class LowerLight extends Thread {
    private static final String SERVICE = "com.hkmc.micom.usm", TYPE = "com.hkmc.usm.IUSMService";
    /** the daemon waits a second for its "ok" */
    private static final long WAIT_MS = 600;
    /** what setDualLightALL takes before red, green and blue: a colour of the light's own */
    private static final int CUSTOM = 2;

    /** one call: what it is, and what goes with it */
    private static final class Job {
        final String what;
        final int[] with;
        final CountDownLatch done;

        Job(String what, int[] with, CountDownLatch done) {
            this.what = what;
            this.with = with;
            this.done = done;
        }
    }

    private final ArrayDeque<Job> jobs = new ArrayDeque<Job>();
    private IBinder car;
    private boolean known;              // the calls were looked for; 0 for one this car doesn't have
    private int setAll, setColours, setSpeed, getMode, getColours, getSpeed, getRed, getGreen, getBlue;
    private volatile String told;

    LowerLight() {
        super("lower light");
        setDaemon(true);
    }

    /** "low R G B", "lowcolours N", "lowspeed N" or "low?"; with sync it waits until that is done, though not for long */
    void take(String[] w, boolean sync) {
        int n = w.length - (sync ? 2 : 1);
        int[] with = new int[n];
        for (int i = 0; i < n; i++) with[i] = Integer.parseInt(w[i + 1]);
        CountDownLatch done = sync ? new CountDownLatch(1) : null;
        synchronized (jobs) {
            if (w[0].equals("low"))
                for (Iterator<Job> i = jobs.iterator(); i.hasNext(); ) {
                    Job j = i.next();
                    if (j.what.equals("low") && j.done == null) i.remove();
                }
            jobs.add(new Job(w[0], with, done));
            jobs.notify();
        }
        if (done == null) return;
        try {
            done.await(WAIT_MS, TimeUnit.MILLISECONDS);
        } catch (InterruptedException e) {
            // then without waiting
        }
    }

    /** the answer to "low?": the car's mode, colours and speed settings, the light's red, green and blue, and the numbers of
     *  the three calls that change them, for `service call`; "-" for a car without them, or no answer in time */
    String answer() {
        told = "-";
        take(new String[] {"low?", "sync"}, true);
        return told;
    }

    @Override
    public void run() {
        while (true) {
            Job j;
            synchronized (jobs) {
                while (jobs.isEmpty()) {
                    try {
                        jobs.wait();
                    } catch (InterruptedException e) {
                        return;
                    }
                }
                j = jobs.remove();
            }
            try {
                work(j);
            } catch (Throwable t) {
                car = null;             // looked up again before the next
            }
            if (j.done != null) j.done.countDown();
        }
    }

    private void work(Job j) throws Exception {
        if (car == null || !car.isBinderAlive())
            car = (IBinder) Class.forName("android.os.ServiceManager").getMethod("getService", String.class).invoke(null, SERVICE);
        if (car == null) return;
        if (!known) find();
        if (setAll == 0 || setColours == 0) return;
        if (j.what.equals("low?")) told = look();
        else if (j.what.equals("low") && j.with.length == 3) call(setAll, CUSTOM, j.with[0], j.with[1], j.with[2]);
        else if (j.what.equals("lowcolours") && j.with.length == 1) call(setColours, j.with[0]);
        else if (j.what.equals("lowspeed") && j.with.length == 1 && setSpeed != 0) call(setSpeed, j.with[0]);
    }

    /** a car with one light says 0 to the first two, and is asked nothing more */
    private String look() throws Exception {
        int mode = getMode == 0 ? 0 : call(getMode), colours = getColours == 0 ? 0 : call(getColours);
        if (mode <= 0 && colours <= 0 || getRed == 0 || getGreen == 0 || getBlue == 0) return mode + " " + colours;
        return mode + " " + colours + " " + (getSpeed == 0 ? -1 : call(getSpeed)) + " " + call(getRed) + " " + call(getGreen)
                + " " + call(getBlue) + " " + setAll + " " + setColours + " " + setSpeed;
    }

    private void find() {
        setAll = number("setDualLightALL", void.class, 4);
        setColours = number("setDualLight_Color", void.class, 1);
        setSpeed = number("setDualLight_Speed", void.class, 1);
        getMode = number("getDualLight_Mode", int.class, 0);
        getColours = number("getDualLight_Color", int.class, 0);
        getSpeed = number("getDualLight_Speed", int.class, 0);
        getRed = number("getDualLight_BottomRed", int.class, 0);
        getGreen = number("getDualLight_BottomGreen", int.class, 0);
        getBlue = number("getDualLight_BottomBlue", int.class, 0);
        known = true;
    }

    private static int number(String name, Class<?> gives, int ints) {
        Class<?>[] takes = new Class<?>[ints];
        java.util.Arrays.fill(takes, int.class);
        return number(TYPE, name, gives, takes);
    }

    /** the call's number in this car's software; 0 if it isn't there, or isn't what it's taken for */
    static int number(String type, String name, Class<?> gives, Class<?>... takes) {
        try {
            if (Class.forName(type).getMethod(name, takes).getReturnType() != gives) return 0;
            Field f = Class.forName(type + "$Stub").getDeclaredField("TRANSACTION_" + name);
            f.setAccessible(true);
            return f.getInt(null);
        } catch (Throwable t) {
            return 0;
        }
    }

    private int call(int number, int... with) throws Exception {
        Parcel data = Parcel.obtain(), reply = Parcel.obtain();
        try {
            data.writeInterfaceToken(TYPE);
            for (int v : with) data.writeInt(v);
            if (!car.transact(number, data, reply, 0)) throw new IllegalStateException("not answered");
            reply.readException();
            return reply.dataAvail() < 4 ? 0 : reply.readInt();
        } finally {
            data.recycle();
            reply.recycle();
        }
    }
}
