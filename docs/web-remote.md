# Web remote

A page the app itself serves to browsers on the local network: the queue, the
player, the volume, search, artists and albums. A guest opens it by a QR code
or a copied link. Off by default. Both Qt fronts have it (the TUI doesn't): it
is in `core/`, as `WebRemote::` (`core/src/WebRemote/`) with
`ViewModel::RemoteControl` for the settings page, and the page itself is
`core/resources/web/`. On Android it runs in the playback service's process.

## In the app

- Desktop: Settings → Remote and speakers (`Ui::Settings::RemotePage`), and connected
  guests at the bottom-left of `HeroPanel` (`Ui::RemoteGuestsStrip`).
- Mobile: Settings → Remote and speakers (`RemoteSettingsPage.qml`), and connected
  guests at the bottom-left of the player hero (`RemoteGuestsStrip.qml`); on
  Android the service stays in the foreground while it's on, and holds a Wi-Fi
  lock while a page is open (`docs/android.md`, "Web remote").

Both settings pages show the switch, the QR code and link of the address shown
(`RemoteControl::shownLink`, with a copy button), "Another network", how many
guests are connected, "New code", and any blocked devices with an "Unblock"
action.

## Connected guests

Each browser picks a random client id and a random animal emoji from the
catalog (`WebRemote::animalEmojis()`) and keeps both in `localStorage`; the
guest can change their animal from the page header at any time (`POST /api/guest`).
Multiple tabs from the same browser share one guest entry.

In the app's hero area:
- up to 3 guests are shown in a horizontal row; clicking or tapping a guest
  opens its menu directly (**Disconnect** / **Block**);
- more than 3 guests collapse into a single group icon; tapping it opens an
  overlay with all the guests, which folds back when dismissed;
- whenever a guest performs an action, their animal pops upward to the
  foreground with a bubble (`ValueBubble`) naming the action, for as long as
  "Activity notifications" in the settings says (1 to 10 seconds, 2 by default).

**Disconnect** kicks the guest's open streams (`event: kicked`,
`reason: "disconnected"`), rejects automatic retries with `403 disconnected`,
and lets them rejoin only on an explicit reconnect (`manual=1`). **Block**
kicks the guest (`reason: "blocked"`), persists their `clientId` and normalized
non-loopback IPv4 address in `Config::Settings` (surviving restarts and
"New code"), and rejects future requests with `403 blocked` until unblocked in
Settings → Remote and speakers.

## Guest speakers

The owner can allow guests to play the sound separately from letting them use
the remote. The permission is off by default. A connected browser can then
join as a speaker, choose its place and set a timing correction. CloudMus
remembers the place, correction and volume trim for that browser's client id
until the app quits. Once it's allowed, the player has a speaker button: it
opens the panel where the owner can move a guest to a different place, adjust
their correction from −1000 to +1000 ms or put it back to zero, set their volume
from 0 to 100 and calibrate them all. That's the only place for it; the settings
have the permission alone (and on mobile a row that opens the panel, as a head
unit has no such button). A button on the panel leads to the web remote's
settings, with the code for new guests and the switches. The browser saves the owner's changes for the next join. Each speaker starts at full trim by default.
The normal player volume is the master for all speakers. The Android app shows it in
the player while there are other speakers, or while it is left below 100. The
system's volume, on Android too, is each device's own. Each speaker's output uses the
product of the cubic gains for the master and its own trim, followed by
its place's mix. Master and trim changes preserve membership and timing.
Quiet mode's fade follows the master. The player's own ducking and
pause fade stay local. Leaving, losing the
last event stream for the client, Disconnect, Block, New code and turning off
the remote or the speaker permission end membership.

The first row is the player itself. Its trim and place are saved in the
app, and its place is stereo by default. The trim and mix apply as soon
as a guest joins and are removed when the last one leaves. The player keeps playing through changes,
and the visualizer reads the sound before the mix. The player's own delay
moves the other speakers' timing reference earlier by that amount, plus the
player's own correction. A virtual output or an effects program such as
EasyEffects can hide the latency of the final device from the player. For
example, if a Bluetooth speaker is heard 200 ms late through that output,
set the player's correction to −200 ms so the other speakers play 200 ms later.
The app remembers this correction.

