package hmgapi.hook;
import java.lang.reflect.Member;
import java.util.LinkedHashMap;
import java.util.Map;
/** Off-car stand-in: records hooks on methods that aren't hook points. */
public final class Bridge {
    public static final Map<Member, MethodHook> hooked = new LinkedHashMap<Member, MethodHook>();
    public static void hookMethod(Member m, MethodHook h) {
        if (hooked.containsKey(m)) throw new IllegalStateException("hooked twice: " + m);
        hooked.put(m, h);
    }
}
