package app.cloudmus.signin;

import android.app.Activity;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;

import org.json.JSONObject;
import org.mozilla.geckoview.AllowOrDeny;
import org.mozilla.geckoview.GeckoResult;
import org.mozilla.geckoview.GeckoRuntime;
import org.mozilla.geckoview.GeckoRuntimeSettings;
import org.mozilla.geckoview.GeckoSession;
import org.mozilla.geckoview.GeckoSessionSettings;
import org.mozilla.geckoview.GeckoView;

import java.util.List;

// CloudMus's links on a device with no browser of its own (a head unit's):
// a plain browser, in CloudMus's look (BrowserChrome): an address that can be
// typed, and a menu with back, forward, reload and the zoom; a pull down
// reloads. The other mode of this app is the sign-in (SignInActivity).
//
// Where the sign-in leaves nothing behind, this keeps its cookies: a context
// of its own in the engine, so signing in never touches them, nor they the
// sign-in.
//
// Started by CloudMus with the page to open; anyone may start it, as any
// browser may be.
public final class BrowserActivity extends Activity implements Extension.Listener {
    private static final String TAG = "CloudMusBrowser";
    static final String EXTRA_URL = "url";
    // The player's scale (its Theme.scale): the page's 100 %.
    static final String EXTRA_SCALE = "scale";
    // The app's colors (Links.theme), as JSON: the browser looks as it does.
    static final String EXTRA_THEME = "theme";
    // The cookies and the rest of what pages keep live in this context.
    private static final String CONTEXT = "browser";
    // Where what isn't an address goes to be searched for.
    private static final String SEARCH = "https://duckduckgo.com/?q=";
    // The extension sets the zoom and takes the browser off the sign-in's
    // proxy; without it the page loads all the same, in a while.
    private static final long EXTENSION_MS = 5000;

    private final Handler timer = new Handler(Looper.getMainLooper());
    private GeckoSession session;
    private BrowserChrome chrome;
    private PageZoom zoom;
    private String url;
    private boolean loaded;
    private boolean canGoBack;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        url = getIntent().getStringExtra(EXTRA_URL);
        if (url == null && getIntent().getData() != null)
            url = getIntent().getData().toString();
        if (url == null || !isPage(url)) {
            Log.w(TAG, "nothing to open");
            finish();
            return;
        }
        float scale = Math.max(0.5f, getIntent().getFloatExtra(EXTRA_SCALE, 1));
        BrowserTheme theme = new BrowserTheme(this, getIntent().getStringExtra(EXTRA_THEME), scale);
        GeckoRuntime runtime = Engine.runtime(this, scale);
        // Pages in the theme the app has, where they have one of their own.
        runtime.getSettings().setPreferredColorScheme(theme.dark
                ? GeckoRuntimeSettings.COLOR_SCHEME_DARK : GeckoRuntimeSettings.COLOR_SCHEME_LIGHT);
        // A scale changed since the runtime was made: the rest goes in its zoom.
        zoom = new PageZoom(this, scale / Engine.scale(), Extension::zoom);
        chrome = new BrowserChrome(this, theme, zoom, new BrowserChrome.Actions() {
            @Override
            public void close() {
                finish();
            }

            @Override
            public void back() {
                if (session != null)
                    session.goBack();
            }

            @Override
            public void forward() {
                if (session != null)
                    session.goForward();
            }

            @Override
            public void reload() {
                if (session != null)
                    session.reload();
            }

            @Override
            public void go(String typed) {
                String target = target(typed);
                if (target != null && isPage(target) && session != null)
                    session.loadUri(target);
            }
        }, true, null);
        GeckoView view = new GeckoView(this);
        view.coverUntilFirstPaint(theme.window);
        setContentView(chrome.build(view));
        session = new GeckoSession(new GeckoSessionSettings.Builder().contextId(CONTEXT).build());
        session.setProgressDelegate(new Progress());
        session.setNavigationDelegate(new Navigation());
        session.setPromptDelegate(new PagePrompts(this));
        session.setScrollDelegate(chrome.scrollDelegate());
        session.open(runtime);
        view.setSession(session);
        Log.i(TAG, "browse " + Uri.parse(url).getHost());
        // Directly, not the way the last sign-in went out.
        Extension.attach(runtime, this);
        Extension.connect(null, zoom.factor());
        timer.postDelayed(this::load, EXTENSION_MS);
    }

    private void load() {
        if (!loaded && session != null) {
            loaded = true;
            session.loadUri(url);
        }
    }

    @Override
    public void connected() {
        load();
    }

    @Override
    public void refused(String error) {
        load();
    }

    @Override
    public void failed() {
        load();
    }

    @Override
    public void cookies(JSONObject cookies) {
    }

    // Only pages: an app link (intent://, market://) leads nowhere here.
    private static boolean isPage(String url) {
        String scheme = Uri.parse(url).getScheme();
        return "https".equals(scheme) || "http".equals(scheme) || "about".equals(scheme)
                || "data".equals(scheme) || "blob".equals(scheme);
    }

    // What was typed in the address field: an address as it is, a bare host
    // with https, anything else a search.
    static String target(String typed) {
        String text = typed.trim();
        if (text.isEmpty())
            return null;
        if (text.matches("^[a-zA-Z][a-zA-Z0-9+.-]*:.*") && !text.matches("^[^/\\s]+:\\d+(/.*)?$"))
            return text;
        if (!text.contains(" ") && (text.contains(".") || text.startsWith("localhost")))
            return "https://" + text;
        return SEARCH + Uri.encode(text);
    }

    private final class Progress implements GeckoSession.ProgressDelegate {
        @Override
        public void onPageStart(GeckoSession from, String url) {
            chrome.loading();
        }

        @Override
        public void onProgressChange(GeckoSession from, int percent) {
            chrome.setProgress(percent);
        }

        @Override
        public void onPageStop(GeckoSession from, boolean success) {
            chrome.loaded();
        }
    }

    private final class Navigation implements GeckoSession.NavigationDelegate {
        private boolean forward;

        @Override
        public void onLocationChange(GeckoSession from, String url,
                List<GeckoSession.PermissionDelegate.ContentPermission> permissions, Boolean hasUserGesture) {
            chrome.setAddress(url);
        }

        @Override
        public void onCanGoBack(GeckoSession from, boolean can) {
            canGoBack = can;
            chrome.setCanGo(can, forward);
        }

        @Override
        public void onCanGoForward(GeckoSession from, boolean can) {
            forward = can;
            chrome.setCanGo(canGoBack, can);
        }

        @Override
        public GeckoResult<AllowOrDeny> onLoadRequest(GeckoSession from, LoadRequest request) {
            return isPage(request.uri) ? GeckoResult.allow() : GeckoResult.deny();
        }

        // A new window goes in this one: there's one page to see.
        @Override
        public GeckoResult<GeckoSession> onNewSession(GeckoSession from, String uri) {
            if (session != null && isPage(uri))
                session.loadUri(uri);
            return null;
        }
    }

    @Override
    public void onBackPressed() {
        if (session != null && canGoBack)
            session.goBack();
        else
            finish();
    }

    @Override
    protected void onDestroy() {
        timer.removeCallbacksAndMessages(null);
        Extension.detach(this);
        if (session != null) {
            session.close();
            session = null;
        }
        super.onDestroy();
    }
}
