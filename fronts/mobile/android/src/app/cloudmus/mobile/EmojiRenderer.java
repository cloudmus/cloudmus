package app.cloudmus.mobile;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;

import java.io.ByteArrayOutputStream;

// Renders a color emoji glyph with Android's native text stack. Android 13+
// ships NotoColorEmoji in COLRv1 vector format, which Qt 6.7's FreeType
// renderer cannot draw, leaving QML Text blank. Called off the UI thread by
// Ui::EmojiImageProvider.
final class EmojiRenderer {
    private static final String TAG = "EmojiRenderer";

    private EmojiRenderer() {
    }

    @SuppressWarnings("unused")
    static byte[] render(String emoji, int side) {
        if (emoji == null || emoji.isEmpty() || side <= 0)
            return new byte[0];
        final int clamped = Math.max(16, Math.min(side, 256));
        Bitmap bitmap = Bitmap.createBitmap(clamped, clamped, Bitmap.Config.ARGB_8888);
        try {
            Canvas canvas = new Canvas(bitmap);
            Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG);
            paint.setColor(Color.WHITE);
            paint.setTextAlign(Paint.Align.CENTER);
            paint.setTextSize(clamped * 0.78f);

            Paint.FontMetrics fm = paint.getFontMetrics();
            float textWidth = paint.measureText(emoji);
            float textHeight = fm.descent - fm.ascent;
            float maxDim = Math.max(textWidth, textHeight);
            if (maxDim > clamped * 0.92f && maxDim > 0f) {
                paint.setTextSize(paint.getTextSize() * (clamped * 0.92f / maxDim));
                fm = paint.getFontMetrics();
            }

            float cx = clamped / 2.0f;
            float baseline = clamped / 2.0f - (fm.ascent + fm.descent) / 2.0f;
            canvas.drawText(emoji, cx, baseline, paint);

            ByteArrayOutputStream out = new ByteArrayOutputStream();
            if (!bitmap.compress(Bitmap.CompressFormat.PNG, 100, out))
                return new byte[0];
            return out.toByteArray();
        } catch (RuntimeException error) {
            CmLog.e(TAG, "render", error);
            return new byte[0];
        } finally {
            bitmap.recycle();
        }
    }
}
