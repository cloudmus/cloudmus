# GWM head units: volume, storage access and the microphone

An investigation of 2026-11-25 on a GWM Haval head unit (logs from the unit,
then its firmware). Storage access has a first fix (commit `1617037`, see
"Storage"). On a fixed volume the app sets the player's own; reaching the
unit's volume is open work.

## In short

- **Volume.** The unit's Android has a fixed volume: setting it does nothing.
  The unit's own volume lives in a GWM system service that only system apps may
  write to. CloudMus sets its player's own volume there instead.
- **Storage.** GWM replaced Android's permission request and app info screen
  with its own pages. Those pages don't know about storage. Android's own
  Settings app is still installed, and storage can be granted from there.
- **No folder picker.** No app on the unit handles `OPEN_DOCUMENT_TREE`,
  `OPEN_DOCUMENT` or `GET_CONTENT`. CloudMus has a dialog of its own.
- **Microphone.** Android's fast capture is wired to the radio tuner on the
  unit, so it recorded pure silence. CloudMus records the ordinary way now. Not
  checked on the unit.
- **USB drives** should be readable with the storage permission alone, going
  by the firmware. Not checked on the unit.

## The unit

- GWM Haval, Qualcomm SA8155. Android 9 (API 28) runs as a virtualized guest
  on QNX.
- Fingerprint
  `Android/sa8155_v35_ovs_st_b/sa8155_v35_ovs_st_b:9/PQ1A.190105.004/80:user/test-keys`.
- The firmware is `GW35OVBPU1G091203B11`, dumped on vm-host in
  `~/prog/my/cloudmus/GWM/GW35OVBPU1G091203B11/GW_V35_Images`, with notes
  beside it (`GW35OVBPU1G091203B11-architecture.md`).

### Reading the firmware

`system.img` and `vendor.img` are Android sparse images over ext4. `7z l|x`
reads them without mounting. APK manifests and resources: `aapt dump
xmltree|resources|badging` from the SDK's build-tools. Code: `dexdump -d` on
the `classes*.dex` inside an APK.

Some APKs carry no dex: their code is only in `oat/arm64/*.vdex`.
`services.jar`, `framework.jar` and `GWMSystemSettings` are among them. These
vdex files are v019, and `GWMSystemSettings.vdex` holds compact dex
(`cdex001`), which `dexdump` can't read. Without vdexExtractor or
`compact_dex_converter`, only their strings can be read (`strings -n 5`).
With jadx, the readable dex becomes Java.

## Volume

### What the user saw

Before CloudMus checked for a fixed volume: the volume slider was at the
maximum when the player's screen opened. It moved, but the volume didn't
change. The volume in the system's notification shade worked.

### What CloudMus does

- `UiBridge.volume()` reads `STREAM_MUSIC` with `getStreamVolume()` and
  `getStreamMaxVolume()`, and gives nothing where
  `AudioManager.isVolumeFixed()` is true. The log's `Volume` line says what it
  found. `UiBridge.setVolume()` sets it with `setStreamVolume()`.
- On the C++ side: `Platform::readVolume()` and
  `Platform::setSystemVolume()` (`fronts/mobile/src/Ui/Platform.cpp`). The
  slider is in `qml/TrackPanel.qml` (a swipe up or down the cover).
- With no system volume to set (`systemVolumeMax` 0), the slider sets the
  player's own (`ViewModel::NowPlaying::volume`, mpv's `volume`, kept across
  restarts). It only makes the music quieter than the unit's volume.
- Not checked on the unit yet.

### What the firmware shows

1. **The volume is fixed.** `config_useFixedVolume` is `true` in
   `framework-res.apk` (`config_handleVolumeKeysInWindowManager` is `true`
   too). With a fixed volume Android reports the maximum to apps and ignores
   `setStreamVolume()` and `adjustStreamVolume()`. That accounts for the
   whole symptom.
2. **The shade goes through GWM's own service, not `AudioManager`.** In
   `system/priv-app/GWMSystemUI` the chain is:
   - `com.gwm.systemui.data.repository.VolumeRepository`
   - `com.gwm.gdc.systemsettings.viewmodel.sound.VolumeViewModel`, key
     `AUDIO_MEDIA_VOLUME`
   - `…datasource.bux.BuxDataSource`, which maps it to
     `sys.settings.audio.media_volume`
   - `com.gwm.gdc.datasource.DataSourceProxy`
   - `com.gwm.android.adapter.client.GwmAdapterClient`, which gets the
     `gwm_adapter` binder from `ServiceManager.getService()` (by reflection)

   Navigation, phone, voice and ringtone volumes have keys of the same kind
   (`sys.settings.audio.phone_volume` and so on). The values are strings.
