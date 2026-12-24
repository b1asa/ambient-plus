// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.testplayer;

import android.app.PendingIntent;
import android.app.Service;
import android.content.ComponentName;
import android.content.Intent;
import android.graphics.BitmapFactory;
import android.media.AudioManager;
import android.media.MediaMetadataRetriever;
import android.media.RemoteControlClient;
import android.net.Uri;
import android.os.Bundle;
import android.os.IBinder;
import android.util.Log;

/** Tells Android its song the way a 4.4 music player does. Extras: state (2 paused, 3 playing), art (a file, or "none"). */
public final class Player extends Service {
    private RemoteControlClient client;

    @Override
    public IBinder onBind(Intent i) { return null; }

    @Override
    public int onStartCommand(Intent i, int flags, int id) {
        AudioManager am = (AudioManager) getSystemService(AUDIO_SERVICE);
        if (client == null) {
            am.requestAudioFocus(null, AudioManager.STREAM_MUSIC, AudioManager.AUDIOFOCUS_GAIN);
            ComponentName buttons = new ComponentName(this, Buttons.class);
            am.registerMediaButtonEventReceiver(buttons);
            client = new RemoteControlClient(PendingIntent.getBroadcast(this, 0,
                    new Intent(Intent.ACTION_MEDIA_BUTTON).setComponent(buttons), 0));
            am.registerRemoteControlClient(client);
        }
        String art = i.getStringExtra("art");
        if (art != null) {
            RemoteControlClient.MetadataEditor e = client.editMetadata(true);
            e.putString(MediaMetadataRetriever.METADATA_KEY_TITLE, "Secret Title");
            e.putString(MediaMetadataRetriever.METADATA_KEY_ARTIST, "Secret Artist");
            if (!art.equals("none")) e.putBitmap(RemoteControlClient.MetadataEditor.BITMAP_KEY_ARTWORK, BitmapFactory.decodeFile(art));
            e.apply();
        }
        int state = i.getIntExtra("state", 0);
        if (state != 0) client.setPlaybackState(state);
        if (i.hasExtra("intrude")) intrude(i.getStringExtra("intrude"));
        if (i.hasExtra("announce")) {       // what only the car's own apps should be believed
            try {
                sendBroadcast(Announce.news(i.getStringExtra("announce"), "cover", i.getStringExtra("file")));
                Log.i("TestPlayer", "announced");
            } catch (Exception e) {
                Log.i("TestPlayer", "couldn't announce: " + e);
            }
        }
        return START_NOT_STICKY;
    }

    /** any app can call an exported provider: Ambient+'s must refuse this one */
    private void intrude(String source) {
        Bundle b = new Bundle();
        b.putString("source", source);
        String r;
        try {
            Bundle got = getContentResolver().call(Uri.parse("content://ambientplus.nowplaying"), "clear", null, b);
            r = got == null ? "refused" : "ANSWERED " + got.getBoolean("ok");
        } catch (Throwable t) {
            r = "refused (" + t + ")";
        }
        Log.i("TestPlayer", "intruder as " + source + ": " + r);
        try {       // and NEMESIS's cover listener is closed to it (HMG-API's build has none)
            Object c = startService(new Intent().setClassName("lightvibes.app", "ambientplus.app.PhoneArt"));
            r = c == null ? "not there" : "STARTED";
        } catch (Throwable t) {
            r = "refused (" + t + ")";
        }
        Log.i("TestPlayer", "intruder at the listener: " + r);
    }
}
