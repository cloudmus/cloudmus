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
  lock while a page is open, until the remote rests (`docs/android.md`, "Web
  remote").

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
player's monotonic clock. The guest session keeps mpv's audio output running
with silence across pauses, seeks, stops, track changes (however long the next
track loads) and the end of the queue: an endless silent file stands behind
every track and in place of a stopped one, for mpv closes its output as soon
as it has nothing to play. Reopening it would give a Bluetooth speaker another
delay than the one it was tuned with. The last guest leaving restores ordinary
output behavior. So does the remote's rest (`Api::resting()`): after 10 minutes
with nothing playing, and no one searching or pressing anything, the output is
let go while the guests stay members, and it's kept running again from the next
such action or the music. What an open page sends by itself doesn't count.
Until then a paused phone keeps its audio hardware awake. mpv's `ao_audiotrack`
needs our patch for this (`packaging/mpv/patches/android`): without it a pause
wrote no silence and kept a processor core busy.
A guest's page keeps its own output open too, by a constant too low to hear:
Chrome closes one after 30 s of pure silence.

A pause, seek, stall or output change updates the timeline independently of how
much PCM has been decoded. A fresh output's position takes about 0.3 s to
settle. Seeks and manual track changes can use a 0.12 s window when the output
has been running continuously for at least three seconds. In the first eight
seconds an anchor that turns out to be wrong can still be corrected at once.
The log includes whether the output was already continuous.

When mpv has queued a file for gapless playback, the remote begins decoding
it after the current track finishes decoding. Guests can fetch into that
prepared stream, and the browser's resampler uses samples on both sides of
the boundary. On automatic promotion the player keeps the prepared handle
and carries its old anchor over by subtracting the decoded length of the old
track. Manual skips and seeks start a new revision. Withdrawing a prepared
stream cancels any of its buffered or scheduled audio.

The sound goes out as Opus (256 kbit/s, 0.3 Mbit/s with its container) or as FLAC,
lossless and about three times as much; the owner chooses in the settings. It is
cut into chunks (Opus 1 s, FLAC 0.5 s), each a file of its own that the browser's
`decodeAudioData` takes, so any can be the first. An Opus chunk brings 80 ms of the
sound before it and 20 ms after it, for the codec to settle; the page cuts them
off. `WebRemote::encodeSound` makes a chunk on a thread of its own, once for all
who ask for it, and `Speakers` keeps the last dozen. The page first decodes a tiny
file of each kind and tells in `formats` which came out exact to the sample. One that
has no Opus gets FLAC, and one with neither, raw PCM.

How busy the network is shows in the speakers' panel: the share of the time the
sound takes to arrive, over the last 10 s, for each guest and the worst of them,
and the Mbit/s of all. The page measures it and says so with its next request: the
system takes a reply off the server's hands long before it has arrived. Once
that stays at 70% or more for 3 s, the whole line turns red. A guest whose sound broke
off in those 10 s turns red alone. Either way so do the mark on its animal and the
player's speaker button, the hint tells which it is, and the log gets a line every 10 s
(`WebRemote::DeliveryLoad`). Sound that is late within 5 s of a start, a seek or a
correction, or during a calibration, doesn't count: it has to be fetched first.

A guest's output can slip at once by tens of milliseconds, as an old phone's does when
its screen goes off. The page notices within a quarter of a second by the output's own
timestamps and starts anew from the sound in hand: a gap of some 0.1 s instead of an echo
of several seconds. A slip under 30 ms is slewed away instead, without a gap. Browsers without such timestamps catch up slowly.

Chrome on Android can claim a delay of minutes after the page is reloaded, counting
down to the truth in real time. The page takes nothing above 2 s: until the claim makes
sense again it goes by the delay it last measured, which it keeps across reloads.

An old phone once played on in silence for minutes though all looked right. So the page
listens to what goes through it (`sync/meter.js`): music that goes in and doesn't come out
for 1.5 s has everything it passes made anew, with a `muted` event in the log below.

For finding out afterwards why a speaker went out of step, its page also reports on
itself (`sync/telemetry.js`): every 10 s, and within a second when something happens,
though never more often than every 5 s. The app only writes it to its own log, as JSON
under `cloudmus.webremote.telemetry` after the start of the guest's id (on the desktop
with `--debug`), and keeps it out of crash reports. Durations are in milliseconds;
`error`, `buffer`, `fetch`, `decode` and `tick` are `{n, min, avg, max}` since the last
report, which covers `ms`.

