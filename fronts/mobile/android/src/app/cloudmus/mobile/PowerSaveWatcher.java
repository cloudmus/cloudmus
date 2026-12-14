package app.cloudmus.mobile;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.os.Build;
import android.os.PowerManager;

// Whether Android is saving battery (the system's own "Battery saver"): the
// views follow it in their "Auto" mode (Platform.systemPowerSave). The power
// manager has the answer and says when it changes by broadcast; it's the UI
// process's, as that's what draws.
final class PowerSaveWatcher {
    private static final String TAG = "PowerSaveWatcher";

    private final Context context;
    private boolean started;

    private final BroadcastReceiver receiver = new BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            CmLog.i(TAG, "power saving " + (saving() ? "on" : "off"));
            UiBridge.powerSaveChanged();
        }
    };

    PowerSaveWatcher(Context context) {
        this.context = context;
    }

    void start() {
        if (started)
            return;
        started = true;
        IntentFilter filter = new IntentFilter(PowerManager.ACTION_POWER_SAVE_MODE_CHANGED);
        // The system sends it and nothing else does: a receiver that takes only
        // the system's and this app's is the right kind (Android 13+ makes one
        // say which, as CarProjection does for Android Auto's own broadcast).
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU)
            context.registerReceiver(receiver, filter, Context.RECEIVER_NOT_EXPORTED);
        else
            context.registerReceiver(receiver, filter);
        CmLog.i(TAG, "power saving " + (saving() ? "on" : "off"));
    }

    void stop() {
        if (!started)
            return;
        started = false;
        context.unregisterReceiver(receiver);
    }

    private boolean saving() {
        PowerManager power = context.getSystemService(PowerManager.class);
        return power != null && power.isPowerSaveMode();
    }
}
