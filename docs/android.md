# Android (the mobile front, MVP)

`fronts/mobile/` is a QML front for Android — phones and car head units —
with a Linux build of the same code for debugging.

## Layout

- **Core**: the desktop front's own `App::Core` and view models
  (`core/`, the `cloudmus-core` library, shared with the desktop front), kept to Qt 6.7 APIs. On top,
  `src/App/MobileCore` adds what only a phone or a car has, and `src/Remote`
  offers it all to views in another process. A replica only carries
  properties, signals and slots, so what is offered acts through slots, passes
  plain types, and gives each property a notify signal of its own.
- **Backends**: the APK carries the Rust local-folder executable and CPython
  with Yandex Music and YouTube Music. The service runs each over stdio.
  Android extracts `libcmlocalfolder.so` and `libcmpython.so` to its
  executable library directory. The Python runtime and packages are
  unpacked into app files on first run (`tools/bundle-python.sh`).
  QuickJS-ng for the YouTube backend is built along with the app and packaged
  as `libqjs.so`.
  The local-folder source can start if Python preparation fails. APKs are
  built for arm64-v8a and x86_64.
- **Views** (`qml/`, `src/Ui`): `Ui::Backend` hands QML the view models
  themselves (one process) or replicas of them (`Remote::Host`).
- **Android** (`android/`): the player is a Media3 `MediaLibraryService` in
  its own process (`:playback`) which loads only `libcloudmus-core.so`. It
  starts in tens of milliseconds, keeps playing when the UI process is
  killed, answers media buttons and Android Auto, and resumes the last
  track. The UI process (Qt) connects to the core over a local socket. While
  the UI is hidden (its event loop stopped) the core holds back `NowPlaying`
  and the toasts, so a return shows the current track at once rather than all
  that played meanwhile, and only the toasts of the last 10 seconds
  (`ViewModel::ViewSession`, `Remote::Host`). While
  its screen is up it also binds the service (`BIND_IMPORTANT`), which carries
  nothing but priority: without it Android counts the core as a background
  service, and it and the sources it spawns run only on the slow processors (a
  source then took 3 s to start instead of 0.7 s). A source's log says where
  its start went (`rpc_common/startup.py`).
- **Language**: the desktop's `I18n::Translator` and language list, in both
  processes: the core's (texts the view models build) and the views' own
  (`Ui::Localizer`, QML `qsTr`). The choice is Auto or one language, set
  under Settings → Interface and saved by the core (`SettingsScreen.language`);
  Auto follows the system, which the UI process reports to the core, as the
  playback service can't tell it. Texts live in `core/translations`, in
  one catalog with the desktop's (`docs/development.md`, "Translations").
  Developer tools stay English.
- **Log**: `Logging::` (C++) and `CmLog` (Java) write one format, one file per
  process, mirrored to `Download/Cloudmus/logs` (and the app's external
  files dir). The Log page reads it back. Startup milestones are lines
  tagged `Startup` with the seconds since the system booted.

## Desktop

```bash
CMAKE_PREFIX_PATH=~/Qt/6.7.3/gcc_64 cmake -S fronts/mobile -B fronts/mobile/build -G Ninja
cmake --build fronts/mobile/build
export CLOUDMUS_DEV_BACKENDS=1                 # the backends of this checkout
fronts/mobile/build/cloudmus-mobile            # one process
fronts/mobile/build/cloudmus-mobile --split    # core in its own process, as on Android
ctest --test-dir fronts/mobile/build -j$(nproc)  # CLOUDMUS_MOBILE_SHOTS=<dir> saves screenshots
```

Offscreen the tests draw in software, where shaders and effects show nothing
(the touch ripple falls back to a flat highlight, covers stay square). To see
them in the screenshots, run under Xvfb with OpenGL:

```bash
Xvfb :97 -screen 0 1280x1024x24 -nolisten tcp &
DISPLAY=:97 QT_QPA_PLATFORM=xcb QSG_RHI_BACKEND=opengl CLOUDMUS_MOBILE_SHOTS=/tmp/shots \
    fronts/mobile/build/tests/cloudmus-mobile-tests
```

It shares the settings, sign-ins and history of an installed desktop CloudMus;
set `XDG_CONFIG_HOME` and `XDG_CACHE_HOME` to keep them apart.

Any Qt ≥ 6.7 works on the desktop; keep to 6.7 APIs (see below).

## Building the APK

Qt 6.7.3 is the newest release that supports Android 8 (API 26); 6.8 needs
Android 9. Setup:

```bash
pip install aqtinstall
aqt install-qt linux desktop 6.7.3 linux_gcc_64 -O ~/Qt -m qtremoteobjects qtshadertools
aqt install-qt linux android 6.7.3 android_arm64_v8a -O ~/Qt -m qtremoteobjects qtshadertools
aqt install-qt linux android 6.7.3 android_x86_64 -O ~/Qt -m qtremoteobjects qtshadertools  # the emulator
```

