package app.cloudmus.signin;

import android.os.Handler;
import android.os.Looper;
import android.util.Log;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;
import org.mozilla.geckoview.GeckoRuntime;
import org.mozilla.geckoview.WebExtension;

// The built-in WebExtension (assets/extension) and the port it's spoken to
// over, once per process, as GeckoView allows: the process outlives a screen,
// and the next one's takes them over. The browser and the sign-in both need
// it: it sets the way out (the source's proxy, or none), the pages' zoom, and
// hands over cookies, which GeckoView has no API for and a session's are
// httpOnly.
final class Extension {
    private static final String TAG = "CloudMusExtension";
    private static final long RESEND_MS = 300;

    // What a screen hears of it, on the main thread.
    interface Listener {
        // The way out is set.
        void connected();

        // It can't be: nothing may go out.
        void refused(String error);

        // The extension itself can't be had.
        void failed();

        // What cookies() asked for: address → "name=value; ...".
        void cookies(JSONObject cookies);
    }

    private static final Handler MAIN = new Handler(Looper.getMainLooper());
    private static WebExtension.Port port;
    private static boolean listening;
    private static Listener current;
    private static boolean connecting;
    private static JSONObject connection;
    private static float zoom = 1;
    private static final Runnable AGAIN = Extension::send;

    private Extension() {
    }

    // `listener` is the screen that hears from now on.
    static void attach(GeckoRuntime runtime, Listener listener) {
        current = listener;
        if (listening)
            return;
        listening = true;
        runtime.getWebExtensionController()
                .ensureBuiltIn("resource://android/assets/extension/", "signin@cloudmus.app")
                .accept(extension -> extension.setMessageDelegate(new WebExtension.MessageDelegate() {
                    @Override
                    public void onConnect(WebExtension.Port opened) {
                        port = opened;
                        port.setDelegate(new WebExtension.PortDelegate() {
                            @Override
                            public void onPortMessage(Object message, WebExtension.Port from) {
                                MAIN.post(() -> received((JSONObject) message));
                            }

                            @Override
                            public void onDisconnect(WebExtension.Port from) {
                                if (port == from)
                                    port = null;
                            }
                        });
                        Log.i(TAG, "the extension is there");
                        MAIN.post(Extension::send);
                    }
                }, "cloudmus"), error -> {
                    Log.e(TAG, "the extension", error);
                    listening = false;
                    MAIN.post(() -> {
                        if (current != null)
                            current.failed();
                    });
                });
    }

    static void detach(Listener listener) {
        if (current == listener) {
            current = null;
            connecting = false;
            MAIN.removeCallbacks(AGAIN);
        }
    }

    // Goes out as `way` says (docs/protocol.md §4.3; null: directly), with
    // the pages' zoom, until the extension answers: what's sent as a port
    // opens may never arrive.
    static void connect(JSONObject way, float pagesZoom) {
        connection = way;
        zoom = pagesZoom;
        connecting = true;
        send();
    }

    private static void send() {
        if (!connecting)
            return;
        MAIN.removeCallbacks(AGAIN);
        MAIN.postDelayed(AGAIN, RESEND_MS);
        if (port == null)
            return;
        try {
            port.postMessage(new JSONObject()
                    .put("type", "connection")
                    .put("connection", connection != null ? connection : JSONObject.NULL)
                    .put("zoom", zoom));
        } catch (JSONException error) {
            Log.e(TAG, "the connection", error);
        }
    }

    // The pages' zoom, which they follow at once (zoom.js).
    static void zoom(float pagesZoom) {
        zoom = pagesZoom;
        if (port == null || connecting)
            return;
        try {
            port.postMessage(new JSONObject().put("type", "zoom").put("zoom", pagesZoom));
        } catch (JSONException error) {
            Log.e(TAG, "the zoom", error);
        }
    }

    // The cookies of these addresses, answered to the listener.
    static void cookies(JSONArray urls) {
        if (port == null)
            return;
        try {
            port.postMessage(new JSONObject().put("type", "cookies").put("urls", urls));
        } catch (JSONException error) {
            Log.e(TAG, "ask for the cookies", error);
        }
    }

    private static void received(JSONObject message) {
        Listener to = current;
        switch (message.optString("type")) {
        case "connected":
            if (!connecting)
                return;
            connecting = false;
            MAIN.removeCallbacks(AGAIN);
            if (to != null)
                to.connected();
            break;
        case "refused":
            connecting = false;
            MAIN.removeCallbacks(AGAIN);
            if (to != null)
                to.refused(message.optString("error"));
            break;
        case "cookies":
            JSONObject cookies = message.optJSONObject("cookies");
            if (cookies != null && to != null)
                to.cookies(cookies);
            break;
        default:
        }
    }
}
