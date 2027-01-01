package app.cloudmus.mobile;

import android.Manifest;
import android.app.ActivityManager;
import android.content.Context;
import android.content.pm.PackageManager;
import android.media.AudioDeviceInfo;
import android.media.AudioManager;
import android.os.Build;

import java.util.ArrayList;
import java.util.List;

// The microphones for adjusting the speakers (docs/web-remote.md), as the C++
// core in this process asks for them (ServiceMain.cpp).
final class Microphones {
    private Microphones() {
    }

    // Four strings for each: Android's number for it now, an id that stays,
    // its name, and "yes" for a Bluetooth one. The phone's own come first.
    @SuppressWarnings("unused")
    static String[] inputs() {
        Context context = CmLog.context();
        AudioManager audio = context == null ? null : context.getSystemService(AudioManager.class);
        if (audio == null)
            return new String[0];
        List<String> own = new ArrayList<>();
        List<String> others = new ArrayList<>();
        for (AudioDeviceInfo device : audio.getDevices(AudioManager.GET_DEVICES_INPUTS)) {
            int type = device.getType();
            boolean builtIn = type == AudioDeviceInfo.TYPE_BUILTIN_MIC;
            boolean bluetooth = type == AudioDeviceInfo.TYPE_BLUETOOTH_SCO || type == 26; // TYPE_BLE_HEADSET
            // Not the line of a call, a tuner or another app's sound.
            if (!builtIn && !bluetooth && type != AudioDeviceInfo.TYPE_WIRED_HEADSET
                && type != AudioDeviceInfo.TYPE_USB_DEVICE && type != AudioDeviceInfo.TYPE_USB_HEADSET
                && type != AudioDeviceInfo.TYPE_LINE_ANALOG)
                continue;
            String address = Build.VERSION.SDK_INT >= 28 ? device.getAddress() : "";
            String name = device.getProductName().toString();
            List<String> list = builtIn ? own : others;
            list.add(String.valueOf(device.getId()));
            // A USB one's address is the socket it's in, not itself.
            list.add(type + "/" + (builtIn ? address : name));
            list.add(builtIn && !address.isEmpty() ? name + " (" + address + ")" : name);
            list.add(bluetooth ? "yes" : "");
        }
        own.addAll(others);
        return own.toArray(new String[0]);
    }

    // Why it can't be recorded now, as the core's error; empty if it can.
    // Without this Android would give silence in place of an error.
    @SuppressWarnings("unused")
    static String refusal() {
        Context context = CmLog.context();
        if (context == null)
            return "no_microphone";
        if (!permitted(context))
            return "microphone_denied";
        if (onScreen(context)) {
            MicrophoneService.startIfWanted(context);
            return "";
        }
        return MicrophoneService.isRunning() ? "" : "in_background";
    }

    static boolean permitted(Context context) {
        return context.checkSelfPermission(Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED;
    }

    // The UI is another process of ours.
    static boolean onScreen(Context context) {
        ActivityManager activities = context.getSystemService(ActivityManager.class);
        List<ActivityManager.RunningAppProcessInfo> processes
            = activities == null ? null : activities.getRunningAppProcesses();
        if (processes != null) {
            for (ActivityManager.RunningAppProcessInfo process : processes) {
                if (process.uid == android.os.Process.myUid()
                    && process.importance <= ActivityManager.RunningAppProcessInfo.IMPORTANCE_FOREGROUND)
                    return true;
            }
        }
        return false;
    }
}
