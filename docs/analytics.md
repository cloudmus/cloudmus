# Usage statistics and crash reports in the Qt front

The Android app has the same statistics, and its own crash reports: see "Android" at the end.

The Qt front sends usage events to Google Analytics when built with a GA4
measurement ID. This is on by default and can be turned off under
**Settings → Privacy → Send usage statistics to Google Analytics**. Turning
it off stops new requests immediately; turning it back on keeps the same
random installation ID, which is stored in the Qt front's `config.ini`
along with a count of the app's runs (GA4's session number).

Events and their parameters:

| Event | Parameters |
|---|---|
| `app_launch` | `at_login`, `hidden` (started into the tray), `theme`, `glass`, `ui_language` (the one picked in Settings, or `system`) |
| `app_crashed` | `count`: crash reports the previous runs left |
| `playback_started`, `source_opened` | `source` |
| `playback_failed` | `source`, `reason`: `unavailable`, `rejected`, `blocked`, `stream`, `timeout`, `station_empty` |
| `backend_failed` | `source`, `reason`: `crashed` (restarted) or `gave_up` |
| `sign_in` | `source`, `action`: `prompt`, `success`, `error` |
| `download_completed` | `source`, `kind`, `saved_count` |
| `playlist_changed` | `source`, `action`: `add`, `remove` |
| `track_feedback` | `source`, `action`: `like`, `unlike`, `dislike`, `undislike` |
| `control_used` | `trigger`: `global_hotkey`, `window_shortcut`, `tray`, `media_controls`, `taskbar`, `dock` (macOS) — once a run per trigger |
| `update` | `action`: `offered` (with `kind` `auto`/`manual`), `install`, `install_launched`, `failed`, `release_page`, `slides_seen` |
| `highlights` | `action`: `shown`, `seen` |
| `star_prompt` | `action`: `shown`, `star`, `dismiss` |
| `listening_time` | `minutes` of actual playback, sent hourly and at quit |

Every event also carries the app version, and `app_launch` the OS, its
version and the CPU architecture (`os`, `os_version`, `arch`). `source` is a category for
built-in sources (`yandex_music`, `youtube_music`, `local_folder`) and
`other` for the rest. Requests do not contain track or playlist names or
IDs, error messages, account details, or arbitrary backend data. Each
request also carries the preferred system UI language (e.g. `ru-ru`), the primary
screen's size, and a `User-Agent` naming the OS and the app, e.g.
`Mozilla/5.0 (X11; Linux x86_64) CloudMus/0.2.0`, and the same as
user-agent client hints (`uap`, `uapv`, `uaa`, `uab`, `uafvl`), which is
what GA4 reads the OS, OS version and architecture from. The device model
(`uam`) is not sent: a desktop has no portable one. Requests go directly
from the app to Google over HTTPS; Google derives an approximate location
(country, region, city) from the request's network address. Events still
queued when the app quits get up to two seconds to go out. Builds without a
measurement ID send nothing.

## Why the web tag's endpoint

The app sends to `https://www.google-analytics.com/g/collect`, the endpoint
GA4's web tag (gtag.js) uses, in the same format — not to the Measurement
Protocol (`/mp/collect`). The Measurement Protocol is meant for servers: it
doesn't derive a location from the request's address, and without one sent
explicitly every user showed up in the middle of the Atlantic ("(not set)")
even with `user_location` filled in from an IP lookup. `/g/collect` needs no
API secret either. The catch: it isn't a documented API, so Google may
change it; the parameters used are the ones gtag.js sends
(`v`, `tid`, `cid`, `sid`, `sct`, `seg`, `_s`, `_ss`, `_nsi`, `_fv`, `ul`,
`sr`, `dl`, `dt`, `npa`, `uap`, `uapv`, `uaa`, `uab`, `uamb`, `uam`, `uafvl`, `uaw`, and per event `en`, `_et`, `ep.*`, `epn.*`). A
single event goes in the URL; several go in the body, one per line.

