package com.google.android.projection.protocol;
/** Off-car stand-in: what AaMetadata looks for, with the methods around it that it must not take. */
public class MediaPlaybackStatus {
    public interface Listener { void onMediaMetadata(String song, String artist, String album, byte[] art, String list, int s, int r); }
    static { System.setProperty("ap.test.started", "yes"); }   // the search must not start the class
    private void mediaPlaybackStatusCallback(int state, String source, int seconds, boolean a, boolean b, boolean c) {}
    private void mediaPlaybackMetadataCallback(String song, String artist, String album, byte[] art, String list, int s, int r) {}
    static void mediaStatic(String a, String b, String c, byte[] d) {}
    int mediaCount(String a, String b, String c, byte[] d) { return 0; }
}
