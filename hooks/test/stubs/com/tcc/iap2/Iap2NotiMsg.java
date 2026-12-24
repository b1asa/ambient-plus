package com.tcc.iap2;

import java.util.ArrayList;
import java.util.List;

/**
 * Off-car stand-in for the iAP2 server's message class, with the getters the wireless CarPlay mod calls on the real
 * one (a getter of another type gives null). Inner classes not public, to check the hook reads them anyway.
 */
public class Iap2NotiMsg {
    final Group group = new Group();

    public Group getItemGroup() {
        return group;
    }

    /** tests: a group to nest */
    public Group newGroup() {
        return new Group();
    }

    class Group {
        final List<Item> items = new ArrayList<Item>();

        public int getItemCnt() {
            return items.size();
        }

        public Item getObjItem(int index) {
            return items.get(index);
        }

        /** tests: values are int[], long[], String[], byte[] or Group[] */
        public Group add(int id, int type, Object values) {
            items.add(new Item(id, type, values));
            return this;
        }
    }

    class Item {
        final int id, type;
        final Object values;

        Item(int id, int type, Object values) {
            this.id = id;
            this.type = type;
            this.values = values;
        }

        public int getItemId() { return id; }
        public int getItemParamType() { return type; }
        public int getItemObjCount() { return values == null ? 0 : java.lang.reflect.Array.getLength(values); }
        public int[] getItemIntArray() { return values instanceof int[] ? (int[]) values : null; }
        public long[] getItemLongArray() { return values instanceof long[] ? (long[]) values : null; }
        public String[] getItemStringArray() { return values instanceof String[] ? (String[]) values : null; }
        public byte[] getItemByteArray() { return values instanceof byte[] ? (byte[]) values : null; }
        public Group[] getItemGroupArray() { return values instanceof Group[] ? (Group[]) values : null; }
    }
}
