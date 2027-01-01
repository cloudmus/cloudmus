# 1.0.0 (2027-01-01)

- **Web remote**: control the player from the browser of any phone or computer on your network, with nothing to install. Turn it on in the settings and show the QR code: guests play, skip, search and change the queue. Your playlists and likes aren't shown, and a guest can be disconnected or blocked
- **Surround sound from your phones**: devices with the remote open play the sound too, in step with the player and from track to track without a gap. Give each a place in the room, as in a 5.1 system: front, center, rear, subwoofer or a stereo side. A microphone evens out their delays and volumes, and can keep them in step while the music plays
- Edit the queue: move a track by dragging it or with Alt+Up/Alt+Down, remove it with a swipe, from its menu or with Delete; the playlist itself stays as it was. After a restart the queue can be edited at once
- What's New: animated slides about a release after an update, in the update offer and on the About page
- Android: music from a USB drive plugged into a car head unit or a phone, and from memory cards: each comes up as a playlist with its folders. And a file picker of the app's own, for head units that have none
- Holiday mood: from December 20 to January 31 snow falls on the cover, in time with the music, and comes down at a click; can be turned off in the settings
- Album pages show the description and links, such as Wikipedia. Protocol 2.7: an album's `links`
- Desktop: a middle click on a cover or an artist's photo shows it large
- Protocol 2.6: removable volumes in the host's media library, `fileExtensions` of a `path` setting
- A track found in the search plays next in the queue instead of replacing it, and with shuffle on the lists show the order tracks will play in
- A radio started from a track keeps that track, which plays on without a break
- The full-screen cover changes with the track
- A disliked track is removed from the cache
- Services you aren't signed in to, or have switched off, are no longer checked or shown as unreachable
- About: updates, What's New and the introduction are in one place
- YouTube Music: tracks play through the "confirm you're not a bot" check, and streams with the account no longer fail or take up to 40 seconds
- macOS: fix a crash when headphones or another audio device are connected or disconnected
- Android: fix a crash on coming back to the app, hanging on the start screen after it was swiped away, and errors on open pages when the system had unloaded the player
- Android: fix Device music taking too long to open, or not opening, with many folders, and remove the empty folders deleted tracks leave behind
- Android: a swipe no longer turns switches in the settings or reaches the list under a dialog or a message
- Linux: fix stutter with EasyEffects when the system's volume widget opens or closes
- Search opened from a list's filter no longer shows the previous results, and the filter is cleared
- The bitrate is shown for tracks whose service doesn't tell it

# 0.8.0 (2026-12-13)

- Android: the first release of CloudMus for phones and car head units, as an APK (arm64, Android 8 and later) attached to releases. It has the desktop's sources, radio, search, downloads and offline playback, takes local music from the device, works with Android Auto and system equalizers, and updates itself. On a device whose built-in browser is too old to sign in, sign in with a phone or with the separate CloudMus Sign-in app (`-signin.apk`)
- Search: a page that looks for artists, albums and tracks in all the sources at once; YouTube Music's videos are found too and marked. Protocol 2.5: `catalog.search`
- Artist and album pages with photos, descriptions, links, popular tracks and similar artists; artists and albums can be saved at the service and are listed in the sidebar. Protocol 2.3–2.4: `catalog.getArtist`, `catalog.listSaved`/`setSaved`
- Offline: playlists open from their saved tracks and play what's downloaded, a radio goes on with downloaded tracks, and likes, playlist edits and plays are sent once the service is back; an indicator shows which service can't be reached. Protocol 1.19: `connection.check`, `feedback.played`
- YouTube Music: sign in on Google's own page in a browser window instead of pasting request headers (Linux needs WebKitGTK). Protocol 2.0: sign-in methods instead of `auth.flow` (breaking for backends and fronts)
- Local Folder: a Wave of all your music that learns from skips, folders inside folders with their sizes, deleting tracks and folders from the disk, and a track's path in its details. Protocol 1.21–1.25
- Filter the active playlist by title, artist or album (Ctrl+F), and take the same words to Search
- Battery saver: slows long-running animations, always or along with the system's power saving mode
- Introduction at the first launch, also in the menu
- Tray: middle-click pauses, the wheel changes the volume
- Hotkeys: show the current track in a notification (Ctrl+Alt+Shift+I)
- Radio: a button in place of shuffle for a new set of tracks
- Settings: limits and clearing for the track and cover caches, and "Keep free on the disk" (1 GB by default): caches give way to it, so CloudMus never fills the disk
- YouTube Music: a setting to get streams with the signed-in account, for when YouTube asks guests to prove they're human; off by default, as the account may get restricted
- Portuguese translation
- Settings are grouped anew; on macOS and GNOME they apply as they are made, without Ok and Apply
- Source pages show how to sign in, with a QR code for Yandex Music, and what the source can do
- macOS: the app menu is in the menu bar, Cmd+Q has to be held to quit, and files are kept in ~/Library/Application Support, Caches and Logs (moved on the first start)
- Local Folder is rewritten in Rust and no longer needs Python
- After a restart the last track is back with its cover and position, and Play goes on with it at once
- The list glides to the playing track and keeps its place when a radio's queue changes; the playing track is marked on its cover
- Error messages are short, with the technical details behind a chevron
- "Track start timeout" for each source, 20 s by default instead of 10
- Smaller downloads: the AppImage is about 80 MB instead of 195, the Windows installer 44 MB instead of 76. The AppImage also starts faster and no longer needs libfuse2
- About: contributors, technologies, and a logo that sounds when clicked
- YouTube Music: fewer bot checks, more ways to get a stream, and playback stops with an explanation when YouTube refuses the connection instead of skipping through the whole queue
- YouTube Music: fix playlists and Liked cut off at 200 tracks
- YouTube Music: fix playable tracks being marked unavailable until a restart
- Yandex Music: fix an error when a sign-in code runs out; sign-in goes on with the same code after a restart
- Fix a track picked right after launch failing with "Source is unavailable"
- Fix covers of the playlist restored at startup not loading through the source's proxy
- Fix the update check failing when GitHub limits requests from a shared address