Qt Shader Tools builds the views' own shaders (`fronts/mobile/shaders/`, such
as the touch ripple) to `.qsb`, for the desktop kit and Android alike.

Plus an Android SDK with `platforms/android-34` and `build-tools/35.0.0`,
NDK r26b (`ndk/26.1.10909125`), JDK 17 (`CLOUDMUS_JAVA17_HOME`) and Rust.
The libmpv source build also needs CMake, Meson, Ninja, pkg-config and nasm
(for x86_64); install `meson glad2` in the repo's `.venv` (glad generates
libplacebo's OpenGL headers). Install the Rust target
for each ABI you build.

```bash
rustup target add aarch64-linux-android x86_64-linux-android
```

```bash
./build-android.sh                    # arm64-v8a → dist/CloudMus-<version>-arm64-v8a.apk
./build-android.sh x86_64             # for the emulator
```

`CLOUDMUS_GA4_MEASUREMENT_ID` and `CLOUDMUS_ANDROID_SENTRY_DSN` in the
environment turn on usage statistics and crash reports (`docs/analytics.md`,
"Android"); without them the APK sends nothing. The unstripped libraries for
the crash reports' stacks are left in `dist/symbols-android/<abi>/`.

Beside each APK it builds `dist/CloudMus-<version>-<abi>-signin.apk`,
CloudMus Sign-in (see Signing in), which also needs `platforms/android-37.2`;
`CLOUDMUS_ANDROID_HELPER=0` leaves it out.

The script builds libmpv 0.41 and FFmpeg 8.1 from the shared source pins in
`packaging/mpv/sources.txt`, using NDK r26b and API 26. Each ABI has its own
prefix, `build-android/mpv-<abi>`, with downloaded sources and dependency
stamps; reruns skip completed dependencies. Delete the prefixes after changing
source pins, patches or build options (CI keys them on `packaging/mpv/**`). Only
`libmpv.so` is shared: FFmpeg, dav1d, mbedTLS and the subtitle/render dependencies
are static inside it. It uses Qt's existing `libc++_shared.so`.

FFmpeg keeps native decoders, demuxers and lavfi filters, including the level
analyzer and equalizers. HTTPS uses mbedTLS 3.6 LTS; this requires
`--enable-version3` (LGPLv3), without GPL or nonfree code. AudioTrack and
OpenSL ES remain available; JNI/MediaCodec, Media NDK and EGL/OpenGL support
are built for future video, without Lua or Vulkan.
FFmpeg's `android_content` protocol is disabled so `content://` stays with
the core's stream callbacks, including cancellation of reads from pipes.

The script signs with a dev key, unless given another (see the script). CI
builds and publishes the arm64 APK with the other platforms (`docs/releasing.md`). Your head unit's ABI:
`adb shell getprop ro.product.cpu.abilist`.

## On a device

```bash
adb install -r -g dist/CloudMus-*-arm64-v8a.apk
adb logcat -s CloudmusStart             # startup milestones
```

- Open the app once: it asks for storage access (Android ≤ 9) so the log
  can go to `Download/Cloudmus/logs`. Android 10+ keeps it in
  `Android/data/app.cloudmus.mobile/files/logs`; **Export zip** in
  Settings → Developer tools (or on the Log page) writes a zip to
  `Download/Cloudmus`.
- Autoplay at boot is on by default; the switch is in Settings (the sliders
  icon on the playlist page).
