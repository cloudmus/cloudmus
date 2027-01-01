<p align="center">
  <img src="art/small_logo.svg" alt="CloudMus logo" width="120">
</p>

<h1 align="center">CloudMus</h1>

<p align="center">
  Enjoy listening to your clouds
</p>

<p align="center">
  <a href="https://cloudmus.app">cloudmus.app</a>
</p>

<p align="center">
  <a href="https://github.com/cloudmus/cloudmus/actions/workflows/develop.yml"><img src="https://github.com/cloudmus/cloudmus/actions/workflows/develop.yml/badge.svg?branch=develop" alt="Build status"></a>
  <a href="https://github.com/cloudmus/cloudmus/actions/workflows/tests.yml"><img src="https://github.com/cloudmus/cloudmus/actions/workflows/tests.yml/badge.svg?branch=develop" alt="Tests status"></a>
  <a href="https://github.com/cloudmus/cloudmus/releases/latest"><img src="https://img.shields.io/github/v/release/cloudmus/cloudmus" alt="Latest release"></a>
  <a href="https://github.com/cloudmus/cloudmus/releases"><img src="https://img.shields.io/github/downloads/cloudmus/cloudmus/total" alt="Downloads"></a>
  <a href="#download-and-install"><img src="https://img.shields.io/badge/platform-Windows%20%7C%20macOS%20%7C%20Linux%20%7C%20Android-blue" alt="Platforms: Windows, macOS, Linux, Android"></a>
  <a href="LICENSE"><img src="https://img.shields.io/github/license/cloudmus/cloudmus" alt="License: MIT"></a>
</p>

<p align="center">
  <img src="art/cloudmus.png" alt="CloudMus desktop app playing a track from YouTube Music">
</p>

---

CloudMus — *cloud music* — brings Yandex Music, YouTube Music and your
local music folder into one native app for Windows, macOS, Linux and Android: big
cover art, smooth animations, light and dark themes, and on the desktop a glass
window that blurs what's behind it. No browser tabs, no Electron wrappers: one
fast player with the same controls for every service.

Two streaming services are supported today, and more are on the way:
Spotify, Apple Music, SoundCloud, TuneIn, VK Music, Zvuk (Sber) and others.

## Why CloudMus

- **Every service in one place** — switch between Yandex Music, YouTube
  Music and your own files in the same sidebar, with one search, one queue, one
  history and one set of controls. More services can be added as plug-ins.
- **Search and discover** — look for artists, albums and tracks in all the
  services at once; artist pages with albums, popular tracks and similar
  artists; save artists and albums at the service itself.
- **Looks great** — a frosted-glass background (acrylic on Windows 11,
  blur on Windows 10, vibrancy on macOS, real blur on KDE Plasma and Wayland compositors,
  see-through on GNOME with Blur my Shell), light, dark or system theme, hero panels with large covers, overlay scrollbars
  and animated transitions.
- **Endless personal radio** — Yandex My Wave and personal playlists
  (Playlist of the Day, Déjà Vu, Premiere…), YouTube Music mixes
  (My Supermix, My Mix 1–7, Discover, Replay), radio from any track; pin
  your favorite stations to the sidebar.
- **No waiting between tracks** — the next track is preloaded while the
  current one plays, and the seek bar shows what's already buffered.
- **Plays on without a network** — playlists open offline and play what's
  downloaded, a radio goes on with downloaded tracks, and likes and playlist
  edits reach the service once it's back.
- **Downloads** — save single tracks or whole playlists, follow and cancel
  them in the downloads panel, sort them into folders by source, artist or
  album.
- **Your library, editable** — like and dislike, add the playing track to
  your playlists or remove it, from the toolbar, the track menu or the tray.
- **Part of your desktop** — on Windows, macOS and Linux alike: tray (menu
  bar) icon with playback controls, media keys, track notifications,
  launch at login. On Windows the player shows up in the volume flyout and
  quick settings; on macOS in Now Playing and the Dock menu; on Linux it
  speaks MPRIS (seek, volume, shuffle, repeat). Keyboard
  shortcuts for play/pause, track and volume, like, dislike and download
  are set in Settings and work with the window out of focus too: on KDE
  Plasma, GNOME 48+ and other desktops with the global shortcuts portal,
  X11, Windows and macOS.
- **On your phone and in the car** — the Android app runs on phones and car
  head units, plays in the background and works with Android Auto.
