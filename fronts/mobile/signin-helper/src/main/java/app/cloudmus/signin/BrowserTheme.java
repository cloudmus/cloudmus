package app.cloudmus.signin;

import android.app.Activity;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.graphics.drawable.ShapeDrawable;
import android.graphics.drawable.shapes.OvalShape;
import android.graphics.drawable.shapes.RoundRectShape;
import android.os.Build;
import android.util.Log;
import android.util.TypedValue;

import android.widget.EditText;
import android.widget.TextView;

import org.json.JSONException;
import org.json.JSONObject;

import java.lang.reflect.Field;

// The browser in CloudMus's own look: the colors, the corners and the type of
// the app's Theme (fronts/mobile/qml/Theme.qml), as the app has them when it
// opens a link (Links.theme), the light or dark theme it has picked
// included. Every size is the app's, in dp times its `scale`, so a head unit
// gets the same large controls.
final class BrowserTheme {
    private static final String TAG = "CloudMusBrowser";
    // Where one's left unsaid (a CloudMus that doesn't send them): the dark theme.
    private static final JSONObject DARK = dark();

    final boolean dark;
    final int window;
    // The bar's, the address field's, the menu's.
    final int bar;
    final int field;
    final int menu;
    final int ink;
    final int inkTertiary;
    final int accent;
    private final float density;
    private final Typeface font;

    BrowserTheme(Activity activity, String json, float scale) {
        JSONObject colors = DARK;
        try {
            if (json != null)
                colors = new JSONObject(json);
        } catch (JSONException error) {
            Log.w(TAG, "the app's theme", error);
        }
        dark = colors.optBoolean("dark", true);
        window = color(colors, "window");
        bar = color(colors, "bar");
        field = color(colors, "field");
        menu = color(colors, "menu");
        ink = color(colors, "ink");
        inkTertiary = color(colors, "inkTertiary");
        accent = color(colors, "accent");
        density = activity.getResources().getDisplayMetrics().density * scale;
        Typeface manrope = Typeface.DEFAULT;
        try {
            manrope = Typeface.createFromAsset(activity.getAssets(), "fonts/Manrope-Regular.ttf");
        } catch (RuntimeException error) {
            Log.w(TAG, "the font", error);
        }
        font = manrope;
    }

    private static JSONObject dark() {
        try {
            return new JSONObject().put("dark", true).put("window", "#14100D").put("bar", "#1C1714")
                    .put("field", "#2E2621").put("menu", "#2E2621").put("ink", "#F5EFEA")
                    .put("inkTertiary", "#7C7167").put("accent", "#FF6A45");
        } catch (JSONException impossible) {
            throw new IllegalStateException(impossible);
        }
    }

    private static int color(JSONObject colors, String name) {
        try {
            return Color.parseColor(colors.optString(name, DARK.optString(name)));
        } catch (IllegalArgumentException error) {
            return Color.parseColor(DARK.optString(name));
        }
    }

    // Theme.dp().
    int dp(float value) {
        return Math.round(value * density);
    }

    // The app's text: Manrope, 15 dp (Theme.fontBody).
    void style(TextView text, int color) {
        text.setTypeface(font);
        text.setTextSize(TypedValue.COMPLEX_UNIT_PX, dp(15));
        text.setTextColor(color);
    }

    // The caret and the handles under it in the accent (the selection's
    // color is the field's highlight): Android's own are the system's.
    void accentCursor(EditText field) {
        GradientDrawable caret = new GradientDrawable();
        caret.setColor(accent);
        // Its height is the line's.
        caret.setSize(Math.max(2, dp(2)), -1);
        if (Build.VERSION.SDK_INT >= 29) {
            field.setTextCursorDrawable(caret);
            for (Drawable handle : new Drawable[] {field.getTextSelectHandle(), field.getTextSelectHandleLeft(),
                    field.getTextSelectHandleRight()}) {
                if (handle != null)
                    handle.mutate().setTint(accent);
            }
            return;
        }
        // Before Android 10 only the theme says which: the editor's two
        // carets, taken from it as they're first drawn, are put there
        // ahead. A head unit's Android 9 is this; without the field it's
        // left as the system has it.
        try {
            Field editor = TextView.class.getDeclaredField("mEditor");
            editor.setAccessible(true);
            Object inner = editor.get(field);
            Field carets = inner.getClass().getDeclaredField("mCursorDrawable");
            carets.setAccessible(true);
            Drawable[] both = (Drawable[]) carets.get(inner);
            for (int i = 0; i < both.length; ++i)
                both[i] = i == 0 ? caret : caret.getConstantState().newDrawable();
        } catch (ReflectiveOperationException | RuntimeException error) {
            Log.i(TAG, "the caret stays the system's: " + error);
        }
    }

    // Theme.radius, in a color.
    GradientDrawable rounded(int color) {
        GradientDrawable shape = new GradientDrawable();
        shape.setColor(color);
        shape.setCornerRadius(dp(10));
        return shape;
    }

    // The app's touch feedback, as near as Android's own ripple gets: the
    // ink, faint, spreading over the control's shape (a button's circle,
    // a menu entry's corners).
    RippleDrawable ripple(android.graphics.drawable.Drawable shape, boolean round) {
        float radius = dp(10);
        ShapeDrawable mask = new ShapeDrawable(round ? new OvalShape()
                : new RoundRectShape(new float[] {radius, radius, radius, radius, radius, radius, radius, radius},
                        null, null));
        mask.getPaint().setColor(Color.BLACK);
        return new RippleDrawable(ColorStateList.valueOf((ink & 0x00FFFFFF) | 0x33000000), shape, mask);
    }
}
