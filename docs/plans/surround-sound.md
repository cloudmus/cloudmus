# Surround sound from several phones and speakers (plan, prototype)

Status: the prototype (stage 1) and the microphone calibration (stage 2, but for
remembering its results) are written, off by default; how it works is in
[`../web-remote.md`](../web-remote.md), "Guest speakers". It has been heard with a computer and
phones, each on its own Bluetooth speaker, and the calibration works there; how
steady that stays isn't measured, so stage 0 is still open. Several phones, each with its own Bluetooth
speaker, make one surround system in one room: the player runs on one of them,
the others join it from the web remote's page ([`../web-remote.md`](../web-remote.md)),
and each speaker plays its own channel. The same sound in several rooms comes
out of the same mechanism, with every speaker playing full stereo.

The figures for real devices are estimates to check; what is marked
*unverified* most of all.

## In short

- It can be done. The great unknown is how steady the latency of a Bluetooth
  speaker is, so **that is measured before anything is built** (stage 0).
- The rear channels are the safe part. A left/right pair made of two separate
  Bluetooth speakers is the risky one.
- It plays at once with a preset. Calibrating with a microphone makes it
  exact, and is remembered.

## How exact it has to be

| Case | Tolerable error | Expected |
|---|---|---|
| The same music in different rooms | 20–30 ms | yes |
| The same music from several speakers in one room | 5–10 ms | yes, once adjusted |
| Rear channels, delayed on purpose | about 10 ms | yes, once adjusted |
| A left/right pair, or a centre against the front | about 1 ms | not promised; a browser alone probably gives 1–5 ms |

A millisecond is 34 cm of sound's way, so where the listener sits matters as
much. When a left/right pair is off, it's what is in the middle that suffers:
the voice and the bass move aside or blur.

## Layouts

| Phones with a speaker | Layout | Risk |
|---|---|---|
| 2 | left, right | high |
| 3 | one front (L+R), two rear | low, but a narrow front |
| 4 | left, right, two rear | rear low, front high |
| 5 | the same and a centre | front high |

**The best front is one the speakers keep in sync themselves**: two that pair
as stereo (TWS, "Stereo Pair" and the like), connected to one phone. Three
phones and four speakers then make a quad. A laptop or a wired stereo as the
front does as well.

Music is nearly always stereo, so the channels are made from it:

- **Rear**: the difference (L−R), without bass, delayed by 10–20 ms and quieter
  than the front. The ear places a sound where it came from first, so the delay
  also hides small errors. Nearly mono recordings leave the rear almost silent;
  a little reverb could be an option for them.
- **Centre**: L+R, taken out of the sides in part, or the stage narrows.
- **Subwoofer**: the low frequencies.
- Real 5.1 only from local files that have the channels.

## How it works

1. **A common clock.** The page exchanges timestamps with the player often and
   trusts the exchanges with the shortest round trip.
2. **The player leads.** It says which sample sounds at which time; mpv's
   `audio-pts` gives the position past the output's latency, as far as the
   system knows it.
3. **Sound goes out ahead** and the page schedules it with Web Audio
   (`AudioBufferSourceNode.start(when)`).
4. **Drift.** Two devices' clocks part by about 1 ms in 20–50 s; the page
   corrects it by changing the speed by a fraction of a percent.
5. **Each device's own delay** is added on top: from the system, a slider or
   the calibration. The quick speakers wait for the slowest.

Every member gets the same stereo and makes its own role from it. The player's
own speaker takes a role too, by an mpv filter (`af`).

A pause, a seek and a change of track: either everyone starts together a moment
later, or the player acts at once and the others catch up. To be chosen on the
prototype.

### The sound's format

Decoded by the player, not the source's file: no codec missing in some browser,
and no difference in the silence decoders leave at the start.

| Format | Stereo, 48 kHz | |
|---|---|---|
| PCM, 16 bit | 1.5 Mbit/s | the prototype; three guests were too much for the Wi-Fi |
| **Opus**, 256 kbit/s | 0.3 Mbit/s | **the default** |
| FLAC | 0.8–1.2 Mbit/s | lossless, by choice |

