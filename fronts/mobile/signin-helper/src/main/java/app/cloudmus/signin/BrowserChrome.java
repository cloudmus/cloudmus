package app.cloudmus.signin;

import android.app.Activity;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.text.InputType;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.animation.DecelerateInterpolator;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.EditText;
import android.widget.ImageButton;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.PopupWindow;
import android.widget.ProgressBar;
import android.widget.TextView;

import androidx.swiperefreshlayout.widget.SwipeRefreshLayout;

import org.mozilla.geckoview.GeckoSession;
import org.mozilla.geckoview.GeckoView;

import java.text.NumberFormat;

// What the browser and the sign-in both show, in CloudMus's own look
// (BrowserTheme): a bar with close, the address and a menu (back, forward,
// reload, the page's zoom), the page's progress and the page, which a pull
// down reloads. The address is typed in the browser and only shown in the
// sign-in, where the user is about to enter a password and should see where.
final class BrowserChrome {
    interface Actions {
        void close();

        void back();

        void forward();

        void reload();

        // What was typed in the address, in a browser.
        void go(String typed);
    }

    private final Activity activity;
    private final BrowserTheme theme;
    private final PageZoom zoom;
    private final Actions actions;
    private final boolean typed;
    private final String hint;
    private EditText address;
    private ProgressBar progress;
    private SwipeRefreshLayout refresh;
    private boolean canGoBack;
    private boolean canGoForward;
    private int scrolled;

    // `typed`: the address can be typed (a browser's). `hint` is what's in it
    // before there is a page.
    BrowserChrome(Activity activity, BrowserTheme theme, PageZoom zoom, Actions actions, boolean typed,
            String hint) {
        this.activity = activity;
        this.theme = theme;
        this.zoom = zoom;
        this.actions = actions;
        this.typed = typed;
        this.hint = hint;
        paintSystemBars();
    }

    // The system's bars in the app's colors, their icons dark or light to suit.
    private void paintSystemBars() {
        Window window = activity.getWindow();
        window.setStatusBarColor(theme.bar);
        window.setNavigationBarColor(theme.window);
        int flags = window.getDecorView().getSystemUiVisibility();
        int light = View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR | View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR;
        window.getDecorView().setSystemUiVisibility(theme.dark ? flags & ~light : flags | light);
    }

