package hmgapi.hook;
import java.util.HashSet;
import java.util.Set;
public final class Points {
    public static final Set<String> mapped = new HashSet<String>();
    public static boolean has(String id) { return mapped.contains(id); }
}
