package android.content;
import android.net.Uri;
import android.os.Bundle;
/** Off-car stand-in: tests override call(). */
public class ContentResolver {
    public Bundle call(Uri uri, String method, String arg, Bundle extras) { throw new IllegalArgumentException("Unknown URI " + uri); }
}