- A head unit whose disk fills up may not boot again, so the disk is watched.
  Under 2 GB free nothing is downloaded ahead and cached tracks not in use are
  removed; under 1 GB nothing is downloaded at all, the playing track included
  (it goes on when there's room), and neither are covers saved or Python
  unpacked. A warning icon on the main screen leads to Settings, which says why.
  Other writers are bounded: logs, the covers' caches.
- Offline and at launch: what the sources listed last is on disk (the
  playlist list, each played or opened playlist's tracks in `playlist-tracks/`
  next to the settings, the active playlist) and shown at once. A playlist
  tapped with no network, or while its source is still starting, plays from
  its saved tracks (the downloaded ones sound, the rest are skipped), and a
  track picked while the source starts waits for it (up to 30 s) instead of
  failing. The fresh lists replace the saved ones when the source answers.
  Desktop does the same (shared code in `fronts/desktop`).
- The window goes on under the system's navigation bar, which is see-through, so
  the generated background reaches the screen's edge; `Theme.insetBottom` is what
  the bar covers, and what's to be read or pressed keeps clear of it. Now Playing,
  on a phone, grows out of the mini player (NowPlayingPage, over the main page):
  the bar's background reaches up to the top and its cover, title and transport
  move and grow into place (TrackPanel's `collapse`), following the finger up
  from the bar and down from the top.
- Settings apply at once. A source's page (whether it runs, its connection and
  its own settings) restarts the source when a change takes that; opening it
  starts a source left unstarted for wanting a sign-in.
- Media browsers (the car's Media Center, Android Auto) list the playlists:
  a folder for each source, even a single one (Media Center makes tabs of the
  root's folders and shows nothing else there), favorites first, as a grid of
  covers (the folders stay a list). A tap starts the playlist, waiting for its
  source if that's still coming up. Tracks inside a playlist aren't listed;
  the playing queue is, by the system's own "queue" screen. Search
  (`MediaTree::search()`) finds, in one list, the queue's tracks by title and
  artists, then playlists by title; a voice request plays the first found.
- The player's buttons beside play, previous and next (the notification, the
  car's widgets): dislike, like and close; on a GWM unit "Open CloudMus" goes
  first (below). On a car's screen through Android Auto they're dislike, like,
  shuffle and repeat instead (see Android Auto).
- GWM head units (Haval): the car's media widget follows a third-party player
  only once the unit's Media Center has picked it. The player asks for that
  itself, once, a couple of seconds after its screen first opens (a blink of
  Media Center, then the player's screen comes back; the pick is a `persist.`
  property, it stays across restarts). On any other Android, or if the
  property can't be read, nothing is asked. A tap on the player in the widget
  opens Media Center, as for any third-party player there: its "Open CloudMus"
  button brings up the player's screen. On such a unit that button goes first,
  in the row Media Center shows without unfolding; like, dislike and close
  are a row up.
- On a head unit's screen a swipe up or down the cover sets the volume: the
  system's music volume, or the player's own where Android's is fixed
  (`AudioManager.isVolumeFixed()`, as on GWM units).
- Settings (`SettingsPage.qml`) is a short list: each group of settings is a
  page of its own (`<Group>SettingsPage.qml`, in the shell `SettingsSubpage.qml`),
  the sources are listed below. The groups have the desktop's names and order;
  a new setting goes to the same group on both.
- Settings → App → Developer tools holds what's for working on the app. It's
  hidden until the version on the About page is tapped five times in a row
  (a toast says it's on); its own first switch hides it again. The device,
  the Log page (it filters by level, process, text, and "this boot"), scrolling
  and drawing experiments, and for a head unit **Export system apps** (the
  launcher's and media apps' APKs with their compiled code, into a zip, to
  decompile) and **Log system probe**.
- Developer tools → **Screen** → **16:9 (Full HD)** shows on a phone how the
  app looks on a head unit: sideways, without the system's bars, in a 16:9
  frame that is 1920×1080 at density 1 to the views (`ScreenFrame.java`). It
  applies at the next start (**Stop and close**, or swipe the app away from the
  recent ones). A head unit's own bars take some of the screen: **System
  bars** sets how much at each side, left black. By default 128 at the left, as
  on a GWM unit, which gives the app 1792×1080.
- To read the startup time: lines tagged `Startup` give `+N ms since process
  start` and `S s since boot`; `receiver:` lines name the broadcast that
  started the player. Head units differ in what they send when the car
  starts (many sleep rather than reboot, so `BOOT_COMPLETED` may not come):
  the log lists every broadcast the receiver gets.

## Signing in

The Library's sign-in card (`qml/SignInCard.qml`) offers every way this device
can carry out of those the source lists (`docs/protocol.md` §10), with the one
best for the device marked and chosen: the source's order, except that where
the built-in browser is missing, older than Chromium 100 or can't go through
the source's proxy, ahead of it come CloudMus Sign-in (if installed or
installable) and then a phone.

A sign-in keeps the app from being unloaded (`SignInService`, a foreground
service with a notification) only while it's on screen: a `code` sign-in while
the Library's page shows that source's card (behind a browser it still counts;
`LibraryScreen.watchSignIn`), one in CloudMus Sign-in while the helper is open.

- **In the browser** (`SignInWebActivity.java`): the `browser` method in a
  WebView, in the UI process. It knows no service: the method says where to
  start and when the sign-in is through. The browser connects as the source
  does (system, direct or the source's proxy). A proxy goes through
  `ProxyTunnel.java`, a local CONNECT proxy in front of the HTTP or SOCKS5
  one, which needs a WebView that takes a proxy (`PROXY_OVERRIDE`); one that
  doesn't isn't offered for a source with a proxy.
- **With an Android phone** (`PhoneSignInServer.java` → `PhoneSignInActivity.java`): for
  a head unit, whose WebView may be years old (a GWM unit's is Chromium 66,
  with no store to update it). While the QR code is on the screen, the device
  serves the method on the local network; the phone's camera opens the page it
  leads to, whose button opens CloudMus there (`cloudmus://sign-in`); a phone
  without CloudMus downloads it from that page, the head unit's own APK
  (`/CloudMus.apk`), with no internet needed. A head
  unit has a dozen interfaces, most of them its own insides, and which one the
  phone is on isn't known: the QR code holds one address, the likeliest first
  (`LocalAddresses.java`: a Wi-Fi it's a client of, then its own hotspot, then
  the rest), shown under it with **Another network** to move to the next. The
  link into CloudMus holds them all; the phone tries them at once, each over
  its own network on that subnet (not mobile data, which Android prefers to a
  Wi-Fi with no internet). The
  phone asks the user, signs in with a fresh browser session and sends the
  outcome back; the head unit submits it to its own source. The session is the
  head unit's alone. The key is in the QR code (the address's fragment) and
  never crosses the network; both messages are AES-256-GCM sealed with it, one
  result is taken, and the offer ends after 10 minutes. The phone talks only
  to addresses on a local network, since anyone can make such a link. Both
  need CloudMus, and one network (the head unit on the phone's hotspot, say).
  So it takes an Android phone, which the card says: an iPhone's Safari can't
  hand a session over, and there's no CloudMus for iOS.
- **On this device** (`SignInHelperActivity.java` → CloudMus Sign-in): the
  `browser` method in a helper app with an engine of its own, below.
- **With a code** and **Manually**: the `code` and `form` methods.

Both browsers show the page as large as the player's own screens: it gets
the views' scale (`Theme.scale`, 2.0 on a Full HD head unit) as its 100 %.
CloudMus Sign-in sets it as GeckoView's density, so the page lays itself out
for the narrower width; a WebView's density can't be set, so there it's CSS
`zoom` on the page's root. The − / % / + buttons (`PageZoom.java`, one
in each app; in CloudMus Sign-in in its menu) zoom the page further with CSS `zoom` (50–300 %, the percentage
back to 100 %), kept for the next page (the helper's browser and sign-in share it). Both resize for the keyboard
(`adjustResize`); for a keyboard that doesn't resize the window, the part of
the page it covers goes under it as padding.

### CloudMus Sign-in

`fronts/mobile/signin-helper/` is a separate app (`app.cloudmus.signin`) with
GeckoView, Firefox's engine, for signing in on a device whose WebView can't
and can't be updated, with no phone needed. It is separate because GeckoView
weighs about 97 MB per ABI (200 MB installed), more than CloudMus itself, and
needs a newer Gradle plugin and SDK (platform 37.2) than Qt 6.7's build takes.
It has no launcher icon: CloudMus starts it for a result with the method,
and it answers as `SignInWebActivity` does. Cookies come from a built-in
WebExtension (`src/main/assets/extension/`), which also routes it through the
source's proxy.

While the helper is on the screen CloudMus is in the background, where Android
stops the player's service within a minute, and the core with it. So
`SignInHelperActivity` runs in the core's process, keeps it in the foreground
(`SignInService`, with a notification) and gives the answer to the core itself,
not through the views.

Both apps are signed with one key and check each other's signature: the helper
answers no one else, and CloudMus hands the sign-in to no other build. So a
CloudMus signed otherwise (a store's own signing key) can't use the helper of a
GitHub release.

The card warns that installing it adds a second app (about 200 MB). It can be
removed under CloudMus Settings → Sources → **CloudMus Sign-in** (shown while
it's installed; Android asks) or in Android's settings; the sign-ins stay, and
signing in again needs it again.

The card offers it where the built-in browser is missing or old, and wherever
it's installed. It gets onto a device in one of two ways:

- **By hand**: `CloudMus-<version>-<abi>-signin.apk` of the same release (or
  the same `build-android.sh` run) as CloudMus, installed as any APK. Needs no
  internet on the device, nor CloudMus's right to install apps.
- **Download and install** on the card (the GitHub build only):
  `ViewModel::SignInHelperDownload` takes the newest release in the update
  feed — GitHub, or the Developer tools' update server — that has that file,
  and `SignInHelper.java` hands it to Android's installer. The `-signin.apk`
  ending keeps the app's own update from taking it for itself.

To try the card on a device with a new WebView, make an empty file
`Android/data/app.cloudmus.mobile/files/old-webview`.

### CloudMus Sign-in as a browser

The same app is a browser for links, since a head unit has none: every link
the pages open goes through `Links.open()` (never `Qt.openUrlExternally`, which
does nothing there) to `Platform::openUrl()` and `UiBridge.openUrl()`:

1. the device's own browser, if it has one (not with Developer tools' **Always use the CloudMus browser**, which skips this step to see how the helper's looks) (`ACTION_VIEW` starts, or throws
   `ActivityNotFoundException`: not asked of the package manager, whose
   answer package visibility cuts down);
2. else CloudMus Sign-in's `BrowserActivity` (`SignInHelper.browse()`), if
   it's installed and signed with this build's key;
3. else `Platform::browserNeeded()`, and `BrowserOffer.qml` offers to download
   and install it (`HelperInstaller.qml`, the same steps as the sign-in
   card's), then opens the link in it. A helper signed with another key, or an
   older one with no browser in it, gets a text of what to do instead.

CloudMus Sign-in's two modes, the browser (`BrowserActivity`) and the sign-in (`SignInActivity`), share one screen, `BrowserChrome`, and one link to the engine's extension, `Extension`. `BrowserActivity` wears the app's look: its colors, corners, Manrope and icons, in the light or dark theme the app has (`Links.theme`, as JSON in an extra). It has a bar with close, an address
that can be typed (a bare host gets https, other text goes to DuckDuckGo) and
a menu (back, forward, reload, the zoom); a pull down reloads the page. The sign-in has the same bar, theme and menu, with the address only shown (the user is about to type a password: where?). Both are given the theme as an extra (`Links.theme`).
It keeps cookies, in a GeckoView context of its own (`browser`); the sign-in
runs in the default one. Not checked: whether the sign-in's
`clearData(ALL)` (a `freshSession` method) also clears the browser's context. Anyone may start it, as
any browser may be; the sign-in activity stays closed to all but CloudMus.

## System equalizers

Poweramp Equalizer, Wavelet and the system's own sound effects find a player
by its audio session. The player process takes one session id for its life
(`CoreBridge.audioSession()`), gives it to mpv (`audiotrack-session-id`) and
announces it with Android's `OPEN_AUDIO_EFFECT_CONTROL_SESSION` broadcast when
playback first starts, and `CLOSE_…` when the player stops (`CorePlayer`).
This works with the AudioTrack output (the default) only. OpenSL ES, chosen
in Developer tools, puts each player in a session of its own, which can't be
set and which the prebuilt libmpv doesn't tell: there an equalizer doesn't
affect the music. How a libmpv of our own could tell it:
[`plans/mpv.md`](plans/mpv.md).

To check, filter the log for `audio session` and `effect session`, and see
the track's session in `adb shell dumpsys media.audio_flinger`.

## Local music and saving

The Local Folder source shows tracks saved by CloudMus and the music on USB
drives and cards (below). In the source settings you can also set a music
folder: type its absolute path, or pick it in the app's own dialog
(`PathPicker.qml`, `FolderModel`). The dialog lists the device's storage and
each mounted drive, under the app's own Android permissions; the system's
picker isn't used, as a head unit may have none. The path over the list is a
row of chips (`PathCrumbs.qml`): a tap on one goes to that folder, and a long
path is shown by its end and swiped to its beginning. Any source's `path` setting
gets it, a folder or a file (`pathKind`, `fileExtensions`). **Open file** in
the main page's menu picks a track with it, and plays it as **Open with
CloudMus** does.
The source's **Device music** setting adds the rest of the audio MediaStore
indexes; switching it on asks for Android's audio or storage permission, and
Settings → Music storage offers the question again until it's granted.

The app hands MediaStore's index to the sources that ask for it
(`hostMedia`, `docs/protocol.md` §7.10): `MusicStorage.java` writes it to
`files/android-music.json` whenever MediaStore changes, and the core sends
it with `media.setLibrary`. What a source wants (`media/wanted`) decides
whether the index lists only what CloudMus saved or everything.
With **Device music** on, Local Folder uses the full index for a music folder
set to the same shared `Music/CloudMus` folder where the index lists a saved track.

### USB drives and cards

A removable volume the app can read is in the same index (`volumes`), whatever
the sources want. `StorageVolumes.java` finds them, in both processes: the
player's for the index, the views' for the dialog. A source lists the volume's
folders itself; Local Folder shows each one as a playlist with its folders
inside.

- **Which drive it is.** A volume's id is its file system's UUID, or a hash of
  its name and size where it has none. Playlist ids start with it, so stars
  and the last playlist belong to that drive: they go when it's taken out and
  come back with it. Formatting the drive, or renaming a folder, makes a new id.
- **Plugged in again,** it gets a new `mount`, and the source reads it anew.
- **Taken out.** On `MEDIA_EJECT` the player lets go of its files at once and
  the volume leaves the index: Android kills a process that still holds a file
  there a few seconds later. The queue stays.
- **Mounted after the app started,** as when a car starts: the last playlist
  is restored, and plays if it was to, once the drive is listed.
- **Can't be read.** Without the permission the app asks for it when the drive
  is plugged in. Many phones mount USB drives for the system only; such a
  drive is only seen as a USB device, and the app says it can't read it.

To try it without a drive, on an emulator or a phone:

```bash
adb shell sm set-virtual-disk true
adb shell sm list-disks                       # disk:7,…
adb shell sm partition disk:7,… public
adb shell sm list-volumes public              # public:7,…
adb shell sm unmount public:7,…               # and `mount`
adb shell sm set-virtual-disk false
```

### Saving

CloudMus first saves to shared `Music/CloudMus`. Android 8–9 uses direct file
access with the storage permission. Android 10 and later publishes tagged files
through MediaStore. On these versions, WebM/Opus audio is repackaged as Ogg Opus
without re-encoding before the title, artist and cover are written. If shared
storage refuses the write, CloudMus uses its
app-specific Music directory or its internal files if the external volume is
unavailable. Settings → Saving tracks shows the actual destination, and the
subfolders a track goes into (none, by source, by artist, by artist and album),
as on the desktop. Android
removes app-specific files on uninstall. After a saved track disappears from
the index, CloudMus removes any empty parent folders below shared `Music/CloudMus`.

What's being saved is on the Downloads page (`DownloadsScreen`), one row per
track or playlist, with its progress, a way to cancel each or all, and Clear for
the finished ones. A playlist's download button on its page saves it; while
it's being saved the button rings with its progress and a tap opens the
Downloads page. On the main screen, saving the playing playlist, the Downloads
page and Settings are in the list's menu (⋮; on a head unit with the screen
turned to the track, in the left column), whose button rings while anything is
being saved: a head unit shows no notifications. Settings → Saving tracks →
Downloads and the system notification lead to the page too. Asking for a
playlist that is already queued does nothing.

The playback process posts the notification (`DownloadNotice.java`, channel
"Downloads"): the item being saved, how far all of it has got, and Cancel, which
stops everything. Once it's all over, the notification says how the last one
ended, unless it was cancelled. On Android 13+ saving a track or playlist asks for
the notification permission until it's granted (Android stops asking after two
refusals); without it, only the app shows progress. The playback disk-space limit also
applies to saved tracks and temporary files.

In Developer tools, **Check music storage** tests creation, writing and
deletion in the candidate locations. In the Log page, filter for
`MusicStorage` to find the SDK, permission state, volumes, available bytes
and the stage of any failed write. After changing permissions in Android
Settings or reconnecting a drive, run the check again. Vendor partitions
listed in a head unit's firmware can have different access rules at runtime.

GWM head units (Haval) put their own pages in place of Android's permission
request and app info screen. Those pages don't offer storage, so a request for
it is refused with no dialog. On such a unit, which `GwmAppSettings.java`
recognizes by GWM's settings app, the grant buttons open Android's own app
page in `com.android.settings`, where storage can be granted. If that fails,
they open its list of apps. What's still open there, and the unit's volume:
[`plans/gwm-head-unit.md`](plans/gwm-head-unit.md).

When another app offers **Open with CloudMus** for an audio file, the track
plays immediately after insertion in the current queue. Playback continues
with the rest of that queue. A provider can give CloudMus either a temporary
read grant or one that persists across restarts.

## Updates

The app updates itself as the desktop does: the core (`Update::UpdateChecker`,
`ViewModel::UpdateScreen`, shared with the desktop) asks GitHub's releases a
while after start (not for a build between tags), and an update found is
pointed at by an icon on the main page. **Check for updates** on
the About page (its Overview tab, with **What's New** and the **Introduction**)
asks at once: a newer version opens the Update page (`UpdatePage.qml`) with the
notes of every release since; otherwise the row says it's the latest or that the
check failed, or a toast does if the page was left meanwhile. How it's installed depends on the build
(`CLOUDMUS_ANDROID_DISTRIBUTION`, `build-android.sh` takes it from the
environment):

- **github** (the APK of the GitHub release, the default): the core downloads
  the release's APK into `files/updates/` (left there only until the next
  start). The first time Android asks the user to let CloudMus install apps
  (`REQUEST_INSTALL_PACKAGES`; the page leads to Android's setting and goes
  on by itself on return). `UpdateInstaller.java` hands the APK to Android's
  `PackageInstaller`; Android shows its question (from the second update on,
  on Android 12+, it may not ask). Android stops both processes; the new
  version gets `MY_PACKAGE_REPLACED` (`BootReceiver`) and, for an update the
  app started, plays on if the music was playing and opens its screen.
  Android 10+ doesn't let it open the screen from the background: a
  notification "CloudMus is updated" to tap instead. A key other than the
  installed app's is refused by Android: the page says so.
- **store** (Google Play, RuStore): no `REQUEST_INSTALL_PACKAGES`, which Play
  doesn't allow for this. Who installed the app (`UpdateInstaller.installer()`)
  picks the store: its in-app update library (`updates-store/StoreUpdates.java`:
  Play's `app-update`, RuStore's `appupdate`) says whether it has a newer
  version and downloads it, then restarts the app in it; the notes are
  GitHub's, up to the store's version (the versionCode tells it, see
  `Update::versionFromCode()`). From anywhere else the store build offers the
  release page. The libraries add about 0.5 MB to the APK (1.2 MB of code
  once installed), Kotlin's own the most of it.

To try an update with no release, from one device to another (a phone to a
head unit, on the same Wi-Fi or the phone's hotspot): both have builds signed
with the one key (CI's artifacts are). On the phone, Settings → Developer
tools → **Serve updates** (`UpdateServer.java`): it offers this app's own APK,
or one picked with **Choose APK…**, as a release one patch above its version,
and shows its address. CloudMus Sign-in goes in the same release if it's
installed on the phone or its APK was picked with **Choose APK…**. On the head unit, Developer tools → **Update server**:
that address, then **Check now**. A build between tags checks at start too while
the server is set; clear the field to go back to GitHub. Android refuses an
APK with a lower versionCode than the installed one.

Without a second device, `Android/data/app.cloudmus.mobile/files/update-feed.txt`
holds a feed's URL, on a second line the version to pretend to be, and on a
third line an optional highlights index URL (`CLOUDMUS_HIGHLIGHTS_FEED`, read by
`CoreBridge.useTestUpdateFeed`; the first line wins over the setting). For the store
build, `adb install -i com.android.vending` (or `ru.vk.store`) sets who
installed it; the stores' flows themselves only work on an install from them
(Play's internal testing track or internal app sharing).

## Android Auto

The phone's Android Auto draws the car's screen itself, from templates; the
player gives it the browse tree, the queue, track data and its buttons
(`PlaybackService`), so there's no layout of ours to fit. What it looks like
is set by hints: the grid of playlists, the order and icons of the buttons.

**On the phone.** An APK not from Google Play isn't listed until Android
Auto's developer settings allow it: Android Auto's settings → tap the version
10 times → ⋮ → Developer settings → **Unknown sources**. Its log on the phone
says why a package isn't listed (`adb logcat -s CAR.VALIDATOR`). Android Auto
under the battery's "Restricted" mode is unreliable: set it to unrestricted.

**Desktop Head Unit (DHU)** plays the car on this computer, over adb to the
phone. `sdkmanager "extras;google;auto"` may not find it; then unpack
`desktop-head-unit-linux-x64_r02.1.zip` (from `dl.google.com/android/repository/`,
its checksum in `repository2-3.xml` there) into
`$ANDROID_SDK_ROOT/extras/google/auto`. Use 2.1: 2.0 gets no picture from a
current Android Auto and leaves it stuck. On the phone: Android Auto's ⋮ →
**Start head unit server**. Then:

```bash
adb forward tcp:5277 tcp:5277
cd $ANDROID_SDK_ROOT/extras/google/auto && ./desktop-head-unit -c config/default_720p.ini
```

If its window stays at "Waiting for phone…", Android Auto is stuck on an old
connection: `adb shell am force-stop com.google.android.projection.gearhead`,
start the head unit server again. The DHU's console takes `screenshot <file>`,
`tap <x> <y>`, `keycode back`, `day`/`night`; from a script, run it under
`script -qfc` with its input from a FIFO. Whether the phone is on a car's
screen: `adb shell content query --uri content://androidx.car.app.connection --projection CarConnectionState`
(2: yes).

**Screens to check**, each with the player's own screen, its list and its
card:
- `config/default.ini`, 800×480: the app takes the whole screen.
- `config/default_720p.ini`, 1280×720: the app in 2/3 beside the map; the
  layout button (bottom left) swaps to the map with the player's card in 1/3.
- Wide: `default_wide.ini` with `resolution = 1920x1080` and
  `marginheight = 360` (1920×720): 2/3 and the 1/3 card, as on a wide car
  screen.

**What's done for Android Auto, and why:**
- The session doesn't send its state every 3 s for the position
  (`setPeriodicPositionUpdateEnabled(false)`): Android Auto scrolled its
  queue back to the playing track each time. The position runs on between
  the core's reports, so a state sent for anything else has it right.
- On a car's screen the buttons are dislike, like, shuffle (not for a radio)
  and repeat (off, all, one). "Close" only paused there (Android Auto keeps
  the player bound) and "Open" did nothing (Android blocks a background
  activity start). Android Auto shows every button and paints them one color,
  so on and off differ by shape (`ic_*_on`: a filled square).
- Android Auto stays connected to the player after the car is gone, so its
  connection says nothing about the car's screen; `CarProjection` asks
  Android Auto's `androidx.car.app.connection` provider, again on its
  broadcast, and the buttons follow.
- Android Auto keeps buttons' icons by resource number while connected: right
  after an update that moves the numbers, the buttons may show other icons
  until the car connects again.

## Web remote

The web remote (`docs/web-remote.md`) runs in the `:playback` process, owned by
`App::Core` (`ViewModel::RemoteControl`) and offered to the views over Qt Remote
Objects (`RemoteSettingsPage.qml`, under Settings → Remote and speakers).

- **Addresses**: `ServiceMain.cpp` supplies `RemoteControl::setAddressProvider()`
  from `LocalAddresses.hosts()`, so links use the same interface ranking as
  phone sign-in. While the remote is enabled, `RemoteHost.java` registers a
  `ConnectivityManager.NetworkCallback` that posts `refreshAddresses()` to the
  core thread on network changes; the settings page also refreshes every 5 s
  while open.
- **Process and locks**: `CoreBridge.onRemote()` reports `enabled`, the open
  client count and `resting` to `PlaybackService`. While the remote is awake
  (`RemoteHost.awake()`), `PlaybackService` stays in the foreground even when
  paused (`onUpdateNotification`). While any client page is open too
  (`RemoteHost.inUse()`), `RemoteHost` holds a partial wake lock and a Wi-Fi lock
  (`WIFI_MODE_FULL_LOW_LATENCY` on API 29+, `WIFI_MODE_FULL_HIGH_PERF` on API
  26–28), and swiping the app away while paused (`onTaskRemoved()`) doesn't end
  the service. With no page open it does, and the remote goes with it.
- **Rest**: the remote is awake while it's enabled, until it rests
  (`WebRemote::Api::resting()`: 10 minutes with nothing playing and nothing
  asked for). On external power it stays awake anyway. Resting on battery, the
  locks are released and the service leaves the foreground, so Android may stop
  it, and the remote with it, until the app is opened or played again.
- **Volume**: `RemoteControl::setVolumeControl()` reads and sets Android's
  `AudioManager.STREAM_MUSIC` scaled to 0–100 (returning -1 when
  `isVolumeFixed()`). When Android returns -1, the web remote reads and sets
  the player's own volume through `NowPlaying`, as it does for everyone's
  volume while guests play the sound too. `RemoteHost` listens for
  `android.media.VOLUME_CHANGED_ACTION` for the music stream to post
  `systemVolumeChanged()` back to the core thread.

## Open issue: a click on pause and track change

On Android (phone and head unit alike) a pause, a seek or a track changed by
hand clicks; the switch at a track's natural end (gapless) is clean. Not heard
on the desktop.

**Cause** (`audio/out/`, still present in mpv 0.41): `ao_audiotrack` has no pause of
its own, so a pause, a seek and a `loadfile`/`playlist-next` all reach its
`stop()`, which calls `AudioTrack.pause()` and at once `flush()`. The flush
throws the buffer away before Android has ramped the volume down, and the
wave is cut wherever it is.

**What the current build leaves to work with:**
- The whole LGPL `libavfilter`, including `afade`, `aeval`, `volume` and
  `astats`. The level analyzer (`@cmlevel` in `AudioPlayer.cpp`, behind
  `AudioPulse`) can run on Android. The former `dev.jdtech.mpv:libmpv` AAR
  omitted these filters and rejected the analyzer.
- No `ao-volume`: `ao_audiotrack` never calls `AudioTrack.setVolume`.
- mpv's own volume (`volume`, `volume-gain`) is applied in `ao.c`
  (`process_plane`) at one gain for a whole chunk the output pulls. That's
  75–150 ms for AudioTrack (its whole buffer) and 250 ms by default for OpenSL
  ES (`opensles-frames-per-enqueue` can make it smaller).

**Tried (commit 51d9fa4, kept off):** `AudioPlayer::setEdges()` fades
`volume-gain` from a 4 ms timer (raised cosine), waits for the silence to
reach the speakers, and only then sends the pause/seek/load. Commands sent in
the meantime queue in order, and the sound comes back up after. Settings are in
Settings → Developer tools → Playback (`PlatformSettings`: output, OpenSL
chunk, fade, wait), applied in `App::MobileCore::applyPlaybackExperiments()`.
On a phone it was worse: each step of the gain was heard as a tick of its own,
with either output and with longer fades. Not checked: whether
`opensles-frames-per-enqueue` set at runtime plus `ao-reload` took effect. The
log's `AO: [opensles]` lines and `fading out …` / `silent; running …` would
show it. Even with ~10 ms chunks a stepped gain may still be audible on loud
music.

**Next:** patch libmpv to fix the click. The source build supplies the level
analyzer, but `ViewModel::ImitatedMusic` still makes up the music the views
move with on Android; switching `App::MobileCore` to real levels is a separate
step after device verification:
[`plans/mpv.md`](plans/mpv.md).

## Emulator

Android 9, landscape 1920×1080 at 160 dpi mimics a head unit: use `-gpu host`
(`swiftshader` mis-renders Qt Quick). Handy checks:

```bash
adb shell input keyevent KEYCODE_MEDIA_PLAY        # steering-wheel button, app stopped
adb shell am force-stop app.cloudmus.mobile        # then the line above
adb shell dumpsys media_session | grep -A3 app.cloudmus
```
