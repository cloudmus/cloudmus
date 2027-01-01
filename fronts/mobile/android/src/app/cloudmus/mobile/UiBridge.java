package app.cloudmus.mobile;

import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;

import java.io.File;

// What the Qt UI process asks of Android (called from C++, Platform.cpp).
public final class UiBridge {
    private UiBridge() {
    }

    // Settings → Privacy → crash reports (Crashes.java).
    public static String crashReportsAvailable(Context context) {
        return Crashes.available(context) ? "yes" : "";
    }

    public static String crashReportsEnabled(Context context) {
        return Crashes.enabled(context) ? "yes" : "";
    }

    public static void setCrashReports(Context context, String on) {
        Crashes.setEnabled(context, !on.isEmpty());
    }

    // Developer tools: an exception in this process, on its main thread.
    public static void crashJava() {
        Crashes.crashForTest("ui");
    }

    // An unexpected error in QML (Platform::reportQmlError).
    public static void qmlError(String message, String file, int line) {
        Crashes.captureQmlError(message, file, line);
    }

    // Brings the playback service, and the core in it, up.
    public static void startService(Context context) {
        CmLog.i("UiBridge", "starting the playback service");
        Intent intent = new Intent(context, PlaybackService.class).setAction(PlaybackService.ACTION_START);
        try {
            context.startService(intent);
        } catch (IllegalStateException error) {
            // Android allows it only with the app in front: MainActivity asks
            // again once it is (the screen was off, or it isn't resumed yet).
            CmLog.w("UiBridge", "the playback service can't start yet: " + error.getMessage());
        }
    }

    // Non-empty where there's a WebView to sign in to a source in.
    public static String hasWebView(Context context) {
        return context.getPackageManager().hasSystemFeature(android.content.pm.PackageManager.FEATURE_WEBVIEW)
                ? "yes" : "";
    }

    // Non-empty where that WebView can be sent through a proxy.
    public static String webViewTakesProxy(Context context) {
        return hasWebView(context).isEmpty() || !SignInWebActivity.takesProxy() ? "" : "yes";
    }

    // Non-empty where that WebView is years behind: sign-in pages (Google's)
    // turn such a browser away.
    public static String webViewOutdated(Context context) {
        // To try what's offered to an old one, on a device with a new one: a
        // file of this name in the app's external files.
        java.io.File files = context.getExternalFilesDir(null);
        if (files != null && new java.io.File(files, "old-webview").exists())
            return "yes";
        android.content.pm.PackageInfo current = hasWebView(context).isEmpty() ? null
                : android.webkit.WebView.getCurrentWebViewPackage();
        if (current == null || current.versionName == null)
            return "";
        try {
            return Integer.parseInt(current.versionName.split("\\.")[0]) < 100 ? "yes" : "";
        } catch (NumberFormatException unknown) {
            return "";
        }
    }

    // The same method in CloudMus Sign-in (SignInHelperActivity).
    public static void signInWithHelper(Context context, String request, String method, String title, float scale,
            String theme) {
        Intent intent = new Intent(context, SignInHelperActivity.class)
                .putExtra(SignInHelperActivity.EXTRA_REQUEST, request)
                .putExtra(SignInHelperActivity.EXTRA_METHOD, method)
                .putExtra(SignInHelperActivity.EXTRA_TITLE, title)
                .putExtra(SignInHelperActivity.EXTRA_SCALE, scale)
                .putExtra(SignInHelperActivity.EXTRA_THEME, theme);
        if (!(context instanceof android.app.Activity))
            intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        context.startActivity(intent);
    }