# 0.7.0 (2026-10-31)

- macOS: CloudMus.app for Intel and Apple Silicon, as DMGs attached to releases: glass behind the window and popups, Now Playing and media keys, global hotkeys, a Dock menu with the playing track, track change notifications, launch at login, self-update from the release DMG and crash reports to Sentry. The app stays in the Dock while in the tray, and a Dock click brings the window back; a setting picks what a click on the menu bar icon does. The DMGs are signed ad hoc: the first start of a downloaded copy needs System Settings → Privacy & Security → Open Anyway
- Nix: CloudMus packaged as a flake (x86_64 and aarch64 Linux)
- Only one copy of the app runs per user: starting it again brings the running one to the front, out of the tray too
- Radio: each source's settings page gets "or days" next to "Tracks before a repeat", so favourites don't come back daily for those who listen a lot
- Radio: versions of a song (sped up, slowed, remaster, music video) count as one and no longer repeat it on their own schedule; a remix, live recording or cover is still its own song. Protocol 1.18: `recentTracks` in `catalog.startRadio`
- Toasts: copy the message from a right-click menu
- About links the GitHub project and the Telegram chat
- Settings and the source page show the service's full-color logo; the current Yandex Music logo in the sidebar
- History keeps the last 500 plays of each source instead of 500 for all, so one source no longer pushes another's radio history out
- Usage statistics report the OS, its version and the CPU architecture
- Fix the AppImage not starting at login on Wayland when the autostart ran before the compositor was up
- Fix the AppImage failing to start on Manjaro-based systems ("version `LIBSYSTEMD_251' not found")
- Fix a black frame around menus and popups on X11 without a compositor
- Fix playback retrying a track in a tight loop when the audio output can't be opened; it now pauses on the track
- Windows: fix "Unknown app" in the media flyout
- Fix a crash on quit with a backend still running

# 0.6.4 (2026-10-19)

- Tracks download over several connections at once (YouTube Music: 4), which is several times faster where the service slows each connection down; each source's settings page gets "Download connections" (Auto, up to 6). Protocol 1.17: `StreamDescriptor.maxConnections`
- Updates download over five connections, about three times faster from GitHub
- Backends handle requests concurrently: a slow one (YouTube Music loading playlists) no longer holds up the plays started meanwhile; the app keeps radio feedback, likes and playlist edits in the order they were made
- Fix a crash when a track started while the source was busy answered too late
- Fix a crash when switching the theme in Settings

# 0.6.3 (2026-10-18)

- Theme and tray follow the desktop's light/dark preference from the XDG portal (e.g. qt6ct on Hyprland); Settings → General gets "Tray icon for: Automatic / Light panel / Dark panel"
- Covers are fetched ahead along with the preloaded tracks, so Windows track notifications get their picture
- Installation instructions for Gentoo
- Quit cleanly on kill, Ctrl+C or session end, and take the backends along instead of leaving them running
- Windows: notifications are headed "CloudMus" with the app's icon instead of "CloudMus.CloudMus"
- Fix the AppImage crashing while loading a cover on some KDE systems (ROSA)
- Fix the track card, proxy editor and downloads panel labels showing in English whatever the language; shorter track card labels
- Fix Qt's stock dialogs staying in English on NixOS

# 0.6.2 (2026-10-14)

- Fix dragging the splitters stuttering when the disk is busy
- Autostart: fix launching an old AppImage at login when a newer one is in use

# 0.6.1 (2026-10-12)