| Field | What it tells |
|---|---|
| `error` | how far this speaker is from the player, by its own reckoning |
| `late`, `underruns` | times the sound came too late, and times it broke off, since joining |
| `level` | the music's peak as given to the browser, as it reaches the place's mix, and after that; 1 is full scale |
| `buffer`, `fetch` | the sound in hand at each request, and how long the reply took |
| `decode`, `decodeLoad` | time to decode a chunk, and that as a percentage of the sound in it: near 100 the device can't keep up |
| `tick`, `busy` | time between runs of the 20 ms timer (1 s when hidden), and the percentage of real time the runs take. A browser doesn't tell the processor's load; late timers give it away |
| `latency`, `reported`, `stamped` | the output's delay in use, what the browser says, and what its presentation timestamps come to |
| `correction` | the speaker's own, set by the owner or the microphone |
| `rendered`, `heard` | how far the sound handed to the output, and the sound it says is heard, lag behind the page's clock since joining. A stumble of the output stays in both; one further on, in Bluetooth, shows in neither |
| `trace` | `[ms ago, rendered, heard, reported]` five times a second, from 3 s before to 8 s after the page was hidden or shown, or its output stumbled |
| `audioPpm`, `clock` | how the audio device's clock runs against the page's, and the page's against the player's |
| `context`, `awake`, `media` | the audio context's state, what keeps the screen on, whether the silent file that keeps the page alive plays |
| `events` | `[ms ago, name, …]`: `hidden`, `visible`, `freeze`, `thaw`, `late-timer`, `context`, `audio-jump`, `latency` and `slip` (from, to), `latency-lost` (in use, claimed), `timeline` (revision, state, correction), `next-track`, `status`, `realign` (error), `underrun`, `late-sound`, `fetch-failed`, `clock-lost`, `connection-lost`, `connected`, `online`, `offline`. Those of a lost connection come with the first report after it |
| `device` | browser, cores, memory and the output's sample rate; in the first report |

Stereo plays both channels as they are. The front mixes them, and front
left and right each take one channel. The rear takes the difference with the
bass removed. Rear left and right each favor their own channel, subtracting
70% as much of the other. The rears are quieter and 15 ms later. The center
takes a quieter front mix and the subwoofer plays the low frequencies.
Single-channel places send the same mix to both outputs for speakers that
combine them to mono.

The note button in a speaker's row plays two notes there, over the music, to
hear that it works; a guest's page has one for itself. The place in the room
lights up meanwhile. A guest gets it as `test` in its `speaker` event, with a
number that goes up; the player plays its own through a second mpv output, so
it sounds on pause and with nothing loaded too.

The owner can calibrate the guest speakers with a microphone at
the listening position. Choose an input or use the system default. When the
default is Bluetooth, CloudMus prefers an available non-Bluetooth microphone
to avoid switching the speaker into call mode. The calibration sounds in place of
the loaded track, which needs to be long enough, 34 seconds; with none
loaded, as after a start of the app, it sounds in place of silence. Let newly joined speakers settle
before starting.

Everyone plays at once, so it takes no longer with more speakers, and a room
full of people does it little harm:

- **The code** (`CalibrationCode`) tells the speakers apart. Each has some
  hundreds of frequencies of its own, strewn over 1.5 to 9 kHz, and a share is
  left to nobody: they show the room's noise, and where it's louder the search
  relies on the frequencies less. The sound repeats every 2 s, so the frequencies
  stay apart however late a speaker is. The phases are chosen so that it sounds as
  a shaker, with even levels: a sound of few strong tones would be found at
  several times at once. The recording is searched for it by 4 s
  windows, also a little faster and slower, as no two devices' clocks run alike.
  The first arrival that comes near the strongest one counts: the room's echo can
  be louder than the direct sound. In a simulated room of voices and claps it's found with the
  noise 15 dB over the speakers.
