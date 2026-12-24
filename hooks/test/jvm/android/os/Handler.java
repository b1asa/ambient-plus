package android.os;
import java.util.ArrayList;
import java.util.List;
/** Off-car stand-in: a queue the test runs (runAll), delayed ones after the rest when time passes (runDelayed). */
public class Handler {
    public static Handler last;
    public final List<Runnable> queue = new ArrayList<Runnable>(), delayed = new ArrayList<Runnable>();
    public Handler(Looper l) { last = this; }
    public boolean post(Runnable r) { queue.add(r); return true; }
    public boolean postDelayed(Runnable r, long ms) { delayed.add(r); return true; }
    public void removeCallbacks(Runnable r) { while (queue.remove(r)) {} while (delayed.remove(r)) {} }
    /** runs what's queued, as the thread would; returns what escaped (the real thread would end DiPO's process) */
    public Throwable runAll() {
        while (!queue.isEmpty()) { Runnable r = queue.remove(0); try { r.run(); } catch (Throwable t) { return t; } }
        return null;
    }
    public Throwable runDelayed() {
        List<Runnable> d = new ArrayList<Runnable>(delayed); delayed.clear();
        for (Runnable r : d) { try { r.run(); } catch (Throwable t) { return t; } }
        return null;
    }
}
