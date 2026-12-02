package app.cloudmus.mobile;

import android.app.Application;
import android.content.Context;
import android.content.SharedPreferences;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;

import java.io.File;
import java.util.Collections;
import java.util.HashSet;
import java.util.Set;
import java.util.regex.Pattern;

import io.sentry.Breadcrumb;
import io.sentry.Sentry;
import io.sentry.SentryLevel;
import io.sentry.android.core.SentryAndroid;

// Crash reports to Sentry (project cloudmus-android), in both processes: the
// Java exceptions, the native crashes (sentry-android-ndk), ANRs. The build
// puts the DSN into the manifest (CLOUDMUS_ANDROID_SENTRY_DSN); a build
// without one, and a run with the setting off, send nothing.
//
// SentryAndroid.init() is called by hand from CmApp.onCreate(): the SDK's
// own start-up (a ContentProvider) runs in the main process only, and
// :playback, where the core is, needs it as much. docs/analytics.md.
public final class Crashes {
    private static final String TAG = "Crashes";
    private static final String PREFS = "crashes";
    private static final String PREF_ENABLED = "enabled";
    private static final String DSN_KEY = "io.sentry.dsn";
    private static final int BREADCRUMBS = 40;
    // QML's errors are reported once each per run, and no more than this many.
    private static final int MAX_QML_REPORTS = 20;
    // "https://host/path?token=..." → "https://host/path"
    private static final Pattern QUERY = Pattern.compile("(https?://[^\\s?#]*)[?#]\\S*");
    private static final Pattern PRODUCTION = Pattern.compile("\\d+\\.\\d+\\.\\d+");

    private static final Set<String> qmlReported = Collections.synchronizedSet(new HashSet<>());
    private static volatile boolean active;

    private Crashes() {
    }

    // Whether the build can report at all: it has a DSN.
    public static boolean available(Context context) {
        return !dsn(context).isEmpty();
    }

    public static boolean enabled(Context context) {
        return prefs(context).getBoolean(PREF_ENABLED, true);
    }

    // From the Settings page; applies from the next start of each process.
    // Turning it off also deletes what Sentry stored and has not sent.
    public static void setEnabled(Context context, boolean on) {
        prefs(context).edit().putBoolean(PREF_ENABLED, on).commit();
        CmLog.i(TAG, "crash reports " + (on ? "on" : "off") + ", from the next start");
        if (!on)
            deleteStored(context);
    }

    // Before any component: from CmApp.onCreate(), once per process.
    static void init(Application application) {
        if (!available(application) || !enabled(application)) {
            CmLog.i(TAG, "not reporting crashes: " + (available(application) ? "switched off" : "no DSN in this build"));
            return;
        }
        final String version = versionName(application);
        try {
            SentryAndroid.init(application, options -> {
                options.setDsn(dsn(application));
                options.setRelease("cloudmus-android@" + version);
                options.setEnvironment(PRODUCTION.matcher(version).matches() ? "production" : "development");
                options.setSendDefaultPii(false);
                options.setEnableAutoSessionTracking(false);
                options.setAttachScreenshot(false);
                options.setAttachViewHierarchy(false);
                options.setAnrEnabled(true);
                options.setMaxBreadcrumbs(BREADCRUMBS);
                options.setEnableUserInteractionBreadcrumbs(false);
                options.setEnableActivityLifecycleBreadcrumbs(false);
                options.setEnableAppComponentBreadcrumbs(false);
                options.setEnableSystemEventBreadcrumbs(false);
                options.setEnableNetworkEventBreadcrumbs(false);
                options.setEnableAppLifecycleBreadcrumbs(false);
                options.setTracesSampleRate(null);
                options.setBeforeBreadcrumb((breadcrumb, hint) -> breadcrumb);
            });
            Sentry.configureScope(scope -> scope.setTag("process", CmLog.processTag()));
            active = true;
            CmLog.i(TAG, "reporting crashes as cloudmus-android@" + version + " (" + CmLog.processTag() + ")");
        } catch (RuntimeException error) {
            // A reporter that fails must not take the app with it.
            CmLog.e(TAG, "Sentry did not start", error);
        }
    }

    // The previous run of this process ended in a crash the SDK saw.
    public static boolean crashedLastRun() {
        return active && Boolean.TRUE.equals(Sentry.isCrashedLastRun());
    }

    // One line of recent activity, for the report's trail. CmLog feeds it.
    static void breadcrumb(int priority, String tag, String message) {
        if (!active || priority < Log.INFO)
            return;
        Breadcrumb crumb = new Breadcrumb();
        crumb.setCategory(tag);
        crumb.setMessage(QUERY.matcher(message).replaceAll("$1"));
        crumb.setLevel(priority >= Log.ERROR ? SentryLevel.ERROR
                                              : priority == Log.WARN ? SentryLevel.WARNING : SentryLevel.INFO);
        Sentry.addBreadcrumb(crumb);
    }

    // An unexpected error in QML (the UI process's Platform::reportQmlError):
    // a bug in our code, not a network failure. It does not stop the app.
    public static void captureQmlError(String message, String file, int line) {
        if (!active)
            return;
        final String where = file + ":" + line;
        final String text = QUERY.matcher(message).replaceAll("$1");
        if (qmlReported.size() >= MAX_QML_REPORTS || !qmlReported.add(where + " " + text))
            return;
        Sentry.captureMessage("QML: " + text + " (" + where + ")", SentryLevel.ERROR, scope -> {
            scope.setTag("qml", "1");
            scope.setFingerprint(java.util.Arrays.asList("qml", where, text));
        });
    }

    // Developer tools: crashes for checking the whole path.
    public static void crashForTest(String where) {
        CmLog.w(TAG, "crashing on purpose (" + where + ")");
        CmLog.flushNow();
        new Handler(Looper.getMainLooper()).post(() -> {
            throw new RuntimeException("CloudMus test crash in Java (" + where + ")");
        });
    }

    private static void deleteStored(Context context) {
        // Where the SDK keeps events it has not sent, and its native part's.
        File cache = new File(context.getCacheDir(), "sentry");
        deleteRecursively(cache);
        deleteRecursively(new File(context.getFilesDir(), "sentry"));
    }

    private static void deleteRecursively(File file) {
        File[] children = file.listFiles();
        if (children != null) {
            for (File child : children)
                deleteRecursively(child);
        }
        file.delete();
    }

    private static SharedPreferences prefs(Context context) {
        return context.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
    }

    private static String dsn(Context context) {
        try {
            ApplicationInfo info = context.getPackageManager().getApplicationInfo(
                context.getPackageName(), PackageManager.GET_META_DATA);
            String dsn = info.metaData == null ? null : info.metaData.getString(DSN_KEY);
            return dsn == null ? "" : dsn.trim();
        } catch (PackageManager.NameNotFoundException error) {
            return "";
        }
    }

    private static String versionName(Context context) {
        try {
            String name = context.getPackageManager().getPackageInfo(context.getPackageName(), 0).versionName;
            return name == null ? "unknown" : name;
        } catch (PackageManager.NameNotFoundException error) {
            return "unknown";
        }
    }
}
