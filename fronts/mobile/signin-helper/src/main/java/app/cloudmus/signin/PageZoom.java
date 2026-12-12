package app.cloudmus.signin;

import android.app.Activity;
import android.content.SharedPreferences;

// The pages' zoom: 100 % is `base`, what the page's own scale doesn't
// already make up of the player's; the user's choice on top of it is kept for
// the next page, the browser's and the sign-in's alike. Its buttons are in
// the menu (BrowserChrome). The same as CloudMus's own
// (app.cloudmus.mobile.PageZoom).
final class PageZoom {
    interface Listener {
        void changed(float factor);
    }

    static final int MIN = 50;
    static final int MAX = 300;
    private static final int STEP = 10;
    private static final String PREFERENCES = "page";
    private static final String KEY = "zoom";

    private final float base;
    private final Listener listener;
    private final SharedPreferences preferences;
    private int percent;

    PageZoom(Activity activity, float base, Listener listener) {
        this.base = base;
        this.listener = listener;
        preferences = activity.getSharedPreferences(PREFERENCES, Activity.MODE_PRIVATE);
        percent = Math.max(MIN, Math.min(MAX, preferences.getInt(KEY, 100)));
    }

    // What the page is zoomed by, CSS zoom.
    float factor() {
        return base * percent / 100f;
    }

    int percent() {
        return percent;
    }

    void bigger() {
        set(percent + STEP);
    }

    void smaller() {
        set(percent - STEP);
    }

    void reset() {
        set(100);
    }

    private void set(int value) {
        value = Math.max(MIN, Math.min(MAX, value));
        if (value == percent)
            return;
        percent = value;
        preferences.edit().putInt(KEY, percent).apply();
        listener.changed(factor());
    }
}
