package app.cloudmus.mobile;

import android.app.Activity;
import android.content.SharedPreferences;
import android.content.res.ColorStateList;
import android.content.res.TypedArray;
import android.view.Gravity;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.text.NumberFormat;

// The sign-in page's zoom buttons on the bar: −, the zoom (tapped: back to
// 100 %), +. 100 % is `base`, what the page's own scale doesn't already make
// up of the player's; the user's choice on top of it is kept for the next
// sign-in. The same as CloudMus Sign-in's (signin-helper's PageZoom).
final class PageZoom {
    interface Listener {
        void changed(float factor);
    }

    private static final int MIN = 50;
    private static final int MAX = 300;
    private static final int STEP = 10;
    private static final String PREFERENCES = "page";
    private static final String KEY = "zoom";

    private final Activity activity;
    private final float base;
    private final Listener listener;
    private final SharedPreferences preferences;
    private int percent;
    private TextView minus;
    private TextView label;
    private TextView plus;

    PageZoom(Activity activity, float base, Listener listener) {
        this.activity = activity;
        this.base = base;
        this.listener = listener;
        preferences = activity.getSharedPreferences(PREFERENCES, Activity.MODE_PRIVATE);
        percent = Math.max(MIN, Math.min(MAX, preferences.getInt(KEY, 100)));
    }

    // What the page is zoomed by, CSS zoom.
    float factor() {
        return base * percent / 100f;
    }

    void addButtons(LinearLayout bar, ColorStateList color) {
        float dp = activity.getResources().getDisplayMetrics().density;
        minus = button("−", 24, color, () -> set(percent - STEP));
        label = button("", 15, color, () -> set(100));
        plus = button("+", 24, color, () -> set(percent + STEP));
        bar.addView(minus, new LinearLayout.LayoutParams((int) (56 * dp), (int) (56 * dp)));
        bar.addView(label, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, (int) (56 * dp)));
        bar.addView(plus, new LinearLayout.LayoutParams((int) (56 * dp), (int) (56 * dp)));
        show();
    }

    private TextView button(String text, int size, ColorStateList color, Runnable action) {
        TextView button = new TextView(activity);
        button.setText(text);
        button.setTextSize(size);
        button.setTextColor(color);
        button.setGravity(Gravity.CENTER);
        int padding = (int) (8 * activity.getResources().getDisplayMetrics().density);
        button.setPadding(padding, 0, padding, 0);
        TypedArray values = activity.obtainStyledAttributes(
                new int[] {android.R.attr.selectableItemBackgroundBorderless});
        try {
            button.setBackground(values.getDrawable(0));
        } finally {
            values.recycle();
        }
        button.setClickable(true);
        button.setOnClickListener(view -> action.run());
        return button;
    }

    private void set(int value) {
        value = Math.max(MIN, Math.min(MAX, value));
        if (value == percent)
            return;
        percent = value;
        preferences.edit().putInt(KEY, percent).apply();
        show();
        listener.changed(factor());
    }

    private void show() {
        label.setText(NumberFormat.getPercentInstance().format(percent / 100.0));
        minus.setEnabled(percent > MIN);
        minus.setAlpha(percent > MIN ? 1f : 0.4f);
        plus.setEnabled(percent < MAX);
        plus.setAlpha(percent < MAX ? 1f : 0.4f);
    }
}