## Setting up a build

Create a GA4 property with a Web data stream and set its measurement ID in
`CLOUDMUS_GA4_MEASUREMENT_ID` before configuring CMake or running
`build-appimage.sh`. The release workflow reads a GitHub Actions secret
with that name and fails if it is missing. The ID ends up in the public
AppImage, so anyone can send events to the property — as with any website's
tag. In GA4 Custom definitions, register event-scoped dimensions for
`source`, `kind`, `action`, `reason`, `trigger`, `theme`, `glass`,
`ui_language`, `at_login`, `hidden`, `app_version`, `os`, `os_version` and
`arch`, plus custom metrics
for `saved_count`, `count` and `minutes`, to report on those event
parameters.

## Setting up the GA4 property by hand

Nothing below can be done from the repository. Do it once per property;
data arrives only from the moment a definition exists, and a new
dimension takes up to about 24 hours to appear in reports.

1. **Create the property and a stream.** In
   [analytics.google.com](https://analytics.google.com) → Admin → Create →
   Property. Then Admin → Data collection and modification → Data streams
   → Add stream → **Web** (the app speaks the web tag's protocol, so an
   iOS/Android stream does not fit). Any URL works, e.g.
   `https://github.com/cloudmus/cloudmus`. Copy the **Measurement ID**
   (`G-XXXXXXXXXX`) into the `CLOUDMUS_GA4_MEASUREMENT_ID` GitHub Actions
   secret (see "Setting up a build").
2. **Leave Enhanced measurement as it is.** It only matters for web pages;
   the app sends its own events.
3. **Register custom dimensions.** Admin → Data display → Custom
   definitions → **Custom dimensions** → Create custom dimension. For
   each row of the first table: Scope **Event**, Dimension name as shown,
   Event parameter exactly as in the second column (case-sensitive).

   | Dimension name | Event parameter |
   |---|---|
   | Source | `source` |
   | Kind | `kind` |
   | Action | `action` |
   | Reason | `reason` |
   | Trigger | `trigger` |
   | Theme | `theme` |
   | Glass | `glass` |
   | UI language | `ui_language` |
   | At login | `at_login` |
   | Hidden | `hidden` |
   | App version | `app_version` |
   | OS | `os` |
   | OS version | `os_version` |
   | CPU architecture | `arch` |

   Without this, these parameters are collected but never show up in
   reports or Explorations. The free tier allows 50 event-scoped
   dimensions, so the 14 above fit.
4. **Register custom metrics.** Same page → **Custom metrics** → Create
   custom metric. Scope **Event**, Unit of measurement **Standard**
   (for `minutes` choose **Minutes**):

   | Metric name | Event parameter |
   |---|---|
   | Saved count | `saved_count` |
   | Crash count | `count` |
   | Listening minutes | `minutes` |
5. **Mark key events (optional).** Admin → Data display → Events → turn
   on "Mark as key event" for `playback_started`, `download_completed`
   and `star_prompt` if you want conversions for them. A key event is a
   whole event name, so `star_prompt` counts shown, starred and
   dismissed together; to count only stars, use the `action` dimension in
   an Exploration instead.
6. **Keep the data retention at 14 months.** Admin → Data collection and
   modification → Data retention → Event data retention → 14 months
   (the default is 2), or Explorations will not reach past two months.
7. **Don't turn on Google signals or ad personalization.** The app sends
   `npa=1`, and the Settings checkbox promises plain usage statistics.
8. **Find the data.**
   - OS, OS version, architecture, language, country: Reports → Tech →
     Tech details, and Reports → Demographics. These come from the client
     hints and need no registration. Change the primary dimension in the
     table to "Operating system", "Operating system version" or
     "Platform / device category". The device model stays "(not set)": the
     app does not send it.
   - App version, OS (`os` and friends), actions: Explore → Blank →
     Dimensions: add the registered ones; Metrics: Event count, Active
     users; put e.g. "App version" in Rows and "Event count" in Values,
     filter "Event name" exactly matching `app_launch`.
   - GitHub star prompt: an Exploration with "Event name" = `star_prompt`,
     rows "Action" (`shown`, `star`, `dismiss`), values "Event count".
     The ratio `star` / `shown` is the conversion.
   - Downloads: the same with `download_completed`, rows "Kind" and
     "Source", values "Event count" and "Saved count".
9. **Check it works.** Admin → DebugView, with the app started under
   `CLOUDMUS_QT_DEBUG=1` (see "Checking it"). Realtime (Reports →
   Realtime) shows events within a minute, but DebugView shows their
   parameters. A parameter you see in DebugView but not in reports means
   its custom dimension is missing or still propagating.

## Checking it

Start the Qt front with `CLOUDMUS_QT_DEBUG=1` (or `--debug`). The `debug.log`
file in the [desktop log directory](../README.md#file-locations) records
analytics initialization with the `User-Agent`, each request's parameters and events, and the HTTP
status or network error; the installation ID is redacted. In this mode
events are also marked for GA4's DebugView (**Admin → DebugView**), which
shows them live. An HTTP 2xx means Google's endpoint received the request,
not that GA4 accepted every event, so check DebugView or the Realtime
report.

# Crash reports (Sentry)

When the Qt front crashes, a build made with a Sentry DSN also sends the
crash to Sentry. This is on by default and can be turned off under
**Settings → Privacy → Send crash reports to Sentry**; the change applies
from the next start. Builds without a DSN, and runs with the setting off,
send nothing and keep only the local report (see `docs/development.md`).

A report holds the crash's stack (module and function names, offsets), the
app version, the OS and CPU, the loaded libraries, and the last 40 log lines
(a URL's query string is cut from them). It carries no account details or
user ID, and session tracking is off. The crash is stored on disk when it
happens and goes out at the next start, so nothing is sent from a process
that is already failing. Sentry sees the sender's network address; turn on
**Prevent Storing of IP Addresses** in the project's Security & Privacy
settings to drop it.

Turning the setting off also deletes events stored but not yet sent
(`crashes/sentry/` next to the local reports).

## Setting up a build

Set `CLOUDMUS_SENTRY_DSN` (the project's client key, from **Settings →
Client Keys**) before configuring CMake or running `build-appimage.sh` /
`build-windows.sh`; without it sentry-native is neither fetched nor linked.
The DSN ends up in the public binary, as the GA4 ID does. The release
workflow reads the secret of that name and fails if it is missing.

The release builds carry `-g1` debug info, and each build leaves its
unstripped executable in `dist/symbols/` (macOS: a dSYM, plus the bundled Qt's
binaries for their function names). The workflow uploads it with
`sentry-cli debug-files upload --include-sources`, so stacks in Sentry get
function names and lines, and each frame shows the source around its line
(our own code and sentry-native's). The sources are found by the paths in the
debug info, `/workspace/...` — the checkout's place in the build container;
the Windows build rewrites its `Z:/workspace` to that
(`-ffile-prefix-map` in `packaging/windows/build-in-docker.sh`), and the
upload step symlinks `/workspace` to the runner's checkout. That needs the
GitHub secrets `SENTRY_AUTH_TOKEN` (an organization token with the
`project:releases` scope) and `SENTRY_ORG` (the organization slug); the
project is `cloudmus-qt`. Symbols are matched by build id, so
upload them for every release build.

## Checking it

Crash a build that has a DSN — `kill -SEGV <pid>` of a running
`cloudmus-qt` — then start it again and look for the event in the project's
Issues. The release is `cloudmus-qt@<version>`; the environment is
`production` for a tagged release and `development` for any other build.

# Android

## Usage statistics

The mobile front uses the same client (`App::Analytics`) in the core, which
runs in the `:playback` process, with the same events, the same switch
(**Settings → Privacy → Send usage statistics to Google Analytics**), and the
same GA4 property. What differs is the device: the core would report plain
Linux, so `ServiceMain.cpp` asks `CoreBridge.deviceInfo()` and hands the
answer to `Analytics::setDevice()`. Requests then carry `uap=Android`, the
Android version, the device model (`uam`, e.g. `Google Pixel 7`, with `uamb=1`
for a mobile device), the screen's size in dp, and a User-Agent like
`Mozilla/5.0 (Linux; Android 14; Pixel 7) CloudMus/0.7.0`; `app_launch` carries
`os=Android`. The model is the one extra piece of data compared to the
desktop. `app_launch` is sent each time the core's process starts,
`app_crashed` when the previous run left a crash Sentry saw, and
`listening_time` hourly and when the core stops.

The measurement ID is `CLOUDMUS_GA4_MEASUREMENT_ID` at configure time, as on
the desktop (the release workflow passes the same secret to the `android`
job). A build without it sends nothing; the Linux debug build of the mobile
front never does.

**Checking it.** Settings → Developer tools → *Crash reports and statistics*
→ **Send a test event** sends one `debug_test` event, marked for DebugView
(**Admin → DebugView**), and shows how it went: `sent, HTTP 204`, `off in
Settings`, `no measurement ID in this build`, or the network error. The core's
log (`cloudmus.app.analytics`, on the Log page) has every request.

## Crash reports

A build made with `CLOUDMUS_ANDROID_SENTRY_DSN` reports crashes to the Sentry
project **cloudmus-android** (apart from the desktop's `cloudmus-qt`), using
the Sentry Android SDK, in both processes (`Crashes.java`, started from
`CmApp.onCreate()`): Java exceptions, native crashes (`sentry-android-ndk`)
and ANRs. The DSN goes into the manifest (`io.sentry.dsn`); the SDK's own
start-up is off (`io.sentry.auto-init`), since it would start in the main
process only. Without a DSN nothing is sent.

On by default; **Settings → Privacy → Send crash reports to Sentry** turns it
off from the next start, and deletes the events stored and not yet sent. A
report holds the stack, the app version, the Android version, the device model
and ABI, and the last 40 log lines at Info and above (a URL's query string is
cut). The release is `cloudmus-android@<version>`; the environment is
`production` for a tagged release and `development` otherwise; the tag
`process` is `ui` or `playback`. No user ID, no sessions, no screenshots.

**Errors in QML.** The UI process also reports a QML error that is a bug
(a `TypeError`, `ReferenceError`, a binding loop, a wrong assignment — in our
own files: `isReportableQmlError()`), as a non-fatal event with the tag
`qml`, once per error per run and at most 20 a run. Failures the app lives
with — a picture that doesn't load, no network, a timeout — are only logged.

**Symbols.** The release build keeps `-g1` and copies the unstripped libraries
to `dist/symbols-android/<abi>/`; the `android` job uploads them with
`sentry-cli debug-files upload --include-sources` to `cloudmus-android`
(`.github/actions/upload-symbols`, with `project`, `path` and `check-file`),
matched by build ID, using the same `SENTRY_AUTH_TOKEN` and `SENTRY_ORG`
secrets. Java frames need no upload. Setting up: create the project
`cloudmus-android` in Sentry and add its DSN as the GitHub secret
`CLOUDMUS_ANDROID_SENTRY_DSN`; the workflow fails without it.

**Checking it.** Settings → Developer tools → *Crash reports and statistics*:
**Crash in Java (UI)**, **(playback)**, **Crash in C++ (UI)**, **(playback)**
close the app on purpose; the report goes out at the next start. **Error in
QML** raises a real JavaScript error and the app goes on. Look for the
events in the project's Issues, with the `process` tag.