- **A remote for guests, and speakers** — turn on Settings → Remote and
  speakers and anyone on the same network scans a QR code to open the queue in a
  phone's browser: play, skip, search and add tracks, reorder or remove them,
  change the volume. If you allow it, their devices also play the sound together
  with yours, each as a speaker in the room. Your playlists and likes stay out
  of it.
- **Proxies per service** — HTTP and SOCKS5 proxies, chosen per source;
  streams and covers go through them too.
- **Picks up where you left off** — the last playlist and track are
  restored on start; everything you play lands in History.
- **Easy on the battery** — the battery saver slows long-running animations,
  always or along with the system's power saving mode.
- **Self-contained downloads** — an AppImage for Linux, an installer for
  Windows, a DMG for macOS and an APK for Android; the app updates itself
  from them.

## Download and install

CloudMus runs on **Windows** (x64), **macOS** (Intel and Apple Silicon),
**Linux** (x86_64) and **Android** (arm64). All downloads are on the
[latest release](https://github.com/cloudmus/cloudmus/releases/latest)
page.

### Windows

**Requirements:** Windows 10 or 11, x64.

1. Download `CloudMus-<version>-x86_64-Setup.exe` from the
   [latest release](https://github.com/cloudmus/cloudmus/releases/latest).
2. Run it. It installs for the current user without administrator
   rights.

**Updating:** CloudMus offers new versions itself. Or close it and run a newer
installer.

**Uninstalling:** remove CloudMus through Windows Settings. Settings and
sign-in data are kept under `%APPDATA%\cloudmus`, and caches under
`%LOCALAPPDATA%\cloudmus` — delete them too to remove everything.

What works on Windows:

- glass background: acrylic blur behind the window, menus and popups on
  Windows 11, blur on Windows 10;
- tray icon with playback controls;
- track notifications;
- launch at login;
- media keys and the media card in the volume flyout and quick settings,
  through System Media Transport Controls (SMTC).

### macOS

**Requirements:** macOS 12 Monterey or newer, on an Apple Silicon (M1 and
later) or Intel Mac.

1. Download the DMG for your Mac from the
   [latest release](https://github.com/cloudmus/cloudmus/releases/latest):
   `CloudMus-<version>-arm64.dmg` for Apple Silicon,
   `CloudMus-<version>-x86_64.dmg` for Intel (Apple menu → About This Mac
   shows which one you have).
2. Open it and drag **CloudMus** to **Applications**.
3. Start CloudMus from Applications. The app is not notarized by Apple, so
   the first start is blocked with a warning: open **System Settings →
   Privacy & Security**, scroll down and click **Open Anyway** next to the
   message about CloudMus, then confirm. This is needed only once (or run
   `xattr -dr com.apple.quarantine /Applications/CloudMus.app` in Terminal).

**Updating:** CloudMus offers new versions itself and installs them on
restart (it needs to be in a folder you can write to, such as
Applications, not run from the DMG). Or download the new DMG and replace
the app.

**Uninstalling:** quit CloudMus and move it from Applications to the Bin.
To remove everything, also delete `~/Library/Application Support/cloudmus/`,
`~/Library/Caches/cloudmus/`, `~/Library/Logs/cloudmus/` and, if launch at login was on,
`~/Library/LaunchAgents/io.github.cloudmus.CloudMus.autostart.plist`.

What works on macOS:

- glass background: the window and popups blend with what's behind them;
- menu bar icon with playback controls (a click opens its menu; Settings →
  Startup and tray can make it show the window instead);
- Now Playing in Control Center and on the lock screen, media keys and
  AirPods controls;
- the Dock menu with the playing track and its controls, the cover on the
  Dock icon (Settings → Startup and tray); the app stays in the Dock while its window
  is closed to the menu bar, and a click on the Dock icon brings it back;
- track notifications;
- launch at login;
- configurable global shortcuts.

### Linux

CloudMus for Linux is published as an [**AppImage**](https://appimage.org/)
— a single file that bundles everything it needs.

**Requirements:** x86_64 Linux with glibc 2.31 or newer (Debian 11,
Ubuntu 20.04, Fedora 32, openSUSE Leap 15.3 or later).

1. Download `CloudMus-<version>-x86_64.AppImage` from the
   [latest release](https://github.com/cloudmus/cloudmus/releases/latest).
2. Make it executable and run it:

   ```bash
   chmod +x CloudMus-*-x86_64.AppImage
   ./CloudMus-*-x86_64.AppImage
   ```

   (or tick *Allow executing file as program* in the file's properties and
   double-click it).

On the first launch CloudMus adds itself to the application menu, so
afterwards it can be started from there. Keep the AppImage where you put
it — the menu entry points at that file; if you move it, launch it once
from the new place.

The AppImage needs no `libfuse2`. If it still refuses to start with a FUSE
error (no FUSE at all, as in some containers), run it with
`--appimage-extract-and-run`.

**Updating:** CloudMus offers new versions itself. Or download the new
release's AppImage and replace the old file.

**Uninstalling:** delete the AppImage,
`~/.local/share/applications/cloudmus-qt.desktop` and the
`cloudmus-qt.png`/`cloudmus-qt.svg` icons under `~/.local/share/icons/hicolor/`.
Settings, sign-in tokens and history live in `~/.config/cloudmus/`, logs and
crash reports in `~/.local/state/cloudmus/`, cached covers in
`~/.cache/cloudmus/` — delete them too to remove everything.

What works on Linux:

- glass background: real blur on KDE Plasma and Wayland compositors with
  the standard blur protocol, see-through on GNOME with an extension such
  as Blur my Shell;
- tray icon with playback controls;
- track notifications with covers;
- launch at login;
- media keys and desktop media widgets through MPRIS (seek, volume,
  shuffle, repeat);
- configurable global shortcuts (KDE Plasma, GNOME 48+, X11).

#### Gentoo

Community-maintained **amd64** ebuilds are available in the
[vitaly-zdanevich overlay](https://github.com/vitaly-zdanevich/gentoo-overlay).
Add and sync the overlay as root:

```bash
emerge --ask app-eselect/eselect-repository dev-vcs/git
eselect repository add vitaly-zdanevich-overlay git https://github.com/vitaly-zdanevich/gentoo-overlay.git
emaint sync -r vitaly-zdanevich-overlay
```

To build CloudMus from source:

```bash
emerge --ask --autounmask=y --autounmask-write media-sound/cloudmus
```

The ebuilds use the `~amd64` testing keyword. If Portage proposes keyword
or USE flag changes, review and apply them with `dispatch-conf`, then run:

```bash
emerge --ask media-sound/cloudmus
```

For the prebuilt version, use `media-sound/cloudmus-bin` instead in both
`emerge` commands. It requires glibc and installs the extracted AppImage,
so FUSE is not needed. Choose either the source or the binary package.

The source package enables the `local`, `yandex-music` and `youtube-music`
USE flags by default; disabling a flag omits that backend and its
dependencies. The `X` and `wayland` flags select desktop integrations.
See Gentoo's [USE flag guide](https://wiki.gentoo.org/wiki/USE_flag) and
[keyword guide](https://wiki.gentoo.org/wiki/Knowledge_Base:Accepting_a_keyword_for_a_single_package)
for configuration details.

Launch CloudMus from the application menu or run `cloudmus-qt`. Manage
package updates and removal through Portage.

#### NixOS and Nix

The repository is also a flake, so Nix builds CloudMus from source — on
`x86_64-linux` and `aarch64-linux`. On NixOS, add it to your configuration:

```nix
{
  inputs.cloudmus.url = "github:cloudmus/cloudmus";

  # where the system packages are set:
  nixpkgs.overlays = [ inputs.cloudmus.overlays.default ];
  environment.systemPackages = [ pkgs.cloudmus ];
}
```

Without a system configuration, `nix profile install github:cloudmus/cloudmus`
installs it into your profile and `nix run github:cloudmus/cloudmus` starts it
once.

Usage statistics and crash reports are on, exactly as in the AppImage; both
switches are in **Settings → Privacy**. To build without them, or with your own
Google Analytics property and Sentry project:

```nix
pkgs.cloudmus.override {
  enableAnalytics = false;
  enableSentry = false;
  # analyticsMeasurementId = "G-XXXXXXXXXX";
  # sentryDsn = "https://<key>@<host>/<project>";
}
```

[Usage statistics](docs/analytics.md) carry no personal data — no track or
playlist names, no sign-in details — they only show which features are used.

A Nix build never calls itself a release: **About** shows the changelog's
version plus the commit it was built from (`0.6.4-gabc1234`), and the crashes it
reports are filed as a development build's rather than mixed into the release's.

Qt, mpv and TagLib come prebuilt from `cache.nixos.org`, so a build compiles
CloudMus itself and takes a few minutes; the `Nix` workflow publishes the result
to a binary cache, which turns an update into a download.

### Android

**Requirements:** Android 8 or newer on a 64-bit ARM (arm64) phone, tablet or
car head unit.

1. Download `CloudMus-<version>-arm64-v8a.apk` from the
   [latest release](https://github.com/cloudmus/cloudmus/releases/latest).
2. Open it and, when Android asks, allow the browser or file manager to
   install apps.

`CloudMus-<version>-arm64-v8a-signin.apk` in the same release isn't the
player. It is CloudMus Sign-in, a helper for head units whose built-in
browser is too old for a service's sign-in page; CloudMus offers to install
it where it's needed.

**Updating:** CloudMus offers new versions itself; Android asks to confirm the
installation.

**Uninstalling:** remove CloudMus, and CloudMus Sign-in if you installed it, as
any other app. Settings and sign-ins go with it; tracks saved to the shared
`Music/CloudMus` folder stay.

What works on Android:

- playback in the background, with controls in the notification, on the lock
  screen and on headphones;
- Android Auto: playlists, the queue and search on the car's screen. For an
  app installed from an APK, turn on **Unknown sources** in Android Auto's
  developer settings first;
- car head units: a landscape layout, the steering wheel's buttons, signing in
  with an Android phone by a QR code;
- music kept on the device, and audio files opened from other apps;
- system equalizers such as Poweramp Equalizer and Wavelet.

## First steps

Sources are switched on and off, signed in and configured in
**Settings**, one page per source.

- **Yandex Music** — sign in from the service's page: the app shows a code
  to enter on Yandex's site.
- **YouTube Music** — press **Sign in** and sign in on Google's own page in the
  window that opens. On Linux this needs WebKitGTK; where it's missing, the app
  names the package to install. Pasting request headers copied from a browser
  works too:
  [step by step](backends/youtube-music/README.md#pasting-request-headers).
- **Local folder** — plays your Music folder (XDG Music on Linux, the Windows
  Music known folder on Windows, `~/Music` on macOS), folders shown as playlists inside one another, and a Wave of all of
  it that learns from what you skip; another folder can be picked in the source's settings.
  On Android it plays what CloudMus saved and, if you allow it, all the music on the device.
- **Downloads** are off until turned on in Settings; they go to the same
  music folder unless you choose another one.

## Supported services

| Service | Sign-in | Playlists & likes | Radio | Downloads |
|---|---|---|---|---|
| [Yandex Music](https://music.yandex.ru) | code on Yandex's site | yes, editable | My Wave, stations | yes |
| [YouTube Music](https://music.youtube.com) | on Google's page | yes, editable | personal mixes, from a track | yes |
| Local folder | — | folders as playlists | Wave | — |

Search looks for artists, albums and tracks in all of them at once; a chip
per service leaves it out. More services are planned — see above.

## Settings and troubleshooting

### File locations

| System | Settings, sign-ins and history | Caches | Desktop logs and crash reports |
|---|---|---|---|
| macOS | `~/Library/Application Support/cloudmus/` | `~/Library/Caches/cloudmus/` | `~/Library/Logs/cloudmus/fronts/qt/` |
| Linux | `~/.config/cloudmus/` | `~/.cache/cloudmus/` | `~/.local/state/cloudmus/fronts/qt/` |
| Windows | `%LOCALAPPDATA%\cloudmus\` (sign-ins: `%APPDATA%\cloudmus\`) | `%LOCALAPPDATA%\cloudmus\` | `%LOCALAPPDATA%\cloudmus\fronts\qt\` |

These are the default directories. On macOS, `XDG_CONFIG_HOME` and
`XDG_CACHE_HOME` override the corresponding defaults. On the first start
after upgrading, the desktop front moves files from the old macOS folders
into the new locations. With the default paths, that includes settings from
`~/Library/Preferences/cloudmus/` and `~/.config/cloudmus/`, caches from
`~/.cache/cloudmus/`, and logs and crash reports from `~/.local/state/cloudmus/`.

To report a bug, run the app with `--debug` (or `CLOUDMUS_QT_DEBUG=1`)
and attach `debug.log` from the desktop log directory above.

CloudMus sends anonymous usage statistics, which can be turned off in
**Settings → Privacy**. See [what is sent](docs/analytics.md).

There is also a terminal version of the player; it's run from source, see
the developer guide.

## For developers

- [Developer guide](docs/development.md) — architecture, building from
  source, tests, adding a new music service
- [Protocol specification](docs/protocol.md) and its
  [changelog](docs/protocol-changelog.md)
- [Changelog](CHANGELOG.md)

## License

MIT — see [LICENSE](LICENSE).
