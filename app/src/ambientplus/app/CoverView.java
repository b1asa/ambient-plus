package ambientplus.app;


import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.BitmapShader;
import android.graphics.Canvas;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Shader;
import android.view.View;

import java.io.File;

/**
 * The playing song's album art, beside the colors Ambient+ takes from it: a rounded square with a hairline edge, as music
 * apps show a cover. The file is the cover the light goes by (files/nowplaying/art, ArtStore), only ever decoded
 * small: BitmapFactory picks a power-of-two step down to the size shown, so a 3000-pixel cover costs about 150 KB. It is
 * decoded again only when the file changes. Nothing is drawn while there's no cover.
 */
final class CoverView extends View {
    private static Bitmap cached;
    private static long cachedStamp;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Paint edge = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF r = new RectF();
    private final Matrix m = new Matrix();
    private final float d;
    private Bitmap bmp;

    CoverView(Context c, Bitmap b) {
        super(c);
        d = c.getResources().getDisplayMetrics().density;
        bmp = b;
        edge.setStyle(Paint.Style.STROKE);
        edge.setStrokeWidth(Math.max(1, d));
        edge.setColor(Look.night ? 0x33FFFFFF : 0x22000000);
        setContentDescription("Album art");
    }

    /** the cover in `file`, decoded at about `px` on its shorter side; null without a readable one */
    static Bitmap load(File file, int px) {
        long stamp = file.lastModified() ^ (file.length() << 20);
        if (stamp == 0 || !file.isFile()) return null;
        if (stamp == cachedStamp && cached != null) return cached;
        BitmapFactory.Options o = new BitmapFactory.Options();
        o.inJustDecodeBounds = true;
        BitmapFactory.decodeFile(file.getPath(), o);
        if (o.outWidth <= 0 || o.outHeight <= 0 || o.outWidth > 8000 || o.outHeight > 8000) return null;
        int sample = 1;
        while (Math.min(o.outWidth, o.outHeight) / (sample * 2) >= px) sample *= 2;
        BitmapFactory.Options d = new BitmapFactory.Options();
        d.inSampleSize = sample;
        d.inPreferredConfig = Bitmap.Config.RGB_565;     // half the memory; a cover this small shows no banding
        Bitmap b;
        try { b = BitmapFactory.decodeFile(file.getPath(), d); } catch (OutOfMemoryError e) { b = null; }
        if (b == null) return null;
        cached = b;
        cachedStamp = stamp;
        return b;
    }

    @Override protected void onDraw(Canvas c) {
        if (bmp == null) return;
        float w = getWidth(), h = getHeight(), rad = 8 * d;
        BitmapShader s = new BitmapShader(bmp, Shader.TileMode.CLAMP, Shader.TileMode.CLAMP);
        float scale = Math.max(w / bmp.getWidth(), h / bmp.getHeight());   // fill, centred: a non-square cover is cropped
        m.setScale(scale, scale);
        m.postTranslate((w - bmp.getWidth() * scale) / 2, (h - bmp.getHeight() * scale) / 2);
        s.setLocalMatrix(m);
        paint.setShader(s);
        r.set(0, 0, w, h);
        c.drawRoundRect(r, rad, rad, paint);
        r.inset(edge.getStrokeWidth() / 2, edge.getStrokeWidth() / 2);
        c.drawRoundRect(r, rad, rad, edge);
    }
}
