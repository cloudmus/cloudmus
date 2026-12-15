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
import android.os.Build;
import android.os.PowerManager;

// The Android side of the web remote (docs/web-remote.md) in the :playback
// process: watches network and media volume changes while the remote is
// enabled, and holds a partial wake lock and a Wi-Fi lock while any client
// page is open. All methods are called on the service's main thread.
final class RemoteHost {
    private static final String TAG = "RemoteHost";
    private static final String ACTION_VOLUME_CHANGED = "android.media.VOLUME_CHANGED_ACTION";
    private static final String EXTRA_VOLUME_STREAM_TYPE = "android.media.EXTRA_VOLUME_STREAM_TYPE";

    private final Context context;
    private boolean enabled;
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

    RemoteHost(Context context) {
        this.context = context;
    }

    void update(boolean enabled, int clients) {
        if (enabled != this.enabled) {
            this.enabled = enabled;
            CmLog.i(TAG, "web remote " + (enabled ? "enabled" : "disabled"));
            if (enabled) {
                registerNetwork();
                registerVolume();
            } else {
                unregisterNetwork();
                unregisterVolume();
            }
        }
        updateLocks(enabled && clients > 0);
    }

    void release() {
        enabled = false;
        unregisterNetwork();
        unregisterVolume();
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
