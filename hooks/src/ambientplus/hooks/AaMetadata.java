// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.hooks;

import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.lang.reflect.Modifier;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Enumeration;
import java.util.List;
import java.util.Locale;

/**
 * Finds, in the car's Android Auto app, the method its Android Auto library calls with the playing song: song, artist,
 * album, the cover's bytes and more. HMG-API has no hook point for it yet, so it is found by its shape among the
 * library's own classes (their names are readable: the library's native code calls them by name). Reading only: classes
 * are looked at without being started. Exactly one method must fit, else none is used and the log says what was there.
 */
final class AaMetadata {
    private AaMetadata() {}

    static final String PACKAGE = "com.google.android.projection.protocol.";
    static final int MAX_NEAR = 12;

    static final class Search {
        Method method;
        int classes, fits;
        /** what the library has about media, for the log when nothing fits: class, method and parameter types only */
        final List<String> near = new ArrayList<String>();
    }

    /** the song's texts (three or more) and one picture, nothing returned, in something named for media or metadata */
    static boolean fits(Class<?> c, Method m) {
        int mod = m.getModifiers();
        if (Modifier.isAbstract(mod) || Modifier.isStatic(mod) || Modifier.isNative(mod) || m.getReturnType() != void.class) return false;
        String n = (c.getSimpleName() + "." + m.getName()).toLowerCase(Locale.ROOT);
        if (!n.contains("media") && !n.contains("metadata")) return false;   // a caller's name and photo aren't a song's
        int texts = 0, pictures = 0;
        for (Class<?> p : m.getParameterTypes()) {
            if (p == String.class) texts++;
            else if (p == byte[].class) pictures++;
        }
        return texts >= 3 && pictures == 1;
    }

    static Search search(ClassLoader cl, List<String> names) {
        Search s = new Search();
        List<Method> all = new ArrayList<Method>(), entry = new ArrayList<Method>();
        for (String name : names) {
            if (!name.startsWith(PACKAGE)) continue;
            try {
                Class<?> c = Class.forName(name, false, cl);
                s.classes++;
                String low = c.getSimpleName().toLowerCase(Locale.ROOT);
                boolean media = low.contains("media") || low.contains("playback");
                for (Method m : c.getDeclaredMethods()) {
                    if (fits(c, m)) {
                        all.add(m);
                        if (m.getName().endsWith("Callback")) entry.add(m);   // how the library names what its native code calls
                    }
                    if (media && s.near.size() < MAX_NEAR) s.near.add(shape(c, m));
                }
            } catch (Throwable t) {
                // a class this build can't load: not the one
            }
        }
        List<Method> use = entry.isEmpty() ? all : entry;
        s.fits = use.size();
        if (use.size() == 1) s.method = use.get(0);
        return s;
    }

    static String shape(Class<?> c, Method m) {
        StringBuilder b = new StringBuilder(c.getName().substring(c.getName().lastIndexOf('.') + 1)).append('.').append(m.getName()).append('(');
        String sep = "";
        for (Class<?> p : m.getParameterTypes()) {
            b.append(sep).append(p.getSimpleName());
            sep = ",";
        }
        return b.append(')').toString();
    }

    /** the library's class names in this app, from its class loader's dex files (read by reflection); empty if unreadable */
    static List<String> names(ClassLoader cl) {
        List<String> out = new ArrayList<String>();
        try {
            Object elements = field(field(cl, "pathList"), "dexElements");
            for (Object e : (Object[]) elements) {
                Object dex = field(e, "dexFile");
                if (dex == null) continue;
                Enumeration<?> n = (Enumeration<?>) dex.getClass().getMethod("entries").invoke(dex);
                while (n.hasMoreElements()) {
                    String name = String.valueOf(n.nextElement());
                    if (name.startsWith(PACKAGE)) out.add(name);
                }
            }
        } catch (Throwable t) {
            return Collections.emptyList();
        }
        return out;
    }

    private static Object field(Object o, String name) throws Exception {
        for (Class<?> c = o.getClass(); c != null; c = c.getSuperclass()) {
            try {
                Field f = c.getDeclaredField(name);
                f.setAccessible(true);
                return f.get(o);
            } catch (NoSuchFieldException e) {
                // in a superclass
            }
        }
        throw new NoSuchFieldException(name);
    }
}
