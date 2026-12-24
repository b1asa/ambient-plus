package android.os;
/** Off-car stand-in: no thread; its Handler's queue is run by the test (Handler.runAll). */
public class HandlerThread {
    public static int made;
    public final String name;
    public HandlerThread(String name, int priority) { this.name = name; made++; }
    public void start() {}
    public Looper getLooper() { return new Looper(); }
}
