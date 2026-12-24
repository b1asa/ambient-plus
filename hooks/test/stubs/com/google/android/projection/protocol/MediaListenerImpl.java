package com.google.android.projection.protocol;
/** Off-car stand-in: the app's own listener has the same shape; the library's entry (…Callback) goes first. */
class MediaListenerImpl implements MediaPlaybackStatus.Listener {
    @Override public void onMediaMetadata(String song, String artist, String album, byte[] art, String list, int s, int r) {}
}
