package app.cloudmus.mobile;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.media.AudioManager;
import android.net.ConnectivityManager;
import android.net.LinkProperties;
import android.net.Network;
import android.net.NetworkRequest;
import android.net.wifi.WifiManager;
import android.os.BatteryManager;
import android.os.Build;
import android.os.PowerManager;

// The Android side of the web remote (docs/web-remote.md) in the :playback
// process: watches network and media volume changes while the remote is
// enabled, and holds a partial wake lock and a Wi-Fi lock while any client
// page is open. Once nothing has played for long, only on external power: a
// page forgotten in some browser would empty the battery overnight.
// All methods are called on the service's main thread.
final class RemoteHost {
    private static final String TAG = "RemoteHost";
    private static final String ACTION_VOLUME_CHANGED = "android.media.VOLUME_CHANGED_ACTION";
    private static final String EXTRA_VOLUME_STREAM_TYPE = "android.media.EXTRA_VOLUME_STREAM_TYPE";

    private final Context context;
    private final Runnable awakeChanged;
    private boolean enabled;
    private int clients;
    private boolean resting;
    private boolean powered;
    private boolean powerRegistered;
    private ConnectivityManager.NetworkCallback networkCallback;
    private boolean volumeRegistered;
    private PowerManager.WakeLock wakeLock;
    private WifiManager.WifiLock wifiLock;

    private final BroadcastReceiver volumeReceiver = new BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            if (!ACTION_VOLUME_CHANGED.equals(intent.getAction()))
                return;
            int stream = intent.getIntExtra(EXTRA_VOLUME_STREAM_TYPE, -1);
            if (stream == AudioManager.STREAM_MUSIC)
                CoreBridge.remoteVolumeChanged();
        }
    };

    private final BroadcastReceiver powerReceiver = new BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            setPowered(Intent.ACTION_POWER_CONNECTED.equals(intent.getAction()));
        }
    };

    // awakeChanged: awake() isn't what it was, for a reason of its own.
    RemoteHost(Context context, Runnable awakeChanged) {
        this.context = context;
        this.awakeChanged = awakeChanged;
    }

    // Whether the remote is to be there for whoever calls, music or not.
    boolean awake() {
        return enabled && (!resting || powered);
    }

    // Somebody has its page open, and it isn't resting.
    boolean inUse() {
        return awake() && clients > 0;
    }

    void update(boolean enabled, int clients, boolean resting) {
        this.clients = clients;
        this.resting = resting;
        if (enabled != this.enabled) {
            this.enabled = enabled;
            CmLog.i(TAG, "web remote " + (enabled ? "enabled" : "disabled"));
            if (enabled) {
                registerNetwork();
                registerVolume();
                registerPower();
            } else {
                unregisterNetwork();
                unregisterVolume();
                unregisterPower();
            }
        }
        updateLocks(inUse());
    }

    private void setPowered(boolean powered) {
        if (powered == this.powered)
            return;
        boolean before = awake();
        this.powered = powered;
        if (awake() == before)
            return;
        updateLocks(inUse());
        awakeChanged.run();
    }

    void release() {
        enabled = false;
        unregisterNetwork();
        unregisterVolume();
        unregisterPower();
        updateLocks(false);
    }

    private void registerNetwork() {
        if (networkCallback != null)
            return;
        ConnectivityManager cm = context.getSystemService(ConnectivityManager.class);
        if (cm == null)
            return;
        networkCallback = new ConnectivityManager.NetworkCallback() {
            @Override
            public void onAvailable(Network network) {
                CoreBridge.remoteNetworkChanged();
            }

            @Override
            public void onLost(Network network) {
                CoreBridge.remoteNetworkChanged();
            }

            @Override
            public void onLinkPropertiesChanged(Network network, LinkProperties linkProperties) {
                CoreBridge.remoteNetworkChanged();
            }
        };
        try {
            cm.registerNetworkCallback(new NetworkRequest.Builder().build(), networkCallback);
        } catch (RuntimeException error) {
            CmLog.e(TAG, "register network callback", error);
            networkCallback = null;
        }
    }

    private void unregisterNetwork() {
        if (networkCallback == null)
            return;
        ConnectivityManager cm = context.getSystemService(ConnectivityManager.class);
        if (cm != null) {
            try {
                cm.unregisterNetworkCallback(networkCallback);
            } catch (RuntimeException error) {
                CmLog.w(TAG, "unregister network callback: " + error.getMessage());
            }
        }
        networkCallback = null;
    }

    private void registerVolume() {
        if (volumeRegistered)
            return;
        IntentFilter filter = new IntentFilter(ACTION_VOLUME_CHANGED);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU)
            context.registerReceiver(volumeReceiver, filter, Context.RECEIVER_NOT_EXPORTED);
        else
            context.registerReceiver(volumeReceiver, filter);
        volumeRegistered = true;
    }

    private void unregisterVolume() {
        if (!volumeRegistered)
            return;
        volumeRegistered = false;
        try {
            context.unregisterReceiver(volumeReceiver);
        } catch (IllegalArgumentException ignored) {
        }
    }

    private void registerPower() {
        if (powerRegistered)
            return;
        // Sticky: tells how it is now.
        Intent battery = context.registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
        powered = battery != null && battery.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0) != 0;
        IntentFilter filter = new IntentFilter(Intent.ACTION_POWER_CONNECTED);
        filter.addAction(Intent.ACTION_POWER_DISCONNECTED);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU)
            context.registerReceiver(powerReceiver, filter, Context.RECEIVER_NOT_EXPORTED);
        else
            context.registerReceiver(powerReceiver, filter);
        powerRegistered = true;
    }

    private void unregisterPower() {
        if (!powerRegistered)
            return;
        powerRegistered = false;
        context.unregisterReceiver(powerReceiver);
    }

    @SuppressWarnings("deprecation")
    private void updateLocks(boolean hold) {
        if (hold) {
            if (wakeLock == null) {
                PowerManager power = context.getSystemService(PowerManager.class);
                if (power != null) {
                    wakeLock = power.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "CloudMus:WebRemote");
                    wakeLock.setReferenceCounted(false);
                }
            }
            if (wakeLock != null && !wakeLock.isHeld()) {
                wakeLock.acquire();
                CmLog.i(TAG, "wake lock acquired");
            }
            if (wifiLock == null) {
                WifiManager wifi = context.getApplicationContext().getSystemService(WifiManager.class);
                if (wifi != null) {
                    int mode = Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q
                            ? WifiManager.WIFI_MODE_FULL_LOW_LATENCY
                            : WifiManager.WIFI_MODE_FULL_HIGH_PERF;
                    wifiLock = wifi.createWifiLock(mode, "CloudMus:WebRemote");
                    wifiLock.setReferenceCounted(false);
                }
            }
            if (wifiLock != null && !wifiLock.isHeld()) {
                wifiLock.acquire();
                CmLog.i(TAG, "wifi lock acquired");
            }
        } else {
            if (wakeLock != null && wakeLock.isHeld()) {
                wakeLock.release();
                CmLog.i(TAG, "wake lock released");
            }
            if (wifiLock != null && wifiLock.isHeld()) {
                wifiLock.release();
                CmLog.i(TAG, "wifi lock released");
            }
        }
    }
}