- YouTube: higher-resolution album art
- YouTube: the sign-in instruction now says to sign in from a private browser window, so the session isn't dropped later
- YouTube: fix tracks failing to play because of a bad session
- Track card: fix the codec and bitrate display for all local and cached tracks
- Hotkeys: fix showing the window by a hotkey when it is minimized on Wayland
- Notifications: fix Plasma freezing when the player starts at login
- Playback: fix a cached track being deleted in some cases

# 0.6.0 (2026-10-11)

- Offline mode: the player can work without an internet connection
- Downloads: tracks are downloaded whole into a cache and saved to the library from it, with their tags; the seek bar shows how much is downloaded
- Preloading: settings for downloading tracks ahead and a view of what is already downloaded
- YouTube: choose the stream quality in Settings; recovers from 403 on streams
- Playback skips tracks that won't play
- A track's codec and bitrate are shown in its card
- Radio keeps the queue filling to its end, caps it at 100 tracks, and doesn't bring back lately played tracks
- Hotkeys: rewind and fast forward added; next/previous moved to N and B; the row's reset is a square icon button
- Radio replaces the queue only on Next and dislike
- Resume: a radio started from a track comes back, and the saved song plays without waiting for its source
- Local folder lists WebM and the other audio formats it used to skip
- MPRIS: the cover is published as a local file; a cover is fetched once for all its sizes
- Theme: disabled controls look disabled
- About: shows the website link and the slogan
- The hero shows the cover placeholder while the cover is slow to load

# 0.5.1 (2026-10-06)

- Fix the AppImage crashing at random moments, often on a track change
- Fix every source timing out after an idle pause when the Windows build runs under Wine

# 0.5.0 (2026-10-06)

- Configurable keyboard shortcuts, working on all platforms
- Multilingual support: Russian, French, Spanish, German, Italian and Belarusian
- Quiet mode: a button next to the volume slider and a hotkey glide the volume down to a second, remembered level without pausing
- Resume playback at startup if it was playing at exit (off by default; meant for launching at login)
- About: a new description, and clouds flying out of the logo that pulse to the music
- Animations run at the display's refresh rate instead of 60 FPS, and sidebar rows slide open and closed
- Fixes and polish: tray menu, Windows 11 glass, sidebar keys, settings, updates, window size, track history, Yandex Music playlists, notifications, sign-in, proxy

# 0.4.0 (2026-10-04)

- Keyboard navigation: a rounded focus ring that follows each control's shape appears only while moving with the keyboard, Tab goes in reading order, and Enter/Space open or play playlists and tracks
- YouTube Music: the sign-in box also accepts a cURL command copied from Chrome, and the login is checked right away instead of silently leaving the library empty
- Sources: when a source's playlists fail to load, the sidebar shows a warning with the reason
- Protocol 1.10: optional `network` capability; sources without a network (the local folder) have no Connection setting
- Theme: hover, pressed and selected highlights let the glass blur through, disabled toolbar buttons look faded, dislike is a crossed-out heart, and the sign-in paste box uses the themed scrollbar
- Tray: a white icon on GNOME's always-dark top bar, whatever the app theme
- Dialogs: short notices keep their natural size instead of being resizable
- Fix buttons looking disabled after switching between light and dark themes
- Fix the settings dialog clipping sections when squeezed narrow, and a sidebar click stopping short of a section that was still loading
- Fix a crash on Wayland when a menu was reopened quickly
- Fix the main menu opening as an empty strip on a multi-monitor setup
- Fix local tracks not playing when their source had a direct or proxy connection set (e.g. on Windows)

# 0.3.0 (2026-10-03)

- Windows: a native installer (with a visible-but-question-free update mode) and the same player as on Linux — glass behind the window, menus and popups on Windows 10 and 11, a tray icon that follows the system theme, a title bar in the app's color scheme, system media keys, the lock screen and the volume flyout's media card, Previous/Play-Pause/Next buttons on the taskbar thumbnail, silent notifications, and crisp text that follows the system's ClearType setting
- Updates: CloudMus checks GitHub releases at startup and from the menu's "Check for Updates…", lists what's new since your version with release dates, and installs the update itself — download with progress and time left (the player stays usable), then a restart into the new version; a declined version isn't offered again, the next one is
- Notifications: a setting to turn the track-change ones off
- The About dialog links to the project on GitHub and describes the player for listeners
- Multi-line text fields look like line edits, with the border lit on focus
- Packaging: the installer and the AppImage are named with their version
- Yandex Music and YouTube Music reuse one connection for all their requests
- Glass: no dark band inside the edges of menus and popups, and tooltips and the hover card fade out together with their blur
- Fix a disliked track playing on for a while: the skip happens first
- Fix playback errors when seeking or switching tracks mid-stream
- Fix a gap under the shadow of popups, and menus that jumped from their anchor when they flipped

# 0.2.0 (2026-09-28)

