package app.cloudmus.mobile;

import android.app.Notification;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.Build;
import android.os.IBinder;

// Lets the core listen to the speakers with the screen off (docs/web-remote.md,
// "In the Android app"): Android gives an app off the screen silence instead of
// the microphone, unless a foreground service of this type runs that was started
// while the app was on it. It records nothing itself and lasts as long as the
// speakers are kept in step (MobileCore::listeningNotice).
public final class MicrophoneService extends Service {
    private static final String TAG = "MicrophoneService";
    private static final String CHANNEL_ID = "microphone";
    private static final int NOTIFICATION_ID = 4;

    // What to start it with; null: it isn't wanted.
    private static Intent wanted;
    private static volatile boolean running;

    // Whether the microphone is there off the screen too.
    static boolean isRunning() {
        return running;
    }

    // From the core's thread: an empty title stops it.
    static synchronized void update(Context context, String title, String text, String channel) {
        if (title.isEmpty()) {
            wanted = null;
            context.stopService(new Intent(context, MicrophoneService.class));
            return;
        }
        wanted = new Intent(context, MicrophoneService.class);
        ServiceNotice.put(wanted, title, text, channel);
        // Off the screen it can't be started, only once the app is back on it.
        if (Microphones.permitted(context) && Microphones.onScreen(context))
            start(context);
    }

    // The app is on the screen and about to listen.
    static synchronized void startIfWanted(Context context) {
        if (wanted != null && !running)
            start(context);
    }

    private static void start(Context context) {
        try {
            context.startForegroundService(wanted);
        } catch (RuntimeException error) {
            CmLog.w(TAG, "can't start: " + error.getMessage());
        }
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        if (intent == null) {
            stopSelf();
            return START_NOT_STICKY;
        }
        Notification notification = ServiceNotice.build(this, intent, CHANNEL_ID, 3);
        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R)
                startForeground(NOTIFICATION_ID, notification, ServiceInfo.FOREGROUND_SERVICE_TYPE_MICROPHONE);
            else
                startForeground(NOTIFICATION_ID, notification);
            if (!running)
                CmLog.i(TAG, "listening with the screen off too");
            running = true;
        } catch (RuntimeException error) {
            // The app has left the screen in between. It has to go foreground
            // all the same once it was started so, or Android ends the process.
            CmLog.w(TAG, "no microphone off the screen: " + error.getMessage());
            try {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q)
                    startForeground(NOTIFICATION_ID, notification, ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK);
            } catch (RuntimeException again) {
                CmLog.w(TAG, "can't go foreground: " + again.getMessage());
            }
            stopSelf();
        }
        return START_NOT_STICKY;
    }

    @Override
    public void onDestroy() {
        running = false;
        CmLog.i(TAG, "stopped");
        super.onDestroy();
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }
}
