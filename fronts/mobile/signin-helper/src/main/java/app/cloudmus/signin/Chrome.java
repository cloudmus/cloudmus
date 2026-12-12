package app.cloudmus.signin;

import android.app.Activity;
import android.content.res.ColorStateList;
import android.content.res.TypedArray;
import android.graphics.Rect;
import android.view.View;

// What the sign-in's and the browser's screens share.
final class Chrome {
    private Chrome() {
    }

    // adjustResize makes room for the keyboard by shrinking the window, and
    // Gecko then scrolls the field into view. A keyboard that doesn't resize
    // it (some head unit's own) would still cover the page: what of the
    // window it hides goes under the page as padding. Nothing on a device
    // that resizes.
    static void keepAboveKeyboard(View root, View page) {
        Rect visible = new Rect();
        int[] at = new int[2];
        root.getViewTreeObserver().addOnGlobalLayoutListener(() -> {
            root.getWindowVisibleDisplayFrame(visible);
            root.getLocationOnScreen(at);
            int bottom = at[1] + root.getHeight() - root.getPaddingBottom();
            int covered = Math.max(0, bottom - visible.bottom);
            if (page.getPaddingBottom() != covered)
                page.setPadding(0, 0, 0, covered);
        });
    }

    // The theme's own color for text: a TextView made in code gets a fainter
    // one.
    static ColorStateList primaryText(Activity activity) {
        TypedArray values = activity.obtainStyledAttributes(new int[] {android.R.attr.textColorPrimary});
        try {
            return values.getColorStateList(0);
        } finally {
            values.recycle();
        }
    }
}