    // The screen: the bar, then the page.
    View build(GeckoView view) {
        LinearLayout root = new LinearLayout(activity);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setFitsSystemWindows(true);
        root.setBackgroundColor(theme.bar);

        LinearLayout bar = new LinearLayout(activity);
        bar.setGravity(Gravity.CENTER_VERTICAL);
        bar.setPadding(theme.dp(4), 0, theme.dp(4), 0);
        int side = theme.dp(48);
        ImageButton close = button(R.drawable.ic_close, activity.getString(android.R.string.cancel),
                actions::close);
        ImageButton more = button(R.drawable.ic_more_vert, activity.getString(R.string.browser_menu), null);
        more.setOnClickListener(v -> showMenu(more));
        address = new EditText(activity);
        address.setSingleLine(true);
        theme.style(address, theme.ink);
        address.setBackground(theme.rounded(theme.field));
        address.setPadding(theme.dp(14), 0, theme.dp(14), 0);
        if (typed) {
            address.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
            address.setImeOptions(EditorInfo.IME_ACTION_GO | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
            address.setSelectAllOnFocus(true);
            address.setHighlightColor((theme.accent & 0x00FFFFFF) | 0x55000000);
            theme.accentCursor(address);
            address.setOnEditorActionListener((field, action, event) -> {
                if (action == EditorInfo.IME_ACTION_GO
                        || (event != null && event.getKeyCode() == KeyEvent.KEYCODE_ENTER)) {
                    actions.go(address.getText().toString());
                    address.clearFocus();
                    InputMethodManager input = (InputMethodManager) activity.getSystemService(
                            Activity.INPUT_METHOD_SERVICE);
                    if (input != null)
                        input.hideSoftInputFromWindow(address.getWindowToken(), 0);
                    return true;
                }
                return false;
            });
            // Left alone, the field shows what's loaded, not what was typed in it.
            address.setOnFocusChangeListener((field, focused) -> {
                if (!focused)
                    address.setSelection(0);
            });
        } else {
            // Only to be read: no keyboard, no caret.
            address.setKeyListener(null);
            address.setFocusable(false);
            address.setCursorVisible(false);
            address.setLongClickable(false);
        }
        address.setHint(hint);
        address.setHintTextColor(theme.inkTertiary);
        bar.addView(close, new LinearLayout.LayoutParams(side, side));
        LinearLayout.LayoutParams field = new LinearLayout.LayoutParams(0, theme.dp(40), 1);
        field.setMargins(theme.dp(4), 0, theme.dp(4), 0);
        bar.addView(address, field);
        bar.addView(more, new LinearLayout.LayoutParams(side, side));
        root.addView(bar, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, theme.dp(56)));

        LinearLayout page = new LinearLayout(activity);
        page.setOrientation(LinearLayout.VERTICAL);
        page.setBackgroundColor(theme.window);
        progress = new ProgressBar(activity, null, android.R.attr.progressBarStyleHorizontal);
        progress.setProgressTintList(ColorStateList.valueOf(theme.accent));
        progress.setProgressBackgroundTintList(ColorStateList.valueOf(Color.TRANSPARENT));
        page.addView(progress, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, theme.dp(3)));
        // Pulled down from the top of the page: reloads it.
        refresh = new SwipeRefreshLayout(activity);
        refresh.setColorSchemeColors(theme.accent);
        refresh.setProgressBackgroundColorSchemeColor(theme.menu);
        refresh.setOnChildScrollUpCallback((parent, child) -> scrolled > 0);
        refresh.setOnRefreshListener(actions::reload);
        refresh.addView(view, new ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT));
        page.addView(refresh, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        root.addView(page, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        Chrome.keepAboveKeyboard(root, page);
        return root;
    }

    // What's loaded: what's shown, unless it's being typed over.
    void setAddress(String url) {
        if (url != null && !address.hasFocus())
            address.setText(url);
    }

    void setProgress(int percent) {
        progress.setProgress(percent);
        progress.setVisibility(percent < 100 ? View.VISIBLE : View.INVISIBLE);
    }

    void loading() {
        progress.setVisibility(View.VISIBLE);
    }

    void loaded() {
        progress.setVisibility(View.INVISIBLE);
        refresh.setRefreshing(false);
    }

    void setCanGo(boolean back, boolean forward) {
        canGoBack = back;
        canGoForward = forward;
    }

    // The page's scroll, from the top: only at the top does a pull reload.
    GeckoSession.ScrollDelegate scrollDelegate() {
        return new GeckoSession.ScrollDelegate() {
            @Override
            public void onScrollChanged(GeckoSession from, int scrollX, int scrollY) {
                scrolled = scrollY;
            }
        };
    }

    // Back, forward, reload and the zoom: out of the bar's way, where the
    // address needs the room; the app's menu (DropMenu), with its icons.
    // What can be gone back to is looked at as it opens.
    private void showMenu(View anchor) {
        LinearLayout panel = new LinearLayout(activity);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setPadding(theme.dp(4), theme.dp(4), theme.dp(4), theme.dp(4));
        panel.setMinimumWidth(theme.dp(200));
        PopupWindow menu = new PopupWindow(panel, ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, true);
        // Raised over the page: its shadow is what sets it apart, in the light
        // theme most.
        menu.setBackgroundDrawable(theme.rounded(theme.menu));
        menu.setElevation(theme.dp(8));
        menu.setOutsideTouchable(true);
        entry(panel, menu, R.drawable.ic_arrow_back, R.string.browser_back, canGoBack, actions::back);
        entry(panel, menu, R.drawable.ic_arrow_forward, R.string.browser_forward, canGoForward, actions::forward);
        entry(panel, menu, R.drawable.ic_refresh, R.string.browser_reload, true, actions::reload);
        zoomRow(panel);
        menu.showAsDropDown(anchor, 0, 0, Gravity.END);
        // Each entry comes in after the one before: fades in, sliding down.
        for (int i = 0; i < panel.getChildCount(); ++i) {
            View item = panel.getChildAt(i);
            float shown = item.getAlpha();
            item.setAlpha(0);
            item.setTranslationY(-theme.dp(8));
            item.animate().alpha(shown).translationY(0).setStartDelay(60 + i * 35L).setDuration(200)
                    .setInterpolator(new DecelerateInterpolator()).start();
        }
    }

    private void entry(LinearLayout panel, PopupWindow menu, int icon, int label, boolean enabled,
            Runnable action) {
        LinearLayout row = new LinearLayout(activity);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(theme.dp(12), 0, theme.dp(12), 0);
        row.setBackground(theme.ripple(null, false));
        ImageView picture = new ImageView(activity);
        picture.setImageResource(icon);
        picture.setImageTintList(ColorStateList.valueOf(theme.ink));
        row.addView(picture, new LinearLayout.LayoutParams(theme.dp(22), theme.dp(22)));
        TextView text = new TextView(activity);
        text.setText(label);
        text.setSingleLine(true);
        theme.style(text, theme.ink);
        LinearLayout.LayoutParams at = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1);
        at.setMargins(theme.dp(14), 0, theme.dp(8), 0);
        row.addView(text, at);
        // As the app's: faint, and nothing to press.
        row.setAlpha(enabled ? 1f : 0.4f);
        if (enabled) {
            row.setOnClickListener(v -> {
                menu.dismiss();
                action.run();
            });
        }
        panel.addView(row, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, theme.dp(48)));
    }

    // −, the zoom (tapped: back to 100 %), +: the menu stays, to go on.
    private void zoomRow(LinearLayout panel) {
        LinearLayout row = new LinearLayout(activity);
        row.setGravity(Gravity.CENTER_VERTICAL);
        TextView label = new TextView(activity);
        label.setGravity(Gravity.CENTER);
        label.setSingleLine(true);
        theme.style(label, theme.ink);
        label.setBackground(theme.ripple(null, false));
        ImageView minus = zoomButton(R.drawable.ic_remove, activity.getString(R.string.browser_zoom_out));
        ImageView plus = zoomButton(R.drawable.ic_add, activity.getString(R.string.browser_zoom_in));
        Runnable show = () -> {
            label.setText(NumberFormat.getPercentInstance().format(zoom.percent() / 100.0));
            minus.setAlpha(zoom.percent() > PageZoom.MIN ? 1f : 0.4f);
            plus.setAlpha(zoom.percent() < PageZoom.MAX ? 1f : 0.4f);
        };
        minus.setOnClickListener(v -> {
            zoom.smaller();
            show.run();
        });
        plus.setOnClickListener(v -> {
            zoom.bigger();
            show.run();
        });
        label.setOnClickListener(v -> {
            zoom.reset();
            show.run();
        });
        show.run();
        int side = theme.dp(48);
        row.addView(minus, new LinearLayout.LayoutParams(side, side));
        row.addView(label, new LinearLayout.LayoutParams(0, side, 1));
        row.addView(plus, new LinearLayout.LayoutParams(side, side));
        panel.addView(row, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, side));
    }

    private ImageView zoomButton(int icon, String description) {
        ImageView button = new ImageView(activity);
        button.setImageResource(icon);
        button.setImageTintList(ColorStateList.valueOf(theme.ink));
        button.setScaleType(ImageView.ScaleType.FIT_CENTER);
        int pad = theme.dp(12);
        button.setPadding(pad, pad, pad, pad);
        button.setBackground(theme.ripple(null, false));
        button.setContentDescription(description);
        return button;
    }

    // A round icon button on the bar (IconButton).
    private ImageButton button(int icon, String description, Runnable action) {
        ImageButton button = new ImageButton(activity);
        button.setImageResource(icon);
        button.setImageTintList(ColorStateList.valueOf(theme.ink));
        button.setScaleType(ImageView.ScaleType.FIT_CENTER);
        int pad = theme.dp(12);
        button.setPadding(pad, pad, pad, pad);
        button.setBackground(theme.ripple(null, true));
        button.setContentDescription(description);
        if (action != null)
            button.setOnClickListener(v -> action.run());
        return button;
    }
}
