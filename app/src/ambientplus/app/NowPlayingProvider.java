package ambientplus.app;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.database.Cursor;
import android.net.Uri;
import android.os.Binder;
import android.os.Bundle;
import android.os.Process;
import android.util.Log;

import java.io.File;

/**
 * Where the playing song's cover is handed over: call(content://ambientplus.nowplaying, "art", null, {art: bytes,
 * source: "carplay", "androidauto" or "player"}), or "clear" with the source when it has none any more.
 * Each source is taken only from where it comes from: CarPlay's and Android Auto's from Ambient+' hooks in the car's two
 * apps for them, by their uid, and the other players' from the Ambient+ service's helper (PlayerArt), which is root.
 * Binder.getCallingUid() is checked on every call, as an exported provider can be called by any app. The cover goes to
 * files/nowplaying (ArtStore), where ambientd reads it. Nothing else: no queries, no other files.
 * On NEMESIS nothing is hooked, the phone's covers come from this app's own PhoneArt, and the provider isn't exported:
 * only root and the system get to it from outside.
 */
public final class NowPlayingProvider extends ContentProvider {
    static final String TAG = "AmbientPlus", AUTHORITY = "ambientplus.nowplaying";
    static final String DIPO = "com.daudio.app.dipo", GPM = "com.google.android.projection.sink";

    @Override
    public boolean onCreate() {
        return true;
    }

    @Override
    public synchronized Bundle call(String method, String arg, Bundle extras) {
        int uid = Binder.getCallingUid();
        String source = extras == null ? null : extras.getString("source");
        if (!allowed(uid, source)) {
            Log.w(TAG, "now playing: refused a call from uid " + uid);
            return null;
        }
        ArtStore store = new ArtStore(new File(getContext().getFilesDir(), "nowplaying"), new CoverLook());
        boolean ok;
        if ("art".equals(method)) ok = store.put(extras.getByteArray("art"), source);
        else if ("clear".equals(method)) ok = store.clear(source);
        else ok = false;
        Bundle r = new Bundle();
        r.putBoolean("ok", ok);
        return r;
    }

    private boolean allowed(int uid, String source) {
        if (!ArtStore.known(source)) return false;
        if (uid == Process.myUid()) return true;
        if (ArtStore.PLAYER.equals(source)) return uid == 0;
        String app = ArtStore.CARPLAY.equals(source) ? DIPO : GPM;
        String[] p = getContext().getPackageManager().getPackagesForUid(uid);
        if (p != null) for (String s : p) if (app.equals(s)) return true;
        return false;
    }

    @Override
    public Cursor query(Uri uri, String[] projection, String selection, String[] args, String sortOrder) {
        return null;
    }

    @Override
    public String getType(Uri uri) {
        return null;
    }

    @Override
    public Uri insert(Uri uri, ContentValues values) {
        return null;
    }

    @Override
    public int delete(Uri uri, String selection, String[] args) {
        return 0;
    }

    @Override
    public int update(Uri uri, ContentValues values, String selection, String[] args) {
        return 0;
    }
}
