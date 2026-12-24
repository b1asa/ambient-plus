package ambientplus.hooks;

import java.lang.reflect.Method;

/**
 * Looks through one iAP2 notification (the iAP2 server's com.tcc.iap2.Iap2NotiMsg) for an album cover: JPEG or PNG
 * bytes in an item, or an item naming a file. Read-only: only the message's getters are called, by reflection, so
 * nothing here links against the car's classes. Bounded: at most MAX_ITEMS items, MAX_DEPTH groups deep.
 *
 * It also writes the message's shape for the log: item ids, value types and sizes, an image's format and size, a
 * file's path. Never the text of an item (song titles, artists, the phone's name): a string item shows as its length.
 *
 * The getters' names are the ones the wireless CarPlay mod calls on the same class on these cars (its stubs/
 * com/tcc/iap2/Iap2NotiMsg.java, used by its route guidance): getItemGroup, getItemCnt, getObjItem, getItemId,
 * getItemParamType, getItemObjCount, getItemIntArray, getItemLongArray, getItemStringArray, getItemByteArray,
 * getItemGroupArray.
 */
final class ArtScan {
    static final int MAX_ITEMS = 256;
    static final int MAX_DEPTH = 4;
    static final int MAX_SHAPE = 700;
    /** an image smaller than this isn't a cover */
    static final int MIN_IMAGE = 128;

    /** What one message held. */
    static final class Found {
        /** the largest JPEG or PNG in it, and its item id */
        byte[] image;
        int imageItem = -1;
        /** an absolute path in a string item: maybe a cover's file (looked at later, off the caller's thread) */
        String path;
        /** for the log: ids, types, sizes */
        final StringBuilder shape = new StringBuilder();
        /** the same without sizes, and one group of a list for all: one per kind of message, whatever the song */
        final StringBuilder sig = new StringBuilder();
        int items;
        private int sigMute;
    }

    private Class<?> msgClass;
    private Method getGroup, cnt, obj, id, type, count, ints, longs, strings, bytes, groups;

    /** Scans one message (null gives null). Throws if the message isn't the class this expects. */
    Found scan(Object msg) throws Exception {
        if (msg == null) return null;
        if (msg.getClass() != msgClass) bind(msg.getClass());
        Found f = new Found();
        group(getGroup.invoke(msg), 0, f);
        return f;
    }

    /** the message's class, once read */
    String bound() {
        return msgClass == null ? "?" : msgClass.getName();
    }

    private void bind(Class<?> c) throws Exception {
        msgClass = null;
        getGroup = pub(c, "getItemGroup");
        Class<?> gc = getGroup.getReturnType();
        cnt = pub(gc, "getItemCnt");
        obj = pub(gc, "getObjItem", int.class);
        Class<?> ic = obj.getReturnType();
        id = pub(ic, "getItemId");
        type = pub(ic, "getItemParamType");
        count = pub(ic, "getItemObjCount");
        ints = pub(ic, "getItemIntArray");
        longs = pub(ic, "getItemLongArray");
        strings = pub(ic, "getItemStringArray");
        bytes = pub(ic, "getItemByteArray");
        groups = pub(ic, "getItemGroupArray");
        msgClass = c;
    }

    private static Method pub(Class<?> c, String name, Class<?>... args) throws NoSuchMethodException {
        Method m = c.getMethod(name, args);
        m.setAccessible(true);   // the car's inner classes may not be public
        return m;
    }

    private void group(Object g, int depth, Found f) throws Exception {
        if (g == null) { put(f, " null", " n"); return; }
        int n = (Integer) cnt.invoke(g);
        for (int i = 0; i < n; i++) {
            if (f.items >= MAX_ITEMS) { put(f, " …", " …"); return; }
            f.items++;
            item(obj.invoke(g, i), depth, f);
        }
    }

    private void item(Object it, int depth, Found f) throws Exception {
        if (it == null) { put(f, " null", " n"); return; }
        int iid = (Integer) id.invoke(it), t = (Integer) type.invoke(it);
        String head = " " + iid + ":" + t + "=";
        Object v;
        if ((v = bytes.invoke(it)) != null) {
            byte[] b = (byte[]) v;
            String kind = imageKind(b);
            put(f, head + (kind != null ? kind + "[" + b.length + "]" : "b[" + b.length + (b.length >= 4 ? " " + hex4(b) : "") + "]"),
                    head + (kind != null ? kind : "b"));
            if (kind != null && b.length >= MIN_IMAGE && (f.image == null || b.length > f.image.length)) {
                f.image = b;
                f.imageItem = iid;
            }
        } else if ((v = groups.invoke(it)) != null) {
            Object[] gs = (Object[]) v;
            put(f, head + "g" + gs.length + "{", head + "g{");
            if (depth + 1 >= MAX_DEPTH) put(f, " …", " …");
            else for (int k = 0; k < gs.length && f.items < MAX_ITEMS; k++) {
                if (k > 0) { put(f, " |", ""); f.sigMute++; }
                try {
                    group(gs[k], depth + 1, f);
                } finally {
                    if (k > 0) f.sigMute--;
                }
            }
            put(f, " }", " }");
        } else if ((v = strings.invoke(it)) != null) {
            String[] s = (String[]) v;
            StringBuilder lens = new StringBuilder();
            for (int k = 0; k < s.length; k++) {
                String x = s[k];
                if (k > 0) lens.append(',');
                lens.append(x == null ? "null" : String.valueOf(x.length()));
                if (f.path == null && looksLikePath(x)) f.path = x;
            }
            put(f, head + "s" + s.length + "[" + lens + "]", head + "s");
        } else if ((v = longs.invoke(it)) != null) {
            put(f, head + "l" + ((long[]) v).length, head + "l");
        } else if ((v = ints.invoke(it)) != null) {
            put(f, head + "i" + ((int[]) v).length, head + "i");
        } else {
            put(f, head + "?" + count.invoke(it), head + "?");
        }
    }

    private static void put(Found f, String shape, String sig) {
        if (f.shape.length() < MAX_SHAPE) f.shape.append(shape);
        if (f.sigMute == 0 && f.sig.length() < MAX_SHAPE) f.sig.append(sig);
    }

    /** an absolute path to a file, not prose: what an artwork file's name would look like */
    static boolean looksLikePath(String s) {
        if (s == null || s.length() < 4 || s.length() > 255 || s.charAt(0) != '/' || s.indexOf("..") >= 0) return false;
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c < 0x21 || c > 0x7e) return false;   // printable ASCII, no spaces
        }
        return true;
    }

    /** "jpeg" or "png" from the first bytes, else null */
    static String imageKind(byte[] b) {
        if (b == null) return null;
        if (b.length >= 3 && (b[0] & 0xff) == 0xff && (b[1] & 0xff) == 0xd8 && (b[2] & 0xff) == 0xff) return "jpeg";
        if (b.length >= 8 && (b[0] & 0xff) == 0x89 && b[1] == 'P' && b[2] == 'N' && b[3] == 'G'
                && b[4] == 0x0d && b[5] == 0x0a && b[6] == 0x1a && b[7] == 0x0a) return "png";
        return null;
    }

    private static String hex4(byte[] b) {
        StringBuilder s = new StringBuilder();
        for (int i = 0; i < 4; i++) s.append(String.format("%02x", b[i] & 0xff));
        return s.toString();
    }
}