Built: [`../web-remote.md`](../web-remote.md), "Guest speakers". Neither needs a
decoder of ours: `decodeAudioData` is there over plain HTTP too, exact to the
sample in Chrome 156 (desktop), 159 (Android) and Firefox 158. Safari is
*unverified*; the page checks for itself and takes what works.

Measured on eight MP3s (2026-12-27): Opus's error is 22–26 dB under the sound, no
more at the joints of its chunks, and 12–20 dB under it in the difference of the
channels, which the rear places play.

### What has to be built

- The decoded sound of the current and the next track, in `core/`. A second
  mpv with `ao=pcm` may do (*unverified* with the Android library).
- A lasting connection for the clock and the sound. `WebRemote::HttpServer`
  answers one request a connection; probably a WebSocket.
- The rules (roles, delays, layouts, the clock) in `core/` with tests, for both
  fronts.

## Adjusting the delays

| Level | The user | Expected error | Good for |
|---|---|---|---|
| Preset | does nothing | tens of ms, over 100 with some Bluetooth | speakers of one model, different rooms |
| By ear | moves a slider until the clicks merge | 5–10 ms | rear channels |
| Microphone | taps "Adjust", waits 20–30 s | about 1 ms if Bluetooth is steady | everything, a try at left/right too |

### Preset

- A choice of layout sets the roles, volumes and filters.
- The delay is the one remembered for this phone with this speaker; else what
  the system reports, which is often wrong for Bluetooth. The app may recognize
  the speaker; in a browser the guest picks or names it.
- No table of speaker models: the delay also depends on the phone, the codec
  and the firmware.
- Until calibrated, a forgiving mix: front speakers play mono or a slight
  balance rather than pure left and right, and the rear is quieter and delayed
  by 20–30 ms. It hides an error of 10–20 ms, not one of 100.
- "Hear an echo? Adjust" leads to the microphone, with the slider as the other way.

### Microphone

The phone in the listener's hand is the microphone, as the sound comes from the
speakers. Each is found by a sound of its own, played at a time the player has
set, all at once by now; the example has them in turn, as it was at first:

| Speaker | Set for | Heard at | Late by | Delay added |
|---|---|---|---|---|
| A | 0.000 s | 0.180 s | 180 ms | 60 ms |
| B | 2.000 s | 2.240 s | 240 ms | 0 (the slowest) |
| C | 4.000 s | 4.210 s | 210 ms | 30 ms |

Only the differences count, so the microphone's own latency cancels out, and the
distances to the listener (3 ms a metre) are in the result. Loudness is evened
out from the same recording.

- Each speaker has a set of frequencies of its own, played as a shaker's strokes, and is
  found in the recording by correlation. The first arrival counts, not the loudest: the
  rest is echo from the walls. At first each struck a note with a short sweep in
  turn; in a noisy company that was lost, and the same speakers were found by the
  sets of frequencies every time.
- All sound at once, the volumes and delays are corrected, and
  they are measured again until they are equally loud and in step. How exactly:
  [`../web-remote.md`](../web-remote.md).
- Too wide a spread means the speaker won't do for a left/right
  pair, and the app says so.
- A Bluetooth speaker falls asleep and swallows the start of a sound: wake it
  with a quiet one first.
- Record with the phone's own microphone, without noise suppression or
  automatic gain. The speaker's microphone would switch it to call mode.
- It can't tell left from rear: the speaker beeps, the user taps its place.
- It holds for that one spot: a metre aside is up to 3 ms per speaker.
- Only the app can record: a browser gives a plain HTTP page no microphone. The
  speakers' browsers don't need one.