- **The knocks** tell the ear how near the end is: the more is settled (who is
  heard, equally loud, in step), the higher they are, by a step every half a second,
  and down again if something comes apart. They stay below 1.5 kHz, out of the code's way.
- **The chord** of a marimba when everything is settled, by everyone together,
  for the ear to hear that they are in step. It's left out if something failed or the
  track has no room for it.

The player plays its own from a file that mpv takes for another audio track of
the loaded one, so it follows the track's clock. When the melody changes, the file is
rewritten some seconds ahead of what mpv has read: a filter changed on the way
would be a break in the sound, and the guests would start anew. Only the chord is
such a filter, a formula for `aeval`. The guests get the same samples.

After each window (`CalibrationTuning`):

- a speaker that isn't heard gets louder, by about 10 dB at a time, up to 130 on
  the volume's scale. Not heard twice at that, it's left out. One that was heard
  well and isn't now was lost to something else: it stays as it is,
  by the last level that counted;
- the others go up or down to a common level: their average, but no more than
  the weakest gives at its loudest, and below what overloads the microphone. If
  one is poorly heard over the noise, the level goes up;
- together over 0.3 of the microphone's full scale, everyone gets quieter. Louder
  ones are held back by a limiter in a speaker or the microphone, so they all come
  alike, and raising the one that seems quiet would change nothing but the noise;
- a delay is corrected at once if both halves of the window tell the same (within
  1.5 ms), or else when two windows agree on it (within 4 ms).

A phone keeps adjusting its pace to the player's clock, so its sound sways by
up to a millisecond. Inaudible, but over a window that spreads its frequencies
into the others' and makes it look quiet or absent. `CalibrationCode` follows
the sway in half-second blocks and undoes it before measuring.

The next window then checks it all, and the calibration ends as soon as nothing
needs changing: levels within 1.25 dB of the common one, delays within 4 ms, or 7 ms
once corrected (two ways to the microphone may differ by that much). So
a speaker that compresses its sound, as Bluetooth ones do, is matched too. There
are at most eight windows, and at least four must fit in the track. It takes
about 20 seconds when nothing is in the way, up to a minute if it doesn't settle.
A window starts once the last changes have reached the outputs.

