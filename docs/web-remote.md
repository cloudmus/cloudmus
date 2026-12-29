# Web remote

A page the app itself serves to browsers on the local network: the queue, the
player, the volume, search, artists and albums. A guest opens it by a QR code
or a copied link. Off by default. Both Qt fronts have it (the TUI doesn't): it
is in `core/`, as `WebRemote::` (`core/src/WebRemote/`) with
`ViewModel::RemoteControl` for the settings page, and the page itself is
`core/resources/web/`. On Android it runs in the playback service's process.

## In the app

- Desktop: Settings → Web remote (`Ui::Settings::RemotePage`), and connected
  guests at the bottom-left of `HeroPanel` (`Ui::RemoteGuestsStrip`).
- Mobile: Settings → Web remote (`RemoteSettingsPage.qml`), and connected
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
Settings → Web remote.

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

JSON both ways. Every `/api/` path but `texts` needs the key: 401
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
| `GET /api/events?animal=…&manual=1` | `text/event-stream`: `player` and `queue` at once, then as they change; `kicked` on disconnect or block |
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
       "volume": 60}

event: queue
data: {"revision": 7, "total": 120, "current": 4}
```

- `player`: without `track` nothing plays and nothing is there to go on with;
  `volume` controls the system's music volume on Android when adjustable,
  and the player's own volume otherwise. The position comes at most once
  every few seconds and whenever it jumps; the page counts on by itself.
- `queue`: the page loads the part it shows again when `revision` changes.
  `current` is a place in the queue, -1 for none.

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