- Theme setting: follow the system, or force light or dark
- The next track is preloaded while the current one plays, so moving on starts without waiting on the network; the seek slider shows how much of the track is already buffered
- The last playlist and track are restored on startup, along with the sidebar's collapsed rows and open page; the playlist scrolls to the playing track
- MPRIS: seeking, volume, shuffle and repeat
- Anonymous usage analytics, which can be turned off in Settings
- Glass background: a blur of what's behind the window for the sidebar, lists, toolbar, menus and tooltips on KDE Plasma and any Wayland compositor with the standard blur protocol (also in the AppImage), and a see-through mode for GNOME with an extension such as Blur my Shell; switchable in Settings, in both light and dark themes
- Downloads manager: downloads are off until turned on in Settings; whole playlists can be downloaded, with a progress ring on the toolbar and a panel to follow and cancel each download, and optional subfolders by source, artist, or artist and album
- Shuffle and repeat (off, whole list, current track) in the toolbar, remembered across restarts
- Sidebar favorites: a source's stations and mixes live on its page, where a star pins any of them to the sidebar
- Yandex Music: personal playlists (Playlist of the Day, Déjà Vu, Premiere, Secret Stash), recommended stations, playlist covers, and stream and download quality settings
- YouTube Music: all personal mixes (My Supermix, My Mix 1–7, Discover, Replay…) with covers, playing like My Wave; listened tracks are added to the account's YouTube history
- Proxies: named HTTP and SOCKS5 proxies in Settings and a connection choice per source (system, direct or a proxy); a source's streams and covers go through it too
- Settings rebuilt: a sidebar of groups, a page per source to switch it on and off, sign in and out, and edit the source's own settings (e.g. Local Folder's music folder); launch at login, optionally hidden in the tray
- Protocol 1.4–1.8: source settings (1.4), sign-in instructions worded by the source (1.5), several stations per source and `Playlist.featured` (1.6), download progress and cancelling (1.7), `playback.resolveStream` for preloading (1.8)
- Toasts are colored for errors and successes
- A radio station opened from the sidebar gets the full hero panel with a big Play
- Panels can no longer be dragged shut or squeezed below their content; horizontal scrolling uses the overlay scrollbar; the hero cover shrinks in a short window
- Tooltips and the track card fade in on Wayland too and let clicks through; the track card shows only after the cursor rests on a row
- On X11 the window comes back from the tray where it was hidden from
- Fix a track whose stream is refused (e.g. YouTube's 403) leaving the player stuck: it's retried, then left paused for Play to load anew
- Fix the Settings page jumping to the top on signing in or out
- Fix the seek slider shifting as the time labels tick
- Fix a list with repeat off replaying its last track at the end

# 0.1.1 (2026-09-24)

- Local folder plays your system music folder (`xdg-user-dir MUSIC`, e.g. `~/Музыка`) instead of always `~/Music`; downloads go there too unless another folder is chosen in Settings
- Fix the About dialog opening narrow and very tall on a screen with a different scale
- Fix Yandex Music My Wave stopping at the end of a batch when tracks are played through without skipping

# 0.1.0 (2026-09-24)

- AppImage for Linux with the Qt app and all backends bundled; built on every release and attached to its GitHub release
- Tray icon with playback controls, like/dislike and the playlists checklist for the playing track; Show/Hide brings back a minimized window
- Add the track to your playlists or remove it from them via the toolbar, track menu or tray (Yandex Music, YouTube Music)
- In-app toasts with a countdown bar and a close button
- Desktop notifications for every track, with its cover; clicking one brings up the player
- About dialog with the exact app version
- Yandex Music My Wave: start a wave from any track, following its style; the queue stays after the wave ends, and tracks no longer repeat endlessly
- Like and dislike tracks (and undo either) from the toolbar
- Queue view and a browse sheet for opening playlists alongside the one playing
- Sidebar with service and history icons, a context menu, loading indicators, and double-click to play a playlist
- Download tracks from Yandex Music and YouTube Music via the track menu or the downloads button
- Playback history in a History playlist, with the time each track was played
- YouTube Music support: library, liked tracks, playlists, radio from a track (sign in by pasting browser request headers)
- Qt desktop app: light and dark themes, overlay scrollbars, smooth scrolling and animated transitions, generated covers for playlists without one, an "open track page" button, per-service sign-in panel, MPRIS, global hotkeys; plays audio via libmpv
- Terminal (TUI) player
- Local music folder support, subfolders shown as playlists, with embedded cover art
- Yandex Music support: library, playlists, My Wave, likes
- Every music service runs as a separate backend process talking to the UI over a documented JSON-RPC protocol (version 1.3, `docs/protocol.md`), with a conformance suite for new backends
- `CLOUDMUS_QT_DEBUG` / `CLOUDMUS_TUI_DEBUG` debug logs, including every RPC call