The panel lights the place and the row of whoever is heard at the moment (the
calibration's `sounding`), by the timeline and how late each was last measured.
Its sliders and corrections move to what is being tried after every window, each
volume against the loudest, as it would be kept; called off, they go back.

The microphone records only during the measurement and holds its samples in
memory. Meanwhile its level is shown, and a microphone that gives nothing at
all is pointed out. Each speaker gets a small wave for its code over the noise,
updated after every window: green from 12 dB on, when the measurement can be
relied on. If one can't be measured for the noise, the app says so. CloudMus measures the first arrival of each code against the player,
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
it. The loudness is taken from the code's frequencies alone, so a steady noise in the room does
no harm. One that isn't heard, or doesn't settle, is named, and the rest are
matched all the same. An interrupted calibration leaves everything as it was, the
corrections included; a page doesn't remember those tried meanwhile. The normal
mix, balance and delay for each place apply when the track resumes from its
original position and pause state. Changing track, seeking, pausing or
changing the speaker setup interrupts the measurement.

### In step while the music plays

A Bluetooth speaker's delay drifts by some 10 ms in a quarter of an hour, and the
browser doesn't see it. *Keep in step by the microphone while the music plays*, on
the desktop and in the Android app (off by default; without it there is no code in
the sound, and the microphone is left alone), checks once a minute and puts right who drifted: only
the delays, never the volume (`SyncCheck`).

- **The code** (`HiddenCode`) is a noise of each speaker's own with the music's
  spectrum of every 21 ms, 17 dB below it: not heard in a trial, while 8 dB below
  was. It depends only on the speaker's number and the place in the track, so the
  same chunk is always the same. The guests' is mixed into the chunks as they are
  served, with the place's weights, so that it's under what that speaker plays. The
  player's goes out by a second quiet stream (`Playback::SideStream`) held within
  15 ms of the music, silent until it's there. The subwoofer can't carry one, nor
  can a page that takes only uncompressed sound.
- **What was played when**: a page plays a little faster or slower to stay in step,
  so while its state says `tellsPace` it reports how it played
  (`sync/pace.js`, `PlayedPace`).
- **A window** (`SyncWindow`) is 30 s of the microphone. The music is looked for
  first, up to half a second either way, and then taken out of the recording: it's
  known, so it is fitted for each frequency with the room's echoes, anew every 3 s.
  Before that the search finds how much each speaker's clock is off what its page
  tells, up to 320 ppm, by which drift takes out the most: a page's idea of its own
  clock wanders by 100–200 ppm, and at that hardly any music would come out.
  In what remains `HiddenCodeSearch` finds the codes, up to 120 ms around. One that
  plays well before the rest keeps its music in there, over everybody's code, so once
  it's found all is done anew with it in its place. A speaker not made out, up to three
  times in a row, may be up to half a second off, as a browser opened anew comes without
  its correction: its music is then still in what remains and tells the place, and its
  code there tells whether it's the one. So is the player itself: a loud speaker far off
  is taken for the music's place, and then it's the player that is missing. Those far
  off are found one after another, the louder first, in up to five rounds, and who isn't
  there is looked for in its own place again. A peak has a
  certainty; chance alone gives up to 6, and 7.5 counts as sure.
- **The correction** is against the player's own code, so the microphone's delay
  doesn't matter. Up to 6 ms is applied at once, and up to 25 ms if it was heard
  clearly (a certainty of 15); anything else only when the next window, which then
  comes at once, finds the same, give or take 8 ms or, far off, a
  quarter: an old phone's delay sways by tens of ms. The state then says `glides`,
  and the page slews there without a gap (up to 25 ms).
- Where a speaker belongs: together with the player, as the calibration has it.
  After the owner changed a correction by hand, the ear is right: the next sure
  window is what is kept from then on, unless that's over 40 ms off the player: such an
  echo is out of step and put right. A correction a page only remembered, and brought
  along as it joined, isn't one of those: it's put right like any other.

The line under the switch tells what the last check made of every speaker that
isn't in step: corrected, to be checked again, not made out, not playing through,
or fallen silent (it plays and was heard well before, but not in two checks in a
row that hear the player clearly, the second at once, and it wasn't turned down: a
Bluetooth speaker that hung or lost its phone). The last turns the player's
speaker button red as well. It also tells that there was no check for two and a
half minutes of music.

While it listens a little microphone is lit beside the switch, with what it hears,
and on the player's speaker button; it's dim while what was heard is worked out
(`RemoteControl::microphoneUse`; the calibration lights the button's too).

With `CLOUDMUS_CALIBRATION_DIR` set, every window is kept in its `sync` folder for
looking into (`docs/development.md`, "Looking into the check under the music").

### In the Android app

In the Android app the phone's own microphone listens, without the system's
gain control. It isn't Android's fast capture: a GWM head unit wires that to its
radio tuner, which is silent (`docs/plans/gwm-head-unit.md`, "Microphone"), and the
microphone's delay doesn't matter here. The app asks for the permission when the calibration is first
started, and keeps the screen on: Android gives silence to an app that isn't on
the screen. The phone's own volume stays as it is.

*Keep in step by the microphone while the music plays* asks for the same
permission and listens with the screen off too, by a foreground service of the
microphone type (`MicrophoneService`), with a notification. Android lets such a
service start only while the app is on the screen. So it runs from the moment a
speaker has joined until ten seconds after the last one has gone, enough for a
page to be opened anew, or until the remote rests. Later it's made up for at the
next check with the app open; until then the line under the switch asks
to open CloudMus.

The page's part: the speaker button in its player opens a sheet with the switch,
the place in the room and the correction, which that browser remembers.
`resources/web/sync/` plays the sound: `clock.js` keeps the common clock and maps
it to the audio clock, `decode.js` decodes, `pcm.js` resamples, `speaker.js` fetches ahead (6 s of
Opus, 4 s of FLAC) and schedules. While it has sound in hand it waits for a slow
reply that long, up to 8 s, rather than asking for the same again.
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
| `POST /api/speaker` | Any of `{"on": true, "place": "rearLeft", "offsetMs": -100, "volume": 60, "formats": ["opus", "flac"]}`. Joining needs an open event stream. `on: false` leaves. 403 `speakers_off` if the owner hasn't allowed speakers. |
| `POST /api/speaker` | `{"waiting": true}`: asked to play (see `speaker-ask`), the page needs a tap first. The owner is told by a bubble at the guest's badge. |
| `POST /api/speaker/telemetry` | An object of up to 8 KB for the log (see above). 403 `speaker` without membership, 429 for more than 30 a minute. |
| `POST /api/speaker/pace` | While the state says `tellsPace`: `{"stream": …, "run": 3, "clock": [context s, ms], "points": [[context s, frame], …]}`, up to 100 points: which frame was scheduled when by the page's audio clock, and when, by the player's clock, a moment of it is heard. `run` counts the times the sound started anew. 400 if it makes no sense, 403 `speaker` without membership. |
| `GET /api/sound/<stream>?from=0&frames=48000` | `application/octet-stream`, signed 16-bit little-endian stereo at 48 kHz (4 bytes a frame). Up to 48,000 frames per request. Can be short or empty while decoding, or at the end. 403 `speakers_off` when disabled or `speaker` without membership. 410 `gone` for an expired or unknown handle. |
| `GET /api/sound/<stream>?format=opus&from=48000` | `audio/ogg` (`opus`) or `audio/flac` (`flac`): the chunk that starts there, `from` a multiple of the event's `format.chunk`. `X-Sound-Frames` is how many of its frames are valid: fewer at the end of the track; 0 with an empty body while that much isn't decoded yet, or past the end. 400 for another `from`, 415 `format` for an unknown one. Any sound request may tell of the last one: `took` (ms), `got` (frames, 0 if it failed), `size` (bytes), with `buffer` (ms of sound in hand) and `misses` (times the sound broke off so far, starts aside) |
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
| `GET /api/album/<handle>` | `{"album": Album, "description", "links", "tracks": [Track], "more": true}`; `more`: there are further tracks than the first page; `description` and `links` (as an artist's) are left out when there are none |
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

`speaker-ask`, with an empty object, asks the page to join: the owner has switched the
guest on as a speaker from the menu of its badge. A page tapped before starts the sound by
itself, others show a button. Switching off sends `speaker` with `"on": false`.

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
       "format": {"name": "opus", "chunk": 48000, "lead": 3840},
       "totalFrames": 960000,
       "next": {"stream": "<prepared-handle>", "totalFrames": 912000}}
```

- Each recipe output gives the gains for the stereo input's left and right
  channels, with the cubic gains for the master and the speaker's trim
  already applied. The optional `volume` field is the trim, an integer
  clamped to 0–100 that defaults to 100.
  `highpassHz` and `lowpassHz` are optional. Add `offsetMs` to
  `delayMs`: a positive result plays later, a negative result plays earlier.
- The anchor names the frame heard at `time` in fractional milliseconds.
  `rate` is the ratio to 48,000 frames per second. An absent anchor means
  silence. Reschedule on a new revision. In the same revision, a promotion
  to the advertised `next.stream` changes frame zero to the end of the former
  current stream. Keep the queued samples and use a gentle speed correction
  for subsequent anchor changes.
- `format` is what to ask the sound in: `opus`, `flac` or `pcm`; `chunk` and `lead`
  (what comes before the chunk in a decoded file) in frames. It can change in the
  middle of a stream, whose frames stay the same.
- There is no `stream` when no track is loaded. `totalFrames` arrives once
  decoding has reached the end. `next` is optional and appears only when the
  current `totalFrames` is known. It contains its own `stream` and optional
  `totalFrames`. Its requests use frame zero of the prepared file. Dropping
  or replacing `next` withdraws the previous preparation. A final
  `{"on": false}` ends membership.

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
