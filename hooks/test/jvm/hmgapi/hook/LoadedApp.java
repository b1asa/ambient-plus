package hmgapi.hook;
import android.content.Context;
/** Off-car stand-in (HMG-API's has the same public fields). */
public final class LoadedApp {
    public final String packageName, processName;
    public final ClassLoader classLoader;
    public final Context context;
    public LoadedApp(String packageName, String processName, ClassLoader classLoader, Context context) {
        this.packageName = packageName; this.processName = processName; this.classLoader = classLoader; this.context = context;
    }
}