3. **The `gwm_adapter` service** is `system/priv-app/GwmAdapterServer`
   (`com.gwm.android.adapter.server`, `sharedUserId` `android.uid.system`).
   Its interface is `com.gwm.android.adapter.IGwmAdapterService`, with
   `setData`, `getData`, `getDataForcely` and
   `registerDataChangeListener`/`unregisterDataChangeListener`.
   - SELinux: the service is labeled `gwm_adapter_service`. That label is in
     `app_api_service`, so a third-party app (`untrusted_app`) may look it up.
   - `setData` requires `com.gwm.android.adapter.permission.SET_DATA`, which
     is `signature|privileged` (0x12). A third-party app doesn't get it, and
     `pm grant` can't give it.
   - `com.gwm.android.adapter.permission.GET_DATA` is `normal` (0x0), so any
     app that declares it gets it. What the server checks on `getData` and on
     listener registration hasn't been read.

`gwm_adapter`'s write permission isn't to be worked around. That would mean
getting past a system service's access check. The ways below stay within what
a third-party app is allowed.

### Open questions

1. **Read the unit's volume.** With `GET_DATA` declared, can we read
   `sys.settings.audio.media_volume` (and its range) and follow its changes?
   This needs the exact AIDL contract (transaction codes; the Parcelable
   `com.gwm.android.adapter.a.c`, whose fields are a key, an array of keys and
   an array of values) and the format of the value.
2. **Open the system volume panel.** Does GWMSystemUI, or another GWM app,
   export an activity, service or broadcast that shows
   `com.gwm.systemui.dialog.VolumeDialog` or the shade's sound panel? Or one
   that opens the sound page of the settings (`GWMSystemSettings`,
   `GWMVehicleSettings`)? Exact action or component, and the permission it
   takes.
3. **Volume keys.** How are `KEYCODE_VOLUME_UP/DOWN` and the steering-wheel
   keys handled (`CarService`, `CarInput.InputService` in GwmAdapterServer)?
   With a fixed volume, does anything an app can call reach the unit's volume,
   such as a MediaSession with a `VolumeProviderCompat` or
   `AudioManager.adjustVolume()`?
4. **Other public paths.** Is `android.car.media.CarAudioManager` (volume
   groups) here, and what does it need? GWM's own media apps hold
   `android.car.permission.CAR_CONTROL_AUDIO_VOLUME`. Check its protection
   level, and whether volume groups mean anything with a fixed volume. Also
   check `com.beantechs.adapterservice` and the
   `com.beantechs.permission.ext.*` permissions.
5. **The player's own volume** works without any of this: mpv's `volume`
   (the prebuilt libmpv has no `ao-volume` and applies it in `ao.c`:
   `docs/android.md`, "Open issue: a click on pause and track change") or Media3's. It can only make the music quieter than the unit's
   volume, not louder.

Places to look: `GWMSystemUI.apk` and `GwmAdapterServer.apk` (both with dex),
`CarService.apk` and `system/framework/arm64/boot-android.car.vdex`,
`GWMSystemSettings`, `GWMVehicleSettings`, `AudioTuning`, `GWMMediaMixService`,
`vendor.img:etc/audio_policy_configuration.xml`, and SELinux in
`system/etc/selinux/plat_service_contexts`, `plat_sepolicy.cil` and
`vendor.img:etc/selinux/`.

### Proposal

Where `AudioManager.isVolumeFixed()` is true, the slider sets the player's own
volume (done). Once the questions above are answered:

- if question 1 works, the slider shows the unit's volume, read-only, or a
  hint sits next to the player's slider;
- if question 2 finds a way, a button opens the system's volume panel.

### The QNX audio service (option 3) and its probe

A later static pass over `system.img`/`vendor.img` (2026-11-30; full options
table on vm-host in `GWM/GW35OVBPU1G091203B11-volume-task.md`) found the one
path that doesn't need a platform key: the unit's "hardware" volume lives in a
**QNX-side FDBus service, `svc://fdbus_qnx_audio`**. The Android audio HAL
(`vendor/lib64/hw/audio.primary.msmnile.so`) is its FDBus client and calls
`setVolume(bus, volume, flag)`, `muteBus`, `unmuteBus` on it; media is
`BUS00_MEDIA` (bus 0). This is the audio analogue of what the `autobright` app
does for brightness over the CAN service (`other/gwm-hut-autobright`): a raw
TCP client to the QNX host `193.18.2.100`, needing only `INTERNET`, with
Android's permission checks never in the path.

