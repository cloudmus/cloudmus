package app.cloudmus.mobile;

import android.app.Notification;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.Build;
import android.os.IBinder;

// Keeps the :playback process, where the core and the sources run, while a
// sign-in waits for its code to be confirmed in a browser. PlaybackService is
// foreground only while it plays, and before a sign-in nothing does: opening
// the browser left the process in the background, and a phone short of memory
// (Tecno's HiOS) unloaded it, the code with it. A foreground service of its
// own, with its notification, for as long as the code is waited for
// (MobileCore::signInNotice); the source stops it by signing in, failing, or
// its code expiring.
public final class SignInService extends Service {
    private static final String TAG = "SignInService";
    private static final String CHANNEL_ID = "sign-in";
    private static final int NOTIFICATION_ID = 3;

    // From the core's thread: an empty title stops it.
    static void update(Context context, String title, String text, String channel) {
        Intent intent = new Intent(context, SignInService.class);
        if (title.isEmpty()) {
            context.stopService(intent);
            return;
        }
        ServiceNotice.put(intent, title, text, channel);
        try {
            context.startForegroundService(intent);
        } catch (RuntimeException error) {
            // Android 12+ doesn't let it start with the app in the background
            // (ForegroundServiceStartNotAllowedException). A sign-in is asked
            // for with the app open, so this is a code arriving late: it's
            // still kept by the backend for the next start.
            CmLog.w(TAG, "can't keep the process: " + error.getMessage());
        }
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        if (intent == null) {
            stopSelf();
            return START_NOT_STICKY;
        }
        Notification notification = ServiceNotice.build(this, intent, CHANNEL_ID, 2);
        try {
            // dataSync: waiting on the network for the token, the closest
            // of the types; mediaPlayback would claim music that isn't there.
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q)
                startForeground(NOTIFICATION_ID, notification, ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC);
            else
                startForeground(NOTIFICATION_ID, notification);
            CmLog.i(TAG, "keeping the process for a sign-in");
        } catch (RuntimeException error) {
            CmLog.w(TAG, "can't go foreground: " + error.getMessage());
            stopSelf();
        }
        return START_NOT_STICKY;
    }

    // Swiped away: whatever was signing in went with it.
    @Override
    public void onTaskRemoved(Intent rootIntent) {
        stopSelf();
    }

    @Override
    public void onDestroy() {
        CmLog.i(TAG, "the sign-in is over");
        super.onDestroy();
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }
}
