package app.cloudmus.mobile;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.hardware.usb.UsbConstants;
import android.hardware.usb.UsbDevice;
import android.hardware.usb.UsbManager;
import android.os.Build;
import android.os.Environment;
import android.os.StatFs;
import android.os.storage.StorageManager;
import android.os.storage.StorageVolume;
import android.system.Os;
import android.system.OsConstants;

import org.json.JSONException;
import org.json.JSONObject;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.TreeSet;
import java.util.UUID;
import java.util.concurrent.ConcurrentHashMap;

// Each process watches the system itself. A volume can still look mounted
// between EJECT and UNMOUNTED, when the player already has to let it go.
final class StorageVolumes {
    private static final String TAG = "StorageVolumes";
    private final Set<String> leaving = ConcurrentHashMap.newKeySet();
    private final Map<StorageVolume, File> broadcastRoots = new ConcurrentHashMap<>();

    static final class Volume {
        final String uuid;
        final String id;
        final String title;
        final String path;
        final boolean removable;
        final boolean readable;
        final boolean writable;

        Volume(String uuid, String title, File root, boolean removable, boolean mounted, boolean readOnly) {
            this.uuid = uuid;
            this.title = title;
            path = root == null ? "" : root.getAbsolutePath();
            this.removable = removable;
            readable = mounted && root != null && root.list() != null;
            writable = readable && !readOnly && writableDirectory(path);
            id = uuid != null ? uuid : UUID.nameUUIDFromBytes((title + ":" + capacity(path))
                .getBytes(StandardCharsets.UTF_8)).toString();
        }

        JSONObject forPicker() throws JSONException {
            return new JSONObject().put("title", title).put("path", path)
                .put("removable", removable).put("readable", readable);
        }

        void log(String event) {
            CmLog.i(TAG, event + " path=" + path + " uuid=" + uuid + " id=" + id
                + " readable=" + readable + " writable=" + writable);
        }
    }

    private static long capacity(String path) {
        try {
            return path.isEmpty() ? 0 : new StatFs(path).getTotalBytes();
        } catch (IllegalArgumentException error) {
            return 0;
        }
    }

    private static boolean writableDirectory(String path) {
        try {
            return Os.access(path, OsConstants.W_OK | OsConstants.X_OK);
        } catch (android.system.ErrnoException error) {
            return false;
        }
    }

    private File root(StorageVolume volume) {
        if (volume.isPrimary())
            return Environment.getExternalStorageDirectory();
        if (Build.VERSION.SDK_INT >= 30) {
            File root = volume.getDirectory();
            if (root != null)
                return root;
        }
        String uuid = volume.getUuid();
        return uuid != null ? new File("/storage", uuid) : broadcastRoots.get(volume);
    }

    private File visibleRoot(StorageManager manager, StorageVolume volume) {
        File root = root(volume);
        if (root != null)
            return root;
        // Before API 30 a UUID-less volume may only have a path in the
        // mount broadcast. On restart try the roots visible to this app.
        File[] candidates = new File("/storage").listFiles();
        if (candidates != null) {
            for (File candidate : candidates) {
                if (volume.equals(manager.getStorageVolume(candidate)))
                    return candidate;
            }
        }
        return null;
    }

    boolean isLeaving(String path) {
        return leaving.stream().anyMatch(root -> path.equals(root) || path.startsWith(root + "/"));
    }

    private Volume describe(Context context, StorageVolume volume, File root, boolean mounted) {
        return new Volume(volume.getUuid(), volume.getDescription(context), root, volume.isRemovable(),
            mounted, Environment.MEDIA_MOUNTED_READ_ONLY.equals(volume.getState()));
    }

    List<Volume> mounted(Context context, boolean includePrimary) {
        List<Volume> result = new ArrayList<>();
        StorageManager manager = context.getSystemService(StorageManager.class);
        if (manager == null)
            return result;
        for (StorageVolume volume : manager.getStorageVolumes()) {
            if (!volume.isRemovable() && !(includePrimary && volume.isPrimary()))
                continue;
            String state = volume.getState();
            File root = visibleRoot(manager, volume);
            boolean mounted = (Environment.MEDIA_MOUNTED.equals(state) || Environment.MEDIA_MOUNTED_READ_ONLY.equals(state))
                && (root == null || !isLeaving(root.getAbsolutePath()));
            if (volume.isPrimary() || mounted)
                result.add(describe(context, volume, root, mounted));
        }
        result.sort(Comparator.comparing((Volume v) -> v.removable).thenComparing(v -> v.path));
        return result;
    }

    interface VolumeEvent {
        void changed(String action, String path, boolean removable);
    }

    BroadcastReceiver watch(Context context, VolumeEvent event) {
        BroadcastReceiver receiver = new BroadcastReceiver() {
            @Override public void onReceive(Context ignored, Intent intent) {
                String action = intent.getAction();
                StorageVolume volume = intent.getParcelableExtra(StorageVolume.EXTRA_STORAGE_VOLUME);
                String path = intent.getData() == null ? null : intent.getData().getPath();
                File root = path == null ? (volume == null ? null : root(volume)) : new File(path);
                path = root == null ? "" : root.getAbsolutePath();
                boolean mounted = Intent.ACTION_MEDIA_MOUNTED.equals(action);
                if (!path.isEmpty()) {
                    if (mounted) {
                        leaving.remove(path);
                        if (volume != null && volume.getUuid() == null)
                            broadcastRoots.put(volume, root);
                    } else {
                        leaving.add(path);
                        if (volume != null)
                            broadcastRoots.remove(volume);
                    }
                }
                boolean removable = volume == null ? !path.equals(Environment.getExternalStorageDirectory().getPath())
                    : volume.isRemovable();
                // Release native files before any filesystem checks.
                event.changed(action, path, removable);
                if (volume != null)
                    describe(context, volume, root, mounted).log(action);
                else
                    CmLog.i(TAG, action + " path=" + path + " uuid=null readable="
                        + (mounted && root != null && root.list() != null));
            }
        };
        IntentFilter filter = new IntentFilter(Intent.ACTION_MEDIA_MOUNTED);
        filter.addAction(Intent.ACTION_MEDIA_EJECT);
        filter.addAction(Intent.ACTION_MEDIA_UNMOUNTED);
        filter.addAction(Intent.ACTION_MEDIA_REMOVED);
        filter.addAction(Intent.ACTION_MEDIA_BAD_REMOVAL);
        filter.addDataScheme("file");
        register(context, receiver, filter);
        return receiver;
    }

    static void register(Context context, BroadcastReceiver receiver, IntentFilter filter) {
        if (Build.VERSION.SDK_INT >= 33)
            context.registerReceiver(receiver, filter, Context.RECEIVER_NOT_EXPORTED);
        else
            context.registerReceiver(receiver, filter);
    }

    static Set<String> usbStorage(Context context) {
        Set<String> devices = new TreeSet<>();
        UsbManager manager = context.getSystemService(UsbManager.class);
        if (manager != null) {
            for (UsbDevice device : manager.getDeviceList().values()) {
                for (int i = 0; i < device.getInterfaceCount(); ++i) {
                    if (device.getInterface(i).getInterfaceClass() == UsbConstants.USB_CLASS_MASS_STORAGE) {
                        devices.add(device.getDeviceName());
                        break;
                    }
                }
            }
        }
        return devices;
    }
}
