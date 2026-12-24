// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.view.View;

import java.nio.charset.Charset;

/**
 * A QR code drawn in whole pixels, black on white with a four-module quiet zone, so a phone reads it off the screen.
 * Text too long for a code shows white only: the same words are on the screen beside it.
 */
final class QrImage extends View {
    private final Paint ink = new Paint();
    private Qr code;

    QrImage(Context c) {
        super(c);
        ink.setColor(Color.BLACK);
        setBackgroundColor(Color.WHITE);
    }

    void show(String text) {
        try {
            code = Qr.encode(text.getBytes(Charset.forName("UTF-8")));
        } catch (IllegalArgumentException e) {
            code = null;
        }
        setContentDescription("QR code of the report summary");
        invalidate();
    }

    @Override protected void onDraw(Canvas c) {
        if (code == null) return;
        int cell = Math.min(getWidth(), getHeight()) / (code.size + 8);
        if (cell <= 0) return;
        int x0 = (getWidth() - cell * code.size) / 2, y0 = (getHeight() - cell * code.size) / 2;
        for (int y = 0; y < code.size; y++)
            for (int x = 0; x < code.size; x++)
                if (code.dark(x, y)) c.drawRect(x0 + x * cell, y0 + y * cell, x0 + (x + 1) * cell, y0 + (y + 1) * cell, ink);
    }
}
