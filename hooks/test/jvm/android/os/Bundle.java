package android.os;
import java.util.HashMap;
import java.util.Map;
public final class Bundle {
    final Map<String, Object> m = new HashMap<String, Object>();
    public void putByteArray(String k, byte[] v) { m.put(k, v); }
    public void putString(String k, String v) { m.put(k, v); }
    public void putBoolean(String k, boolean v) { m.put(k, v); }
    public byte[] getByteArray(String k) { return (byte[]) m.get(k); }
    public String getString(String k) { return (String) m.get(k); }
    public boolean getBoolean(String k, boolean d) { Object v = m.get(k); return v instanceof Boolean ? (Boolean) v : d; }
}
