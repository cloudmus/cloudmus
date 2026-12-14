package app.cloudmus.signin;

import android.app.Activity;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;
import org.mozilla.geckoview.AllowOrDeny;
import org.mozilla.geckoview.GeckoResult;
import org.mozilla.geckoview.GeckoRuntime;
import org.mozilla.geckoview.GeckoRuntimeSettings;
import org.mozilla.geckoview.GeckoSession;
import org.mozilla.geckoview.GeckoView;
import org.mozilla.geckoview.StorageController;

import java.util.HashSet;
import java.util.List;
import java.util.Set;

// CloudMus Sign-in: a source's `browser` sign-in method (docs/protocol.md
// §10.2) in GeckoView, for a device whose own WebView is too old for the
// sign-in page (a head unit's). CloudMus starts it for a result, as it would
// its own SignInWebActivity, and gets the same answer: the final address, the
// User-Agent and the Cookie header of each of the method's cookieUrls. It
// knows no service: everything comes from the method.
//
// Only CloudMus, signed with this app's own key, may ask: the answer is a
// signed-in session.
//
// The cookies come from a built-in WebExtension (assets/extension, Extension):
// GeckoView has no cookie API of its own, and a session's are httpOnly. The
// screen is the browser's (BrowserChrome), the address only shown.
public final class SignInActivity extends Activity implements Extension.Listener {
    private static final String TAG = "CloudMusSignIn";
    private static final String CALLER = "app.cloudmus.mobile";
    // The main app's SignInHelperActivity names these.
    static final String EXTRA_METHOD = "method";
    static final String EXTRA_TITLE = "title";
    // The app's colors (Links.theme), as JSON: this looks as the browser does.
    static final String EXTRA_THEME = "theme";
    // The player's scale (its Theme.scale): the page's 100 %.
    static final String EXTRA_SCALE = "scale";
    static final String EXTRA_RESULT = "result";

    private static final long EXTENSION_MS = 30 * 1000;

    // One per process, as GeckoView allows (Engine).
    private static GeckoRuntime runtime;

    private JSONObject method;
    private GeckoSession session;
    private BrowserChrome chrome;
    private PageZoom zoom;
    private boolean canGoBack;
    private boolean canGoForward;
    private boolean answered;
    private String lastUrl = "";
    private String signInUrl;
    // The method's doneUrlPrefix was reached: the next cookies end it.
    private String doneUrl;
    private boolean cleared;
    private boolean connected;
    private boolean loaded;
    private final Handler timer = new Handler(Looper.getMainLooper());
    private final Runnable giveUp = () -> {
        Log.e(TAG, "no answer from the extension");
        answer(null);
    };

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        if (!trustedCaller()) {
            finish();
            return;
        }
        String url;
        try {
            method = new JSONObject(String.valueOf(getIntent().getStringExtra(EXTRA_METHOD)));
            url = method.getString("url");
        } catch (JSONException error) {
            Log.e(TAG, "no sign-in method", error);
            answer(null);
            return;
        }
        // Sign-in pages only over an encrypted connection.
        if (!"https".equals(Uri.parse(url).getScheme())) {
            Log.w(TAG, "not https: " + Uri.parse(url).getScheme());
            answer(null);
            return;
        }
        float scale = Math.max(0.5f, getIntent().getFloatExtra(EXTRA_SCALE, 1));
        runtime = Engine.runtime(this, scale);
        BrowserTheme theme = new BrowserTheme(this, getIntent().getStringExtra(EXTRA_THEME), scale);
        // The page in the app's theme, where it has one of its own.
        runtime.getSettings().setPreferredColorScheme(theme.dark
                ? GeckoRuntimeSettings.COLOR_SCHEME_DARK : GeckoRuntimeSettings.COLOR_SCHEME_LIGHT);
        // A scale changed since the runtime was made: the rest goes in its zoom.
        zoom = new PageZoom(this, scale / Engine.scale(), Extension::zoom);
        // The address is only shown: where the user is about to type a password.
        chrome = new BrowserChrome(this, theme, zoom, new BrowserChrome.Actions() {
            @Override
            public void close() {
                answer(null);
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
            }
        }, false, getIntent().getStringExtra(EXTRA_TITLE));
        GeckoView view = new GeckoView(this);
        view.coverUntilFirstPaint(theme.window);
        setContentView(chrome.build(view));
        session = new GeckoSession();
        session.setProgressDelegate(new Progress());
        session.setNavigationDelegate(new Navigation());
        session.setPromptDelegate(new PagePrompts(this));
        session.setScrollDelegate(chrome.scrollDelegate());
        session.open(runtime);
        view.setSession(session);
        Extension.attach(runtime, this);
        Extension.connect(method.optJSONObject("connection"), zoom.factor());