    // A link: in the device's browser if it has one, else in CloudMus Sign-in's
    // (SignInHelper.browse). "" if opened; otherwise why not: "absent" (no
    // browser at all), "foreign" (a helper signed with another key) or
    // "outdated" (a helper with no browser in it).
    public static String openUrl(Context context, String url, float scale, String theme,
            boolean ownBrowserOnly) {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(url)).addCategory(Intent.CATEGORY_BROWSABLE);
        if (!(context instanceof android.app.Activity))
            intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        try {
            if (!ownBrowserOnly) {
                context.startActivity(intent);
                return "";
            }
        } catch (ActivityNotFoundException noBrowser) {
            // Not asked of the package manager: what it shows an app of
            // other packages is cut down (package visibility).
            CmLog.i("UiBridge", "no browser for " + intent.getData().getScheme() + " links");
        }
        String state = SignInHelper.state(context);
        if (state.equals("installed"))
            return SignInHelper.browse(context, url, scale, theme) ? "" : "outdated";
        return state.isEmpty() ? "absent" : state;
    }

    // A source's `browser` sign-in method (SignInWebActivity).
    public static void signInWithBrowser(Context context, String request, String method, String title, float scale) {
        Intent intent = SignInWebActivity.intent(context, request, method, title, scale);
        if (!(context instanceof android.app.Activity))
            intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        context.startActivity(intent);
    }

    // The theme in the views, for the system's part of it.
    public static void setAppearance(Context context, String scheme, String dark, String barColor, String backColor) {
        if (!(context instanceof android.app.Activity))
            return;
        android.app.Activity activity = (android.app.Activity) context;
        activity.runOnUiThread(() -> Appearance.apply(activity, scheme, !dark.isEmpty(), barColor, backColor));
    }

    // A page's own picture is under the status bar: light icons on it.
    public static void setStatusBarOverAura(Context context, String over) {
        if (!(context instanceof android.app.Activity))
            return;
        android.app.Activity activity = (android.app.Activity) context;
        activity.runOnUiThread(() -> Appearance.setOverAura(activity, !over.isEmpty()));
    }

    // No going dark while something runs that ends with the screen.
    public static void keepScreenOn(Context context, String on) {
        if (!(context instanceof android.app.Activity))
            return;
        android.app.Activity activity = (android.app.Activity) context;
        activity.runOnUiThread(() -> {
            if (!on.isEmpty())
                activity.getWindow().addFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            else
                activity.getWindow().clearFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        });
    }

    // Something on the screen is for another device's camera: full brightness,
    // and no going dark. Both are the window's own, so they need no permission
    // and don't hold once the app isn't in front.
    public static void setScreenAwake(Context context, String on) {
        if (!(context instanceof android.app.Activity))
            return;
        android.app.Activity activity = (android.app.Activity) context;
        activity.runOnUiThread(() -> {
            android.view.Window window = activity.getWindow();
            if (!on.isEmpty())
                window.addFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            else
                window.clearFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            android.view.WindowManager.LayoutParams attributes = window.getAttributes();
            attributes.screenBrightness = !on.isEmpty()
                    ? android.view.WindowManager.LayoutParams.BRIGHTNESS_OVERRIDE_FULL
                    : android.view.WindowManager.LayoutParams.BRIGHTNESS_OVERRIDE_NONE;
            window.setAttributes(attributes);
        });
    }

    // Developer tools' "Screen" (ScreenFrame): "" or "fullhd".
    public static String screenFrame(Context context) {
        return ScreenFrame.chosen(context);
    }

    public static void setScreenFrame(Context context, String frame) {
        ScreenFrame.choose(context, frame);
    }

    // "<top> <bottom> <left> <right>": the bars of that frame.
    public static String screenBars(Context context) {
        return ScreenFrame.bars(context);
    }

    public static void setScreenBar(Context context, int side, int size) {
        ScreenFrame.chooseBar(context, side, size);
    }

    private static final StorageVolumes storage = new StorageVolumes();
    private static boolean watchingStorage;
    private static native void nativeStorageVolumesChanged();

    public static synchronized void watchStorageVolumes(Context context) {
        if (watchingStorage)
            return;
        storage.watch(context.getApplicationContext(), (action, path, removable) -> nativeStorageVolumesChanged());
        watchingStorage = true;
    }

    public static String storageVolumes(Context context) {
        org.json.JSONArray result = new org.json.JSONArray();
        try {
            for (StorageVolumes.Volume volume : storage.mounted(context, true))
                result.put(volume.forPicker());
        } catch (Exception error) {
            CmLog.e("UiBridge", "list storage volumes", error);
        }
        return result.toString();
    }

    private static boolean volumeLogged;

    // "<current> <max>": the music stream's volume, in the system's own steps.
    // Empty where an app can't set it: with a fixed volume (a car's own, as on
    // GWM head units) Android reports the maximum and ignores what's set.
    public static String volume(Context context) {
        android.media.AudioManager audio = context.getSystemService(android.media.AudioManager.class);
        if (audio == null)
            return "";
        int stream = android.media.AudioManager.STREAM_MUSIC;
        boolean fixed = audio.isVolumeFixed();
        int current = audio.getStreamVolume(stream);
        int max = audio.getStreamMaxVolume(stream);
        // Once: it's asked at every swipe.
        if (!volumeLogged) {
            volumeLogged = true;
            CmLog.i("Volume", "system volume fixed=" + fixed + " current=" + current + " max=" + max);
        }
        return fixed ? "" : current + " " + max;
    }

    public static void setVolume(Context context, int index) {
        android.media.AudioManager audio = context.getSystemService(android.media.AudioManager.class);
        if (audio != null)
            audio.setStreamVolume(android.media.AudioManager.STREAM_MUSIC, index, 0);
    }

    // "<top> <left> <right> <bottom>" in pixels: what the system's bars cover.
    public static String windowInsets(Context context) {
        return Appearance.insets();
    }

    private static native void nativeInsetsChanged();

    static void insetsChanged() {
        try {
            nativeInsetsChanged();
        } catch (UnsatisfiedLinkError notLoadedYet) {
            // Qt's still loading: Platform asks for them when it comes up.
        }
    }

    // Non-empty while Android's battery saver is on: the views follow it in
    // their "Auto" mode (PowerSaveWatcher).
    public static String powerSaveMode(Context context) {
        android.os.PowerManager power = context.getSystemService(android.os.PowerManager.class);
        return power != null && power.isPowerSaveMode() ? "yes" : "";
    }

    // Android told of a change (PowerSaveWatcher): from its thread.
    private static native void nativePowerSaveChanged();

    static void powerSaveChanged() {
        try {
            nativePowerSaveChanged();
        } catch (UnsatisfiedLinkError notLoadedYet) {
            // Qt's still loading: Platform reads it when it comes up.
        }
    }

    // "<x> <y> <width> <height>" in pixels, in the window: where Android's
    // start screen has its logo; empty without one (StartScreen).
    public static String splashIcon(Context context) {
        return StartScreen.iconRect();
    }

    // StartSplash.qml has drawn the same picture: Android's start screen goes.
    public static void hideSplash(Context context) {
        StartScreen.release();
    }

    // Non-empty with a screen reader (TalkBack and the like) on.
    public static String screenReaderOn(Context context) {
        android.view.accessibility.AccessibilityManager manager
            = context.getSystemService(android.view.accessibility.AccessibilityManager.class);
        return manager != null && manager.isTouchExplorationEnabled() ? "yes" : "";
    }

    public static String publicLogDirectory(Context context) {
        File dir = CmLog.publicDirectory();
        return dir == null ? "" : dir.getPath();
    }

    public static String deviceInfo(Context context) {
        return CmLog.deviceInfo();
    }

    public static String exportLogs(Context context) {
        return CmLog.exportZip();
    }

    // What the head unit's media system looks like, into the log: a few
    // seconds of package queries, so off the calling thread. Run by hand
    // from Developer tools; at every start it filled the log.
    public static String probeMusicStorage(Context context) {
        context.startService(new Intent(context, PlaybackService.class).setAction(PlaybackService.ACTION_MUSIC_PROBE));
        return "yes";
    }

    // Another app's tracks to delete: the system asks the user.
    public static void requestMediaDelete(Context context, String[] uris) {
        if (context instanceof MainActivity)
            ((MainActivity) context).requestMediaDelete(uris);
    }

    // A source asked for all the device's music: the system's question.
    public static void requestMusicPermission(Context context) {
        if (context instanceof MainActivity)
            ((MainActivity) context).requestMusicPermission();
    }

    // A file picked in the app's own dialog plays as one opened from another
    // app does: MainActivity.openAudio() sends the same command, and the screen
    // goes to the track.
    public static void openAudioFile(Context context, String path) {
        context.startService(new Intent(context, PlaybackService.class)
            .setAction(PlaybackService.ACTION_OPEN_AUDIO)
            .setDataAndType(Uri.fromFile(new File(path)), "audio/*"));
        audioOpened();
    }

    public static void grantMusicStorage(Context context) {
        if (context instanceof MainActivity) {
            MainActivity activity = (MainActivity) context;
            activity.runOnUiThread(() -> {
                if (GwmAppSettings.present(activity) && GwmAppSettings.openAppPermissions(activity))
                    return;
                try {
                    activity.startActivity(new Intent(android.provider.Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                        android.net.Uri.fromParts("package", context.getPackageName(), null)));
                } catch (android.content.ActivityNotFoundException error) {
                    CmLog.w("UiBridge", "App permissions screen is unavailable");
                }
            });
        }
    }

    public static String logSystemProbe(Context context) {
        new Thread(() -> SystemProbe.logAll(context), "system-probe").start();
        return "Written to the log";
    }

    // Option 3 of the volume task: resolve the QNX audio service through the
    // FDBus name-server and dump the answers to the log (AudioVolumeProbe).
    // Networking, so off the UI thread; the dump lands in the log file.
    public static String probeAudioVolume(Context context) {
        new Thread(() -> AudioVolumeProbe.run(), "audio-volume-probe").start();
        return "Running — the dump goes to the log (give it a minute).";
    }

    // Blocks for long: from a worker thread, the UI polls exportProgress().
    public static String exportSystemApps(Context context) {
        return SystemProbe.exportApks(context);
    }

    // Where Python is, for starting it: "<PYTHONHOME>\n<native library dir>",
    // or empty when it can't be had (an APK without it). Blocks on the first
    // run: from a worker thread.
    public static String preparePython(Context context) {
        try {
            return PythonRuntime.prepare(context).getPath() + "\n" + context.getApplicationInfo().nativeLibraryDir;
        } catch (Exception error) {
            CmLog.e("UiBridge", "no Python", error);
            return "";
        }
    }

    // The Python probe asked for as the app was started (`am start ... --ez
    // pythonProbe true`), once.
    public static boolean pythonProbeRequested;

    public static String takePythonProbeRequest(Context context) {
        boolean requested = pythonProbeRequested;
        pythonProbeRequested = false;
        return requested ? "yes" : "";
    }

    // Audio opened from another app (MainActivity): the screen goes to its
    // track. Kept until Qt takes it, as the first one comes before Qt is up.
    private static boolean audioOpened;

    private static native void nativeAudioOpened();

    static void audioOpened() {
        synchronized (UiBridge.class) {
            audioOpened = true;
        }
        try {
            nativeAudioOpened();
        } catch (UnsatisfiedLinkError notLoadedYet) {
            // Platform takes it when it comes up.
        }
    }

    public static synchronized String takeAudioOpened(Context context) {
        boolean opened = audioOpened;
        audioOpened = false;
        return opened ? "yes" : "";
    }

    // The downloads notification tapped (MainActivity): the Downloads page.
    // Kept until Qt takes it, as for audioOpened().
    private static boolean downloadsOpened;

    private static native void nativeDownloadsOpened();

    static void downloadsOpened() {
        synchronized (UiBridge.class) {
            downloadsOpened = true;
        }
        try {
            nativeDownloadsOpened();
        } catch (UnsatisfiedLinkError notLoadedYet) {
            // Platform takes it when it comes up.
        }
    }

    public static synchronized String takeDownloadsOpened(Context context) {
        boolean opened = downloadsOpened;
        downloadsOpened = false;
        return opened ? "yes" : "";
    }

    public static void requestNotificationPermission(Context context) {
        if (context instanceof MainActivity)
            ((MainActivity) context).requestNotificationPermission();
    }

    public static String exportProgress(Context context) {
        return SystemProbe.exportProgress();
    }
}