While there is a member, the remote decodes the current track into temporary
stereo PCM. It uses the track on disk or its growing download. The player
leads: the remote samples mpv's audible position and sends an anchor on the
player's monotonic clock. A pause, seek, stall, output change or track change
updates that timeline independently of how much PCM has been decoded. An output
that has just started tells its position wrongly for a moment, Android's by tens
of milliseconds: guests get no anchor until its readings agree, a third of a
second or so, and in the first seconds one that was wrong is replaced at once
(`Playback::SoundTimeline`). The log has the readings after each start. The
browser can ask for decoded frames ahead of the player. The player itself
keeps its timing.

Stereo plays both channels as they are. The front mixes them, and front
left and right each take one channel. The rear takes the difference with the
bass removed. Rear left and right each favor their own channel, subtracting
70% as much of the other. The rears are quieter and 15 ms later. The center
takes a quieter front mix and the subwoofer plays the low frequencies.
Single-channel places send the same mix to both outputs for speakers that
combine them to mono.

The owner can calibrate the guest speakers with a microphone at
the listening position. Choose an input or use the system default. When the
default is Bluetooth, CloudMus prefers an available non-Bluetooth microphone
to avoid switching the speaker into call mode. The notes sound in place of
the loaded track, which needs to have enough left to play the test; with none
loaded, as after a start of the app, they sound in place of silence. Let newly joined speakers settle
before starting. Three quiet notes wake the speakers, then they play in rounds: in each,
every speaker strikes one note in turn, and the notes together make the sound
logo's melody (A F E C D). A strike is a marimba's note with a short sweep
from 1 to 6 kHz at its start; only the sweep is measured, as a pure note tells
the time too roughly. The marimba is a table of its modes and of the mallet's knock
(`CalibrationSignal.cpp`), which leaves the sweep's band alone; mpv gets it as a
formula for `aeval`, the guests as samples. The player's sweeps rise and the
guests' fall, and each round has a spacing of its own: a browser that is late by most of a second, as
with a Bluetooth speaker, isn't taken for its neighbour.

After each round (`CalibrationTuning`):

- a speaker that isn't heard gets louder, by about 10 dB a round, up to 130 on
  the volume's scale. Not heard twice at that, it's left out. One that was heard
  well and isn't now has lost a strike rather than its loudness: it stays as it is,
  by the last level that counted. A strike that came on time but blurred, as when
  something shades the speaker, counts for the loudness only;
- the others go up or down to a common level: their average, but no more than
  the weakest gives at its loudest, and below what overloads the microphone. If
  one is poorly heard over the noise, the level goes up;
- a delay two rounds agree on (within 4 ms) is corrected at once.

The next round then checks it all, and the calibration ends as soon as nothing
needs changing: levels within 1.25 dB of the common one, delays within 4 ms. If
every speaker got there, they all play one chord together, for the ear to hear that
they are in step; it's left out if the track has no room for it. So
a speaker that compresses its sound, as Bluetooth ones do, is matched too. There
are at most eight rounds, and at least four must fit in the track. It takes
about 25 seconds with one guest, up to a minute if it doesn't settle. A round
during which changes were still taking effect isn't counted.

