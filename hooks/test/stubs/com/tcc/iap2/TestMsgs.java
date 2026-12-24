package com.tcc.iap2;

/** Tests build messages here (the stand-in's inner classes aren't visible outside this package). */
public final class TestMsgs {
    private TestMsgs() {}

    /** a message, and its top group (to add to) */
    public static Iap2NotiMsg msg() {
        return new Iap2NotiMsg();
    }

    public static Object top(Iap2NotiMsg m) {
        return m.group;
    }

    public static Object group(Iap2NotiMsg m) {
        return m.newGroup();
    }

    public static void add(Object group, int id, int type, Object values) {
        ((Iap2NotiMsg.Group) group).add(id, type, values);
    }

    /** a group-array value from groups made with group() */
    public static Object groups(Object... gs) {
        Iap2NotiMsg.Group[] a = new Iap2NotiMsg.Group[gs.length];
        for (int i = 0; i < gs.length; i++) a[i] = (Iap2NotiMsg.Group) gs[i];
        return a;
    }
}
