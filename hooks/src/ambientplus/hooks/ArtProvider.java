// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.hooks;

import android.content.Context;
import android.net.Uri;
import android.os.Bundle;
import android.os.SystemClock;

import hmgapi.hook.ModContext;

/**
 * Hands covers to the Ambient+ app through its content provider (ambientplus.nowplaying), which takes them only from
 * the car's CarPlay and Android Auto apps and the Ambient+ service. Every call names its source, so one source ending
 * never takes away another's cover.
 */
final class ArtProvider implements ArtRelay.Out {
    static final Uri PROVIDER = Uri.parse("content://ambientplus.nowplaying");

    private final ModContext mod;
    private final Context context;
    private final String source, tag;

    ArtProvider(ModContext mod, Context context, String source, String tag) {
        this.mod = mod;
        this.context = context;
        this.source = source;
        this.tag = tag;
    }

    @Override
    public boolean send(byte[] art) {
        Bundle b = new Bundle();
        b.putByteArray("art", art);
        return call("art", b);
    }

    @Override
    public boolean clear() {
        return call("clear", new Bundle());
    }

    @Override
    public void log(String s) {
        mod.log(tag + ": " + s);
    }

    @Override
    public byte[] read(String path, int min, int max) {
        return ArtFiles.read(path, min, max);
    }

    @Override
    public long now() {
        return SystemClock.elapsedRealtime();
    }

    /** false if the app isn't there, refused, or failed */
    private boolean call(String method, Bundle extras) {
        extras.putString("source", source);
        try {
            Bundle r = context.getContentResolver().call(PROVIDER, method, null, extras);
            return r != null && r.getBoolean("ok", false);
        } catch (Throwable t) {   // not installed (Unknown URI), off, or its process died
            return false;
        }
    }
}
