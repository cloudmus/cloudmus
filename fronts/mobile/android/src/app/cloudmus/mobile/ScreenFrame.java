package app.cloudmus.mobile;

import android.app.Activity;
import android.content.Context;
import android.content.pm.ActivityInfo;
import android.graphics.Color;
import android.system.ErrnoException;
import android.system.Os;
import android.util.DisplayMetrics;
import android.view.View;

// Developer tools' "Screen": the app drawn as on a head unit's Full HD screen,
// to see on a phone how it comes out there. Sideways and without the system's
// bars, in a 16:9 frame in the middle, and scaled so that the frame is 1920x1080
// to the views, at a head unit's density of 1. A phone 1080 pixels across shows
// it pixel for pixel. A head unit's own bars take some of its screen: as much
// at each side of the frame is left black, and the app gets the rest.
final class ScreenFrame {
    private static final String TAG = "ScreenFrame";
    private static final String PREFS = "developer";
    private static final String KEY = "screenFrame";
    private static final String FULL_HD = "fullhd";
    private static final int WIDTH = 1920;
    private static final int HEIGHT = 1080;

    // The bars' sides, in the order of bars(), and what each is unless set: a
    // GWM unit's bar at the left. And the most of each that leaves the app
    // enough room to get back here.
    private static final String[] BARS = {"barTop", "barBottom", "barLeft", "barRight"};
    private static final int[] BAR_DEFAULTS = {0, 0, 128, 0};
    private static final int[] BAR_LIMITS = {300, 300, 500, 500};

    // As this start of the screen has it: a change takes a restart.
    private static boolean on;
    // In the frame's pixels, likewise.
    private static int[] bars = new int[4];
    // The black under Qt's view, in the screen's pixels.
    private static int below;

    private ScreenFrame() {
    }

    // What's chosen: "" the device's own screen, or "fullhd".
    static String chosen(Context context) {
        return context.getSharedPreferences(PREFS, Context.MODE_PRIVATE).getString(KEY, "");
    }

    static void choose(Context context, String frame) {
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit().putString(KEY, frame).apply();
    }

    // "<top> <bottom> <left> <right>", in the frame's pixels.
    static String bars(Context context) {
        int[] chosen = chosenBars(context);
        return chosen[0] + " " + chosen[1] + " " + chosen[2] + " " + chosen[3];
    }

    // `side`: 0 to 3, as bars() lists them.
    static void chooseBar(Context context, int side, int size) {
        if (side < 0 || side >= BARS.length)
            return;
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit()
            .putInt(BARS[side], Math.max(0, Math.min(size, BAR_LIMITS[side]))).apply();
    }

    private static int[] chosenBars(Context context) {
        android.content.SharedPreferences prefs = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        int[] chosen = new int[BARS.length];
        for (int i = 0; i < BARS.length; ++i)
            chosen[i] = prefs.getInt(BARS[i], BAR_DEFAULTS[i]);
        return chosen;
    }

    static int below() {
        return below;
    }

    static boolean on() {
        return on;
    }

    // Before Qt starts: it reads its scale then.
    static void setUp(Activity activity) {
        on = FULL_HD.equals(chosen(activity));
        if (!on)
            return;
        bars = chosenBars(activity);
        activity.setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
        DisplayMetrics screen = new DisplayMetrics();
        activity.getWindowManager().getDefaultDisplay().getRealMetrics(screen);
        int longSide = Math.max(screen.widthPixels, screen.heightPixels);
        int shortSide = Math.min(screen.widthPixels, screen.heightPixels);
        int height = Math.min(shortSide, longSide * HEIGHT / WIDTH);
        float scale = height / (HEIGHT * activity.getResources().getDisplayMetrics().density);
        try {
            Os.setenv("QT_SCALE_FACTOR", Float.toString(scale), true);
        } catch (ErrnoException error) {
            CmLog.e(TAG, "set the scale", error);
        }
        CmLog.i(TAG, "Full HD frame, " + height + " px high, Qt scale " + scale + ", bars " + bars(activity));
    }

    // After Qt has put its view in: kept to the frame, black around it.
    static void apply(Activity activity) {
        if (!on)
            return;
        View content = activity.findViewById(android.R.id.content);
        content.setBackgroundColor(Color.BLACK);
        content.addOnLayoutChangeListener((view, l, t, r, b, oldL, oldT, oldR, oldB) -> {
            int width = Math.min(r - l, (b - t) * WIDTH / HEIGHT);
            int sides = (r - l - width) / 2;
            int ends = (b - t - width * HEIGHT / WIDTH) / 2;
            // Of the screen's pixels to one of the frame's.
            float pixel = width / (float) WIDTH;
            int top = ends + Math.round(bars[0] * pixel);
            int bottom = ends + Math.round(bars[1] * pixel);
            int left = sides + Math.round(bars[2] * pixel);
            int right = sides + Math.round(bars[3] * pixel);
            below = bottom;
            if (left != view.getPaddingLeft() || top != view.getPaddingTop() || right != view.getPaddingRight()
                || bottom != view.getPaddingBottom())
                // Not during this layout: it would be ignored.
                view.post(() -> view.setPadding(left, top, right, bottom));
        });
    }
}
