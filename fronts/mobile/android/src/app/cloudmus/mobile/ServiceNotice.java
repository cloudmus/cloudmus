package app.cloudmus.mobile;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;

// The notification of a foreground service of ours, as the core words it
// (MobileCore::Notice): carried by the intent that starts the service.
final class ServiceNotice {
    private static final String EXTRA_TITLE = "title";
    private static final String EXTRA_TEXT = "text";
    private static final String EXTRA_CHANNEL = "channel";

    private ServiceNotice() {
    }

    static void put(Intent intent, String title, String text, String channel) {
        intent.putExtra(EXTRA_TITLE, title).putExtra(EXTRA_TEXT, text).putExtra(EXTRA_CHANNEL, channel);
    }

    static Notification build(Context context, Intent intent, String channelId, int requestCode) {
        String channel = intent.getStringExtra(EXTRA_CHANNEL);
        // Named in the app's language, and again when that changes.
        if (channel != null)
            context.getSystemService(NotificationManager.class).createNotificationChannel(
                new NotificationChannel(channelId, channel, NotificationManager.IMPORTANCE_LOW));
        // The app as it was left, whatever is on top (the sign-in helper's
        // screen too), as from the launcher.
        Intent open = context.getPackageManager().getLaunchIntentForPackage(context.getPackageName());
        return new Notification.Builder(context, channelId)
            .setSmallIcon(R.drawable.ic_stat_cloudmus)
            .setContentTitle(intent.getStringExtra(EXTRA_TITLE))
            .setContentText(intent.getStringExtra(EXTRA_TEXT))
            .setContentIntent(PendingIntent.getActivity(context, requestCode, open,
                PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT))
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .setShowWhen(false)
            .build();
    }
}