Adjusting while the music plays turned out to be needed: a Bluetooth speaker's
delay drifts by some 10 ms in a quarter of an hour. The channels sound alike, so
each speaker has a noise of its own hidden under the music (written, on the
desktop, off by default: [`../web-remote.md`](../web-remote.md), "In step while the
music plays"). Open: how it does in a real room over an evening, the Android app,
true subwoofers.

## Joining

1. The main phone: "Surround sound" shows a QR code.
2. The others scan it and tap "Become a speaker" (a browser starts sound only
   from a tap).
3. A layout is chosen and the speakers are given their places.
4. The music plays; "Adjust" is there for whoever wants it exact.

Two kinds of member: the browser, for iPhones and guests, and later the CloudMus
app on Android, which can play with the screen off and knows its output's timing
better.

## Risks

- **Bluetooth latency**, usually 100–300 ms, may change after a pause or a
  reconnection, or wander while playing.
- **Wi-Fi and Bluetooth share 2.4 GHz**: 5 GHz is better for the phones.
- **A plain HTTP page** has no AudioWorklet, WebCodecs, microphone or wake lock.
  The plan does without them; a tiny silent video keeps the screen on (seen on
  a Pixel with Chrome 159, whose screen otherwise goes off after 30 s).
- **An old phone with a Bluetooth speaker** (Galaxy S4 mini, Android 7.1.2,
  Chrome 119): the output takes 120 ms at once, which the page took for a break
  and started the sound anew, 14 times in 35 s. With the limit at 300 ms and
  0.75 s queued there was none in 31 s, though its page once stood still for 277 ms.
  Its reported latency wanders between 264 and 384 ms: averaged over 2 s
  instead of 0.4 the error stays within some 10 ms of the player, not 30.
- **A phone with its screen off**: a Pixel with Chrome 159 played on for six
  minutes, through a pause of the player too. It needs the page's silent file
  (`awake.js`) and Chrome not set to "Restricted" in the phone's battery
  settings: then Android silences it 5 s after the screen goes off. iOS most
  likely stops the sound (*unverified*).
- **The battery** of the main phone, which decodes and serves
  ([`android-battery.md`](android-battery.md)).
- **Access**: a guest would get the sound itself, not just the controls.
  Proposed: a switch of its own in the settings.

## Stages

0. **Is Bluetooth steady enough?** The tool is ready:
   [`tools/speaker-latency`](../../tools/speaker-latency/README.md); the
   measurement isn't done. A test page on two phones with speakers
   clicks once a second; a third device records for 30 minutes, with pauses and
   a reconnection.
   - Apart by 1–2 ms: everything, separate left and right too.
   - 3–10 ms: rear channels; the front on one speaker or a factory stereo pair.
   - More, or jumps: adjusting all the time from the microphone, which is much
     harder. Think again before going on.
   - Back to the same delay after reconnecting: a remembered one is enough. If
     not, a quick adjustment starts every session.
1. **Prototype** (written, to be heard): the player and two browsers at the rear,
   the clock, PCM and a slider. Is the effect worth it, and does it stay in sync?
2. **Microphone calibration** (written, on the desktop and in the Android app), and
   remembering its results (not yet).
3. **The feature**: layouts and places, volumes, pause, seek and track changes,
   the settings of both fronts, `docs/web-remote.md`.
4. **More**: centre, subwoofer and separate left/right if the measurements allow
   it; the Android app as a speaker; the same music in every room.

Measured on one Linux computer (2026-12-24), the player and Chrome each on a
virtual output: once the clocks had settled, about 30 s after joining, the page
kept within 0.1–0.5 ms of the player; two pages within about 0.7 ms of each other.
Sound comes about 0.5 s after the tap and 0.2 s after a track change. mpv's own
readings of its position on a real Bluetooth output scatter by 3 ms, which the
timeline smooths. The speaker's own delay isn't in any of this.

Snapcast, a finished synchronous player for several rooms with a web client,
is worth a comparison at stage 1.

## Open questions

- Which speakers and phones are at hand, how many, and can the speakers pair as
  stereo? Is there an iPhone?
- May a guest become a speaker without asking, or does the owner allow it?
- Who leads first: the desktop is easier to develop on, the phone is what the
  idea is about.
