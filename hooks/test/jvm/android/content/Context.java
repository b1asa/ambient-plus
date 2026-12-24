package android.content;
/** Off-car stand-in: only what the hooks use. */
public class Context {
    public ContentResolver resolver = new ContentResolver();
    public ContentResolver getContentResolver() { return resolver; }
}