The panel lights the place and the row of whoever is heard at the moment (the
calibration's `sounding`), by the timeline and how late each was last measured.
Its sliders and corrections move to what is being tried after every round, each
volume against the loudest, as it would be kept; called off, they go back.

The microphone records only during the measurement and holds its samples in
memory. Meanwhile its level is shown, and a microphone that gives nothing at
all is pointed out. Each speaker gets a small wave for its sweeps over the noise,
updated after every round: green from 12 dB on, when the measurement can be
relied on. If one can't be measured for the noise, the app says so. CloudMus measures the first arrival of each sweep against the player,
so corrections are specific to the microphone's position. Each guest with a
steady signal gets a correction, while a guest that was too quiet or unsteady
keeps its existing setting. A correction beyond the slider limits is applied
at the limit and flagged.

While calibrating, all speakers play a neutral mix with their trims bypassed,
starting from the master volume or 60 if it is lower. In the end the one that had
to be the loudest gets a full trim and the others in proportion; the master stays
as it was. A speaker at its loudest is marked "max", and if it holds the others
back by 6 dB or more, the app names it: turned up on that device or on its
speaker, everything can play louder. Its own page asks for it too, with a button
that repeats the measurement (`POST /api/speaker/calibrate`). As this turns the
owner's microphone on, only a guest the last measurement found too quiet may do
it. The loudness is taken from the sweep alone, so a steady noise in the room does
no harm. One that isn't heard, or doesn't settle, is named, and the rest are
matched all the same. An interrupted calibration leaves everything as it was, the
corrections included; a page doesn't remember those tried meanwhile. The normal
mix, balance and delay for each place apply when the track resumes from its
original position and pause state. Changing track, seeking, pausing or
changing the speaker setup interrupts the measurement.

In the Android app the phone's own microphone listens, without the system's
gain control. The app asks for the permission when the calibration is first
started, and keeps the screen on: Android gives silence to an app that isn't on
the screen. The phone's own volume stays as it is.

The page's part: the speaker button in its player opens a sheet with the switch,
the place in the room and the correction, which that browser remembers.
`resources/web/sync/` plays the sound: `clock.js` keeps the common clock and maps
it to the audio clock, `pcm.js` resamples, `speaker.js` fetches ahead and schedules.
The page is plain HTTP, so it goes without AudioWorklet, WebCodecs and the wake lock:
`awake.js` keeps the screen on with a tiny silent video instead, and offers play,
pause and stop to the system's media controls. It also plays a looped silent file,
as Android silences a browser in the background (the screen off, another app) that
plays no media file. A browser whose background use the phone's battery settings
restrict is silenced all the same. With the page hidden, `speaker.js`
schedules about 3 s ahead, as the browser slows its timers down.
In sight it schedules 0.75 s ahead: an old phone takes the sound for Bluetooth in
batches of 120 ms and more, and its page can stand still for a quarter of a second. What is left to do and to measure:
[`plans/surround-sound.md`](plans/surround-sound.md).

## The page

A track found by the search, or on an artist's or album's page, plays at a tap:
it goes into the queue after the one that plays, and the queue stays. A track's
menu, also in the player, has its details. The search's chips pick the services
for that browser tab only. Covers open over the whole screen. An album the app
has saved shows at once, the source's own list replacing it when it comes.

## What a guest can and can't do

Whoever has the link controls all of it: the player, the volume, the queue
(jump, add, move, remove). "New code" in the settings makes a new key, which
ends the old links and the pages open by them.

A guest with an active speaker membership can read decoded sound for the
current track and briefly for the previous track. CloudMus gives out temporary
stream handles; it keeps file paths and source URLs for the audio private.

The owner's playlists, their names, saved artist and album collections, likes,
dislikes, history and file paths are private. Guests can load the app's saved
tracks for an album they've already been shown. There is no way to like,
dislike or save anything. When guests skip a track in a radio, the station
hears of the skip.

- Answers are put together from named fields, never from a protocol object's
  `toJson()`.
- Things are named by handles (`WebRemote::Handles`): random strings given out
  for what was shown. A source's id, a file or a URL of the client's choosing
  isn't accepted.

## Access

The link is `http://<address>:<port>/#<key>`. The key (128 bits) is in the
fragment, which a browser doesn't send; the page sends it as
`Authorization: Bearer <key>`, also for the event stream, which it therefore
reads with `fetch` rather than `EventSource`, and for covers. There are no
cookies, so another site's page can do nothing in a guest's name.

Only clients on a local network are talked to (`isLocalPeer()`). It is plain
HTTP: whoever can listen in on the network can read the key.

The port is 8787, or any free one if that's taken, and is kept for the next
run so that the links go on working.

## Which address

A device may have several: Wi-Fi, a hotspot of its own, a cable, a VPN; a head
unit has a dozen, most of them the car's insides. Which one the guest's phone
is on isn't known. So, as with signing in with a phone (`docs/android.md`):

- the server listens on all of them, and there's a link for each, the likeliest
  first (`WebRemote::rank()`; on Android `LocalAddresses.java`);
- the settings show one, in words too, with "Another network" to go to the next;
- the address a client last came in by goes first from then on;
- an open page knows them all: when the connection is lost, it asks them all
  at once (`/api/hello`) and moves to the one that answers.

## API

Requests and replies use JSON unless the table says otherwise.
Every `/api/` path but `texts` needs the key: 401
`{"error": "key"}` without it, and `X-CloudMus-Client` identifies the guest.
Blocked or disconnected guests get 403 `{"error": "blocked"}` /
`{"error": "disconnected"}`. Other errors: 400 `request`, 404 `not_found`,
405 `method`, 409 `conflict` (the queue has changed), 410 `gone` (a handle not
known any more: after a restart, say; load anew), 502 `source` (the source
failed or can't be reached). Actions answer 204. `null` fields are left out.

| | |
|---|---|
| `GET /`, `/app.js`, `/style.css`, `/fonts/…`, `/icons/…` | the page; no key |
| `GET /api/texts` | `{"language": "ru", "texts": {"Queue": "Очередь", …}}` by `Accept-Language`, keyed by the English text; no key |
| `GET /api/hello` | `{"name": "CloudMus", "hosts": ["192.168.1.5:8787", …], "animals": ["🦊", …]}`. The only one another origin may read: CORS (and its `OPTIONS`) for this device's own addresses |
| `GET /api/events?animal=…&manual=1` | `text/event-stream`: `player` and `queue` at once, then as they change; `speaker` for members; `kicked` on disconnect or block |
| `GET /api/time` | `{"serverReceive": ms, "serverSend": ms}` at request read and response write, on the same monotonic clock as the anchors. Ordinary HTTP/1.1 requests can reuse their connection. |
| `POST /api/speaker` | Any of `{"on": true, "place": "rearLeft", "offsetMs": -100, "volume": 60}`. Joining needs an open event stream. `on: false` leaves. 403 `speakers_off` if the owner hasn't allowed speakers. |
| `GET /api/sound/<stream>?from=0&frames=48000` | `application/octet-stream`, signed 16-bit little-endian stereo at 48 kHz (4 bytes a frame). Up to 48,000 frames per request. Can be short or empty while decoding, or at the end. 403 `speakers_off` when disabled or `speaker` without membership. 410 `gone` for an expired or unknown handle. |
| `POST /api/guest` | `{"animal": "🐼"}` — updates the guest's animal emoji |
| `GET /api/queue?offset=0&limit=100` | `Queue`; `limit` up to 200 |
| `POST /api/player/play`, `pause`, `next`, `previous` | |
| `POST /api/player/seek` | `{"positionMs": 61000}` |
| `POST /api/player/volume` | `{"volume": 40}`, 0–100 |
| `POST /api/player/shuffle` | `{"on": true}` |
| `POST /api/player/repeat` | `{"mode": "off" / "all" / "one"}` |
| `POST /api/queue/play` | `{"uid": 12}`, or `{"index": 3}` while the queue isn't `editable` |
| `POST /api/queue/remove` | `{"uid": 12}` |
| `POST /api/queue/move` | `{"uid": 12, "before": 15}`; `before` 0: to the end |
| `POST /api/queue/add` | `{"track": <handle>, "where": "now" / "next" / "end"}` |
| `GET /api/search?q=…&source=<handle>&source=<handle>` | `{"artists": [Artist], "albums": [Album], "tracks": [Track], "failed": ["YouTube Music"], "sources": [Source]}`. Without `source`, searches every searchable source. The active list's source goes first, and results alternate by source. `sources` lists every searchable source even if `q` is empty. The guest's filter is independent of the owner's search chips. |
| `GET /api/track/<handle>` | `Track` with optional `quality` (e.g. `"Opus · 160 kbps"`) and `webUrl` (HTTP(S)). If the app needs to probe a cached track, the reply waits up to about a second for quality. |
| `GET /api/artist/<handle>` | `{"artist": Artist, "description", "facts", "albums": [Album], "similar": [Artist], "popular": [Track], "links": [{"title", "url", "kind"}], "webUrl"}`. URLs are HTTP(S) only. |
| `GET /api/album/<handle>` | `{"album": Album, "description", "tracks": [Track], "more": true}`; `more`: there are further tracks than the first page |
| `GET /api/album/<handle>?saved=1` | the album response with `"saved": true` and `"more": false`. Uses the app's saved track list without contacting the source. 404 `not_found` if the app has no tracks saved for this album. |
| `GET /api/cover/<handle>?size=large` | the picture; 404 if there's none to be had |
| `GET /api/source-icon/<handle>` | the source manifest's SVG or PNG icon; 404 if there is no supported icon |

```
event: player
data: {"track": Track, "playing": true, "loading": false, "positionMs": 1000,
       "durationMs": 200000, "shuffle": false, "repeat": "off", "radio": false,
       "speakers": true, "volume": 60}

event: queue
data: {"revision": 7, "total": 120, "current": 4}
```

- `player`: without `track` nothing plays and nothing is there to go on with;
  `volume` controls the system's music volume on Android when adjustable
  and no guest is a speaker, and the player's own volume otherwise. The position comes at most once
  every few seconds and whenever it jumps; the page counts on by itself.
  `speakers`: guests may become speakers.
- `queue`: the page loads the part it shows again when `revision` changes.
  `current` is a place in the queue, -1 for none.

The three speaker paths require a valid `X-CloudMus-Client` header. The
`speaker` event goes to that client's event streams. It arrives on joining
and as the member's settings or the timeline change.

```
event: speaker
data: {"on": true, "place": "rearLeft",
       "places": ["stereo", "front", "frontLeft", "frontRight", "rear",
                  "rearLeft", "rearRight", "center", "subwoofer"],
       "offsetMs": -100, "volume": 60,
       "recipe": {"left": [0.0163296, -0.01143072], "right": [0.0163296, -0.01143072],
                  "highpassHz": 150, "delayMs": 15},
       "stream": "<handle>", "revision": 7,
       "anchor": {"frame": 48000, "time": 146377.25, "rate": 1.0},
       "totalFrames": 960000}
```

- Each recipe output gives the gains for the stereo input's left and right
  channels, with the cubic gains for the master and the speaker's trim
  already applied. The optional `volume` field is the trim, an integer
  clamped to 0–100 that defaults to 100.
  `highpassHz` and `lowpassHz` are optional. Add `offsetMs` to
  `delayMs`: a positive result plays later, a negative result plays earlier.
- The anchor names the frame heard at `time` in fractional milliseconds.
  `rate` is the ratio to 48,000 frames per second. An absent anchor means
  silence. Reschedule on a new revision or stream; use a gentle speed
  correction for a new anchor in the same revision.
- There is no `stream` when no track is loaded. `totalFrames` arrives once
  decoding has reached the end. A final `{"on": false}` ends membership.

```
Track  {"id": handle, "title", "artists": [{"name", "id"?: handle}],
        "album"?: {"title", "id"?: handle}, "durationMs", "cover"?: handle,
        "explicit"?: true, "video"?: true, "source": "Yandex Music", "sourceId": handle}
Artist {"id": handle, "name", "cover"?: handle, "source", "sourceId": handle}
Album  {"id": handle, "title", "artists": […], "year"?, "cover"?: handle, "source", "sourceId": handle}
Source {"id": handle, "name", "hasIcon": true}
Queue  {"revision", "total", "current", "offset", "editable": true,
        "entries": [{"uid": 12, "fixed"?: true, "unavailable"?: true, "track": Track}]}
```

- An artist or album without an `id` has no page.
- `sourceId` is the same handle as `Source.id`. Only handles work in source
  filters and icon requests. Responses use `Cache-Control: no-store`.
- The queue is in play order (`PlaybackController::playOrder()`): shuffled, if
  shuffle is on, like the app's own list. `fixed`: the entry that plays or is
  starting, which can't be moved or removed.
- Nothing played yet in this run: the queue is what Play goes on with, not
  `editable`, its entries without `uid`.
