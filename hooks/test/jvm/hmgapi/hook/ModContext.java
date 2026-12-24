package hmgapi.hook;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
/** Off-car stand-in: records hooks and logs; settings and on/off set by the test. */
public final class ModContext {
    public final Map<String, MethodHook> hooks = new LinkedHashMap<String, MethodHook>();
    public final List<String> logs = new ArrayList<String>();
    public boolean on = true, carplayArt = true, androidAutoArt = true;
    public int throwOnLog = -1;   // tests: the n-th log call throws
    public MethodHook hook(ClassLoader cl, String point, MethodHook h) {
        if (hooks.containsKey(point)) throw new IllegalStateException("hooked twice: " + point);
        hooks.put(point, h);
        return null;
    }
    public boolean enabled() { return on; }
    public boolean settingBoolean(String key, boolean fallback) { return "carplay_art".equals(key) ? carplayArt : "androidauto_art".equals(key) ? androidAutoArt : fallback; }
    public void log(String m) {
        if (throwOnLog >= 0 && logs.size() == throwOnLog) { throwOnLog = -1; throw new RuntimeException("log failed (test)"); }
        logs.add(m);
    }
    public void error(String m, Throwable t) { logs.add("E " + m + ": " + t); }
}