The difference from brightness: that service's port isn't fixed — the FDBus
name-server at `193.18.2.100:60000` (`vendor/etc/init/fdbus-name-server.rc`)
hands it out. So the first unknowns are the **port**, then the FDBus **method
codes** and the **protobuf shape** of `setVolume`/`getVolume` (wired constants
in the HAL — a disasm or live capture, not readable statically).

`AudioVolumeProbe.java` (reached from **Developer tools → Head unit → "Probe
audio volume"**, Android only) covers the first unknown and is read-only: it
resolves `fdbus_qnx_audio` (and two sibling services, as a control) through the
name-server and dumps every byte of every answer to the log — hex, ASCII, and
any `tcp://…`/`svc://…` it can scan out — so the port can be read off a live
unit. It never sends a `setVolume`/mute invoke (unknown codes could mute or
disturb the whole car's audio); if a `tcp://` endpoint turns up it only
connects and listens. The FDBus framing is the `autobright` client's,
verified live on the same host; the name-server message codes are guessed
across a small spread because they vary by FDBus version, and the point is the
dump, not a clean parse.

To capture it on the unit:

1. Install the arm64 APK and open CloudMus on the head unit.
2. If Developer tools are hidden: Settings → About, tap the version five times.
3. Settings → Developer tools → **Head unit** → **Probe audio volume**. It runs
   for about a minute (several connections, each read for a couple of seconds).
   Leave the app in the foreground until the line about it being done appears.
4. Settings → Developer tools → **Log** → **Export zip** (or pull the log from
   `Download/Cloudmus/logs`), and send it over. The relevant lines are tagged
   `AudioVolumeProbe`; the final `=== audio FDBus probe done … ===` line sums
   up which services answered and which URLs were seen.

What the dump should settle: whether `fdbus_qnx_audio` resolves for an ordinary
app and on what `tcp://…:PORT`, and whether the siblings resolve (if they do
and audio doesn't, that's itself the answer). The method codes and protobuf
schema for `setVolume` are a separate, later step.

## Microphone

### What the user saw

Adjusting the speakers by the microphone heard nothing (logs of 2026-12-30,
build `0.8.0-135-gb1b27b1b`). The permission was granted and the recording
opened without an error, but every window had `level dB -inf`: samples of exactly
zero, where a microphone gives at least noise.

### What the firmware shows

1. miniaudio opens AAudio in its low latency mode by default, which asks Android
   for a capture with the `FAST` flag.
2. `libaudiopolicymanagerdefault.so`: an input profile without `FAST` suits a
   request with it (`IOProfile::isCompatibleProfile`), and the flag goes on to
   the audio HAL.
3. `vendor.img:lib64/hw/audio.primary.msmnile.so`, where it opens an input: at
   48 kHz with `FAST` it takes the path `low-latency-record`, otherwise
   `audio-record`.
4. `vendor.img:etc/mixer_paths_adp.xml`: `audio-record` is `SEC_TDM_TX_1`, but
   `low-latency-record` is `SEC_TDM_TX_3`, the line of all the `capture-fm`
   paths: the radio tuner.

That the unit loads `mixer_paths_adp.xml` is inferred: only that one has the
paths for 4 and 7 channels the HAL asks for. In `mixer_paths_custom.xml` both
paths are the same line.

### Done, not checked on the unit

`MicrophoneCapture` asks for the ordinary capture on Android
(`ma_performance_profile_conservative`). The log (`cloudmus.webremote.microphone`)
tells which input was opened, the loudest sample and what broke a recording off.

If it's still silent: GWM has a microphone switch of its own among its privacy
settings (`gwm_privacy_mic_main_status` in
`system.img:system/etc/gwm_privacy_default.xml`, on by default). What it does to
an app's recording hasn't been read.

## Storage

### What the user saw

- The storage request at start (`WRITE_EXTERNAL_STORAGE`, Android 8–9), and
  "Access to media storage" (`READ_EXTERNAL_STORAGE`), came back refused at
  once, with no dialog: `permissions result: […] [-1]`, a dozen times in a
  row.
- "Grant access" opened GWM's app page, which lists only Internet.
- Saving a track reported an error. The track was in fact saved, to the
  app's own folder: `save stage=shared … WRITE_EXTERNAL_STORAGE denied`,
  then `save stage=fallback location=…/Android/data/app.cloudmus.mobile/files/Music/CloudMus`.

### What the firmware shows

1. **GWM handles the permission request.**
   `com.gwm.settings.view.ui.permission.AuthorizationActivity` in
   `com.gwm.app.settings` (`system/app/GWMSystemSettings`) is exported with
   `android.content.pm.action.REQUEST_PERMISSIONS`. `services.vdex` names it
   too. The stock `GrantPermissionsActivity` in PackageInstaller is still
   there, unchanged, but it isn't what opens.
2. **GWM's page knows three permission groups:** `CAMERA`, `LOCATION`,
   `MICROPHONE` (in its strings: `CAMERA`, `RECORD_AUDIO`,
   `ACCESS_FINE/COARSE_LOCATION`, `ACCESS_NETWORK_STATE`). Storage isn't
   among them, so a storage request is refused without a dialog. The same
   code has `WhiteApp`, `PolicyFileModel` and `PolicyHttpModel` (an app
   whitelist, a local or downloaded policy). Their logic is in compact dex
   and hasn't been read.
3. **GWM handles the app info screen.**
   `android.settings.APPLICATION_DETAILS_SETTINGS` resolves only to
   `com.gwm.settings.view.ui.MainActivity`. GWM removed that filter from
   Android's own Settings (`com.android.settings`).
4. **Android's own Settings is still reachable.** Its
   `.applications.InstalledAppDetails` (an alias of `InstalledAppDetailsTop`)
   and `Settings$ManageApplicationsActivity` are exported, with no permission.
   From the app's page there (Permissions → Storage), PackageInstaller's
   stock screen grants it. Settings holds `GRANT_RUNTIME_PERMISSIONS`.
   PackageInstaller's `ManagePermissionsActivity` itself needs
   `GRANT_RUNTIME_PERMISSIONS`, so an app can't open it directly.
5. **No document picker.** There's no DocumentsUI. None of the 172 APKs in
   `system/app` and `system/priv-app` handles `OPEN_DOCUMENT_TREE`,
   `OPEN_DOCUMENT` or `GET_CONTENT`.
6. **MediaStore needs the permission too.** The `media` provider's read
   permission is `READ_EXTERNAL_STORAGE`.
7. **USB drives are mounted for apps.** `build.prop` has
   `persist.sys.adoptable=force_on`, and `StorageManagerService` (its
   `onVolumeCreatedLocked` is Android's own) makes a public volume visible to
   apps only on an adoptable disk. So a drive should be at `/storage/<UUID>`,
   readable with `READ_EXTERNAL_STORAGE`. GWM's own USB player asks for
   nothing more than the storage permissions. `vold` knows vfat and exfat;
   there's no trace of NTFS.

### Done

Commit `1617037`: when `com.gwm.app.settings` is installed
(`GwmAppSettings.present()`), "Grant access" (`UiBridge.grantMusicStorage()`)
and "Access to media storage" (`MainActivity.requestMusicPermission()`) open
Android's own app page. If that page can't open, they open its list of apps,
and only after that do they fall back to what other devices do. The log says
which screen opened (`GwmAppSettings: opened …` or `can't open …`).

A dialog of the app's own picks folders and files, and USB drives show up as
playlists by themselves ("USB drives and cards" in
[`../android.md`](../android.md)).

### Open

- **Check it on the unit:** grant storage from Android's page, then save a
  track. The log should show `save stage=shared-file`.
- **After a reboot,** is the permission still there? GWM's settings have a
  `BootBroadcastReceiver` (`BOOT_COMPLETED`, `ACCOUNT_STATUS_CHANGED`,
  `REVOKE_AGREEMENT_RESULT`), and whether it revokes anything isn't known.
- **The fallback isn't an error.** When saving ends up in the app's own
  folder, the message should say where the track went, not report a failure.
- **USB drives:** grant storage, plug a drive in, open its playlist, pick a
  folder on it in the source's settings, take it out while it plays. The log
  has the volume's path, UUID and whether it can be read (`StorageVolumes`).
- **For development only,** `adb shell pm grant app.cloudmus.mobile
  android.permission.READ_EXTERNAL_STORAGE` (and `WRITE_…`) should work if
  adb is on (the engineering menu) and the permission isn't system- or
  policy-fixed.