        Log.i(TAG, "sign-in at " + Uri.parse(url).getHost());
        // Nothing loads before the extension is ready: not forever.
        timer.postDelayed(giveUp, EXTENSION_MS);
        signInUrl = url;
        if (method.optBoolean("freshSession")) {
            // Only once it's gone: the page mustn't see an earlier session.
            runtime.getStorageController().clearData(StorageController.ClearFlags.ALL)
                    .accept(done -> {
                        cleared = true;
                        loadWhenReady();
                    }, error -> {
                        Log.e(TAG, "clear the old session", error);
                        answer(null);
                    });
        } else {
            cleared = true;
        }
    }

    // The page, once the old session is gone and the extension goes out the
    // source's way.
    private void loadWhenReady() {
        if (cleared && connected && !loaded) {
            loaded = true;
            load(signInUrl);
        }
    }

    private void load(String url) {
        if (!answered && session != null)
            session.loadUri(url);
    }

    // CloudMus, with this app's own signature: started for a result, Android
    // names who asked.
    private boolean trustedCaller() {
        String caller = getCallingPackage();
        boolean trusted = CALLER.equals(caller)
                && getPackageManager().checkSignatures(getPackageName(), caller) == PackageManager.SIGNATURE_MATCH;
        if (!trusted)
            Log.w(TAG, "refused a caller: " + caller);
        return trusted;
    }

    @Override
    public void connected() {
        Log.i(TAG, "connected");
        connected = true;
        timer.removeCallbacks(giveUp);
        loadWhenReady();
        // A page may have finished while it was away.
        if (loaded)
            askForCookies();
    }

    @Override
    public void refused(String error) {
        Log.e(TAG, "the source's connection: " + error);
        answer(null);
    }

    @Override
    public void failed() {
        answer(null);
    }

    @Override
    public void cookies(JSONObject cookies) {
        cookiesCame(cookies);
    }

    private void askForCookies() {
        JSONArray wanted = method.optJSONArray("doneCookies");
        if (answered || (doneUrl == null && (wanted == null || wanted.length() == 0)))
            return;
        Extension.cookies(method.optJSONArray("cookieUrls"));
    }

    // Signed in once cookieUrls[0] has every one of doneCookies, or the
    // browser was about to open doneUrlPrefix.
    private void cookiesCame(JSONObject cookies) {
        if (answered)
            return;
        if (doneUrl != null) {
            finishSignIn(doneUrl, cookies);
            return;
        }
        JSONArray addresses = method.optJSONArray("cookieUrls");
        JSONArray wanted = method.optJSONArray("doneCookies");
        if (addresses == null || wanted == null || wanted.length() == 0)
            return;
        Set<String> names = new HashSet<>();
        for (String pair : cookies.optString(addresses.optString(0)).split(";")) {
            int equals = pair.indexOf('=');
            if (equals > 0)
                names.add(pair.substring(0, equals).trim());
        }
        for (int i = 0; i < wanted.length(); ++i) {
            if (!names.contains(wanted.optString(i)))
                return;
        }
        finishSignIn(lastUrl, cookies);
    }

    // The User-Agent goes with the cookies: a session may be tied to it.
    private void finishSignIn(String url, JSONObject cookies) {
        answered = true;
        session.getUserAgent().accept(agent -> {
            try {
                JSONObject result = new JSONObject()
                        .put("finalUrl", url)
                        .put("userAgent", agent != null ? agent : "")
                        .put("cookies", cookies);
                Log.i(TAG, "signed in");
                reply(result.toString());
            } catch (JSONException error) {
                Log.e(TAG, "the outcome", error);
                reply(null);
            }
        }, error -> reply(null));
    }

    // The method's doneUrlPrefix: the address is the answer, not loaded.
    // The cookies go along all the same.
    private boolean finishedAt(String url) {
        String prefix = method.optString("doneUrlPrefix");
        if (answered || prefix.isEmpty() || !url.startsWith(prefix))
            return false;
        doneUrl = url;
        askForCookies();
        return true;
    }

    private void answer(String result) {
        answered = true;
        reply(result);
    }

    private void reply(String result) {
        if (isFinishing())
            return;
        setResult(result != null ? RESULT_OK : RESULT_CANCELED, new Intent().putExtra(EXTRA_RESULT, result));
        finish();
    }

    private final class Progress implements GeckoSession.ProgressDelegate {
        @Override
        public void onPageStart(GeckoSession from, String url) {
            lastUrl = url;
            chrome.setAddress(url);
            chrome.loading();
        }

        @Override
        public void onProgressChange(GeckoSession from, int percent) {
            chrome.setProgress(percent);
        }

        @Override
        public void onPageStop(GeckoSession from, boolean success) {
            chrome.loaded();
            askForCookies();
        }
    }

    private final class Navigation implements GeckoSession.NavigationDelegate {
        @Override
        public void onCanGoBack(GeckoSession from, boolean can) {
            canGoBack = can;
            chrome.setCanGo(can, canGoForward);
        }

        @Override
        public void onCanGoForward(GeckoSession from, boolean can) {
            canGoForward = can;
            chrome.setCanGo(canGoBack, can);
        }

        @Override
        public void onLocationChange(GeckoSession from, String url,
                List<GeckoSession.PermissionDelegate.ContentPermission> permissions, Boolean hasUserGesture) {
            chrome.setAddress(url);
        }

        @Override
        public GeckoResult<AllowOrDeny> onLoadRequest(GeckoSession from, LoadRequest request) {
            if (finishedAt(request.uri))
                return GeckoResult.deny();
            // Pages only: an app link (intent://, market://) leads nowhere here.
            String scheme = Uri.parse(request.uri).getScheme();
            boolean page = "https".equals(scheme) || "http".equals(scheme) || "about".equals(scheme)
                    || "data".equals(scheme) || "blob".equals(scheme);
            return page ? GeckoResult.allow() : GeckoResult.deny();
        }

        // A new window goes in this one: there's only the sign-in to see.
        @Override
        public GeckoResult<GeckoSession> onNewSession(GeckoSession from, String uri) {
            load(uri);
            return null;
        }
    }

    @Override
    public void onBackPressed() {
        if (session != null && canGoBack)
            session.goBack();
        else
            answer(null);
    }

    @Override
    protected void onDestroy() {
        timer.removeCallbacksAndMessages(null);
        Extension.detach(this);
        if (session != null) {
            session.close();
            session = null;
        }
        // The session is the source's now: nothing of it stays here.
        if (isFinishing() && runtime != null && method != null && method.optBoolean("freshSession"))
            runtime.getStorageController().clearData(StorageController.ClearFlags.ALL);
        super.onDestroy();
    }
}
