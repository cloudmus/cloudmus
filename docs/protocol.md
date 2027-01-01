# CloudMus Source/Front RPC Protocol

**Version:** `1.12` (see §12 for versioning rules)

## 1. Overview

This protocol connects a **front** (the UI application — TUI, Qt, GTK, ...)
to one or more **sources** (per-backend adapters — Yandex Music, VK,
SoundCloud, internet radio, ...). A source is a standalone process, spawned
by the front, speaking JSON-RPC 2.0 over its own stdin/stdout. The front and
each source may be written in different languages; the only shared contract
is this document.

Design goals, in order:
1. Trivial to implement a new source in any language (no framing library, no
   codegen required).
2. A source declares what it can do (**capabilities**) instead of the front
   hardcoding per-backend behavior.
3. The front can play audio itself (reusing one playback engine across every
   source that supports it) or defer to a source that plays itself.

This document is the normative reference. If a source or front's behavior
disagrees with this document, the document wins.

---

## 2. Transport & framing

- Communication is over the source process's **stdin** (front → source) and
  **stdout** (source → front). A source's **stderr** is free-form
  human-readable logging and is never parsed by the front.
- Encoding: **UTF-8**, no byte-order mark.
- Framing: **newline-delimited JSON (NDJSON)**. Exactly one JSON *value* per
  line, terminated by `\n`. No `Content-Length` headers, no multi-line
  pretty-printing.
- Each line is exactly one JSON-RPC 2.0 **Request**, **Response**, or
  **Notification** object (see §3). **Batches (JSON arrays of requests) are
  not supported** — a line MUST be a single object, never an array.
- Writers MUST serialize compactly (e.g. Python: `json.dumps(msg,
  separators=(",", ":"), ensure_ascii=False)`, then append `\n` and flush).
  Compact serialization is what guarantees a message never contains a raw,
  unescaped newline — pretty-printing breaks framing and MUST NOT be used
  on the wire.
- Readers MUST tolerate and skip blank lines, but a conformant writer never
  emits one.
- **A source's stdout carries the RPC stream exclusively.** Nothing else —
  no debug prints, no third-party library output, no warnings — may ever
  reach stdout. Every source implementation MUST redirect stdout for
  everything except the RPC writer before doing anything else at startup:

  ```python
  import sys, logging
  _rpc_out = sys.stdout       # capture the real stream first, before anyone else touches it
  sys.stdout = sys.stderr     # any stray print() from here on lands on stderr instead
  logging.basicConfig(stream=sys.stderr, level=logging.INFO)
  # only the RPC writer object holds a reference to _rpc_out; nothing else uses it
  ```

  This must also cover third-party dependencies that may write to stdout by
  default (HTTP client libraries emitting warnings, etc.) — configure their
  loggers/warning filters to stderr as well.
- The front similarly never expects anything but valid protocol lines on a
  source's stdout; a line that fails to parse as JSON is treated as a
  protocol violation (see §9, source unavailable handling in the
  architecture plan).

---

## 3. Message envelope

Standard JSON-RPC 2.0 objects, restated for clarity:

**Request** (front → source, expects a Response):
```json
{"jsonrpc":"2.0","id":1,"method":"catalog.listPlaylists","params":{}}
```

**Response — success:**
```json
{"jsonrpc":"2.0","id":1,"result":{"playlists":[...]}}
```

**Response — error:**
```json
{"jsonrpc":"2.0","id":1,"error":{"code":1300,"message":"Playlist not found","data":{"retryable":false}}}
```

**Notification** (source → front, no response expected, no `id`):
```json
{"jsonrpc":"2.0","method":"state/changed","params":{"state":"playing","trackId":"123"}}
```

Rules:
- `id` is a JSON number, assigned by the front, unique among that source's
  currently in-flight requests. Sources echo it back verbatim in the
  Response.
- A source handles requests **concurrently** and answers each as it is
  done, in any order: one slow request (a long playlist) must not hold up
  the others behind it (a `playback.play`). Nothing about the order they
  are handled in is promised. A front that needs one — a radio's
  `feedback.skip` before the next track's `feedback.trackStarted`, a
  `feedback.like` before a `feedback.unlike` — waits for a request's
  Response before it sends the next. `initialize` is answered before any
  other request is read, and nothing after `shutdown` is.
- **Sources never initiate Requests to the front in protocol version 1.0**
  (no reverse RPC). A source only ever sends Responses and Notifications.
  This keeps a front's dispatcher a pure response/notification consumer.
- All `method` names are namespaced as `namespace.methodName` (requests) or
  `namespace/eventName` (notifications) — the `.` vs `/` separator is what
  visually distinguishes a callable method from a push notification at a
  glance in logs and examples.

---

## 4. Lifecycle

### 4.1 `initialize` (request, front → source)

Must be the first request sent. A source must not emit any notification
before responding to `initialize` (an `auth/prompt` may immediately follow
the `initialize` response if `auth.required` is true and no valid session
exists — see §10).

**Params:**
```json
{
  "protocolVersion": "2.0",
  "front": {"name": "cloudmus-tui", "version": "0.1.0"},
  "locale": "ru"
}
```

`locale` is optional (1.11+): the language the user wants, as a BCP-47
tag (`ru`, `pt-BR`). A source that supports it sends every user-facing
string (§7.8) in that language; an absent or unsupported locale means
English. A source that doesn't know the field ignores it.

**Result:**
```json
{
  "protocolVersion": "2.0",
  "source": {
    "id": "yandex-music",
    "name": "Yandex Music",
    "version": "0.1.0",
    "description": "Yandex Music streaming service"
  },
  "capabilities": { /* §5 */ }
}
```

`source.description` is optional — a short human-readable description of
the service, for a front to display alongside the name (e.g. in a
per-source info panel). Absent when a source doesn't supply one; a front
should just check for its presence rather than assume it's always there.

If the front's `protocolVersion` major component doesn't match what the
source supports, the source returns an error (code `1000`-range is for auth;
use a dedicated value `1` in the standard JSON-RPC "Invalid params" style, or
more precisely: reply with a normal error object, code `-32602` "Invalid
params", `data: {"reason": "protocolVersion mismatch", "supported": "2.0"}`).
The front then refuses to use that source at all — **v1 does no subset
negotiation.**

### 4.2 `shutdown` (request, front → source)

No params, empty result `{}`. Sent when the front is closing that source
down. After responding, the source should stop emitting notifications and
may exit; the front closes the source's stdin immediately after receiving
the response, which the source's read loop observes as EOF. If the process
hasn't exited within a short grace period after that, the front sends
`SIGTERM`, then `SIGKILL` as a last resort. There is no separate "exit"
notification — EOF on stdin is the signal.

### 4.3 Proxies (process environment)

Some services are only reachable through a proxy, chosen per source by the
user. The front passes it in the environment it spawns the source with —
nothing on the wire changes:

| Variable (also lowercase) | Value |
|---|---|
| `HTTP_PROXY`, `HTTPS_PROXY`, `ALL_PROXY` | `http://[user:pass@]host:port` or `socks5h://[user:pass@]host:port` |
| `NO_PROXY` | `localhost,127.0.0.1,::1` |

- A source must send **all** of its own network traffic through them
  (Python's `requests` and `yt-dlp` do so by default; `requests` needs
  `PySocks` for `socks5h://`). With `socks5h`, host names are resolved by the
  proxy too.
- For a source set to connect directly, the front removes these variables
  (inherited from its own environment) instead; left alone, they are the
  system's.
- The front fetches what a source hands it — stream URLs, cover art —
  through the same proxy: a service may only honor a stream URL from the
  address that asked for it.
- A different proxy takes effect by restarting the source (§4.2, then a new
  process and `initialize`).

---

## 5. Capabilities

Returned inside the `initialize` result. All fields are required unless
marked optional; a source should be explicit rather than relying on
defaults, since the front does not assume any implicit capability.

```jsonc
{
  "playback": {
    "providesStream": true,
    "selfPlayback": false,
    "controls": { "pause": false, "seek": false, "volume": false }
  },
  "browse": {
    "playlists": true,
    "likedTracks": true,
    "radio": true,
    "search": false
  },
  "feedback": { "like": true, "dislike": true, "skip": true },
  "download": true,
  "auth": { "required": true }
}
```

| Field | Type | Meaning |
|---|---|---|
| `playback.providesStream` | bool | Source resolves a playable stream/URI for the front to play via its own playback engine (see §8's `track/streamReady`). |
| `playback.resolveStream` | bool | Optional (1.8+): source can resolve a future track without starting playback; enables front-side preloading. Only valid with `providesStream`. |
| `playback.selfPlayback` | bool | Source plays audio itself; the front only mirrors state pushed via `state/changed` and forwards transport commands to the source. **Must not be `true` at the same time as `providesStream`** — if a source sets both, the front logs a warning and behaves as if only `providesStream` were true. |
| `playback.controls.pause` / `.seek` / `.volume` | bool | Only meaningful when `selfPlayback` is `true`. Declares which transport commands (§7.3) the front may send. Ignored entirely in `providesStream` mode, where the front's own playback engine always has full pause/seek/volume control locally. |
| `browse.playlists` | bool | `catalog.listPlaylists` / `catalog.listTracks` supported. |
| `browse.likedTracks` | bool | `catalog.listLiked` supported. |
| `browse.radio` | bool | `catalog.startRadio` and `radio/tracksAdded` supported. |
| `browse.delete` | bool | Optional (1.22+). `catalog.deleteTracks` / `catalog.deletePlaylist` (§7.11) delete what is marked `deletable`. |
| `browse.editPlaylists` | bool | Optional (1.3+). `catalog.getTrackPlaylists` / `addToPlaylist` / `removeFromPlaylist` (§7.6) are supported on the source's `editable` playlists. |
| `browse.artists` | bool | Optional (2.3+). `catalog.getArtist` (§7.1) takes an artist's non-empty `id`. |
| `browse.albums` | bool | Optional (2.3+). `catalog.listTracks` (§7.1) takes a track's non-empty `album.id`. |
| `browse.savedArtists`, `browse.savedAlbums` | bool | Optional (2.4+). The service keeps the artists / the albums the user saved: `catalog.listSaved`, `catalog.setSaved` (§7.1). |
| `browse.search` | bool | The source supports `catalog.search` (2.5+, §7.1). |
| `feedback.like` / `.dislike` / `.skip` | bool | Corresponding `feedback.*` methods (§7.4) are accepted. |
| `feedback.played` | bool | Optional (1.19+). `feedback.played` (§7.4) is accepted: the source passes plays outside a radio on to the service's listening history. |
| `download` | bool | `catalog.downloadTrack` (§7.5) is supported. |
| `downloadControl` | bool | Optional (1.7+). Downloads report `download/progress` and can be stopped with `catalog.cancelDownload` (§7.5). |
| `downloadFromStream` | bool | Optional (1.12+). The front may save a track from the stream `playback.resolveStream` returns, downloading, naming and tagging the file itself; the source needs no `catalog.downloadTrack` (§7.5). |
| `settings` | bool | Optional (1.4+). The source has settings of its own: `settings.describe` / `settings.update` (§7.7) are supported. |
| `network` | bool | Optional (1.10+), **defaults to `true` when absent**: the source reaches the network, so the front offers its per-source Connection setting (system / direct / proxy) and routes the source's streams and covers through it. A source working only with local files declares `false`. |
| `connectionCheck` | bool | Optional (1.19+). `connection.check` (§7.9) is supported, and the source sends `connection/changed` (§8) when it notices its service go away or come back. |
| `hostMedia` | bool | Optional (1.20+). The source shows the media library the front's platform keeps (Android's MediaStore): it takes `media.setLibrary` and sends `media/wanted` (§7.10). A front without such a library ignores it. |
| `localization` | object | Optional (1.11+). `{"locales": [string, ...]}`: the source can answer user-facing strings in these languages (BCP-47, English implied) and supports `localization.setLanguage` (§7.8). |
| `auth.required` | bool | Whether the source needs an authenticated session before any `catalog.*`/`playback.*` call will succeed. How to sign in is said in `auth/prompt` (§10). |

`network` is the one capability that is assumed when absent, so sources
that predate it keep their Connection setting.

The front should treat an absent/omitted nested object as "capability not
declared, do not attempt" (defensive default), but conformant sources are
expected to always emit the full shape above.

---

## 6. Shared data types

### Track
```jsonc
{
  "id": "51672522",
  "title": "Victory",
  "artists": [{"id": "719143", "name": "Aurolab"}],
  "album": {"id": "7224367", "title": "Victory", "coverUrl": "https://..."},   // optional
  "durationMs": 391200,
  "coverUrl": "https://...",     // optional, falls back to album cover if absent
  "liked": false,                 // optional, omitted if the source doesn't track like-state
  "disliked": false,              // optional (1.3+), omitted if the source doesn't track dislike-state
  "explicit": false,               // optional
  "webUrl": "https://music.yandex.ru/album/7224367/track/51672522"  // optional, added in 1.1 (§12);
                                    // a browsable page for this track. Absent when the source has no
                                    // such page (e.g. local-folder tracks). No matching capability flag —
                                    // same precedent as coverUrl/liked/explicit: front just checks presence.
  "codec": "flac",                 // optional (1.15+), lowercase short codec name, as in StreamDescriptor (§6)
  "bitrateKbps": 905,              // optional (1.15+), the audio's bitrate in kbit/s
  "deletable": true,               // optional (1.22+): catalog.deleteTracks can delete it (§7.11)
  "location": "/home/me/Music/Aurolab/Victory.flac",  // optional (1.23+): where it's kept
  "video": true                    // optional (2.5+): a video, not a recording the service releases
                                    // (a YouTube upload); a front marks it and lists it after the songs
}
```

`codec` and `bitrateKbps` are what a source already knows of the track's
audio without streaming it — a local file's. A stream's own values
(StreamDescriptor, below) take over once it is resolved. Left out when the
source doesn't know them.

`location` (1.23+) says where a source that keeps the music itself has the
track: a file's full path, or, for an item of the host's media library
(§7.10), its path on the device. It is text for the user to read — a front
shows it among the track's details and never opens or parses it. Left out
for a track that's only on a service.

### Playlist
```jsonc
{
  "id": "3",
  "title": "My Playlist",
  "description": "...",           // optional
  "coverUrl": "https://...",      // optional
  "trackCount": 42,
  "kind": "playlist",              // one of "playlist" | "liked" | "radioStation" | "album" | "artistTracks" (2.3+)
  "editable": true,                // optional (1.3+): the user's own playlist — tracks can be added/removed (§7.6)
  "featured": true,                // optional (1.6+): worth showing at the source's top level by default
  "deletable": true,               // optional (1.22+): catalog.deletePlaylist deletes it and its tracks (§7.11)
  "parentId": "2",                 // optional (1.21+): listed inside that playlist
  "sizeBytes": 356515840,          // optional (1.24+): how much its tracks' files take
  "coverIcon": "saved",            // optional (1.25+): a glyph over the generated cover
  "artists": [{"id": "719143", "name": "Aurolab"}],   // optional (2.3+): an album's
  "largeCoverUrl": "https://...",  // optional (2.4+): the same picture, for a whole screen
  "year": 2019,                    // optional (2.3+): when the album came out
  "releaseType": "album",          // optional (2.3+): "album" | "single" | "compilation"
  "links": [{"title": "Wikipedia", "url": "https://...", "kind": "wikipedia"}],   // optional (2.7+): an album's
  "offer": {                       // optional (1.26+): a question asked before it's opened
    "question": "Show all the music on this device, or only what you keep in CloudMus?",
    "accept": {"label": "All of it", "values": {"deviceMusic": true}},
    "decline": {"label": "Only mine", "values": {"deviceMusic": false}}
  }
}
```
`kind: "radioStation"` playlists (e.g. My Wave) have no fixed track
list — `catalog.listTracks` is not valid for them, `trackCount` is `0`
("not applicable"), and a front only offers play/skip-forward/
skip-back/stop for them (via `catalog.startRadio`, passing the playlist's
`id` as `seed`), never a browsable list. `kind: "liked"` playlists are
fetched via `catalog.listLiked`, not `catalog.listTracks` — their `id` is
not a valid `playlistId`. Any `kind` may carry `description`/`coverUrl`;
a front is expected to show them uniformly (e.g. a cover/description
banner) regardless of kind.

`featured` (1.6+) is the source's suggestion for which entries a front
shows up front — e.g. My Wave, Liked Tracks, a daily personal playlist —
when it has more to offer than fits comfortably (a dozen personal mixes,
recommended stations). It is only a default: which entries a front puts at
the top level is the user's choice (favorites), kept by the front. A front
talking to a source that marks nothing `featured` (e.g. one older than 1.6)
treats every `liked` and `radioStation` entry as featured.

`parentId` (1.21+) puts a playlist inside another one from the same list, as
a folder inside a folder: a music folder's albums inside its artists, say.
The parent comes before its children in the list. A playlist with children
still has tracks of its own — typically everything under it — and plays
like any other. A front shows the children under their parent (a tree, or a
list on the parent's page); its top level is the playlists with no
`parentId`. One that doesn't know `parentId` shows the list flat. A
`parentId` the list doesn't have is treated as absent.

`sizeBytes` (1.24+) is how much a source that keeps the music itself has in
the playlist's files — a music folder with everything under it. A front
shows it beside `trackCount`; absent, it shows the count alone.

`coverIcon` (1.25+) is for a playlist that stands for a kind of thing and has
no picture of its own. A front that has no `coverUrl` to show generates a
coloured cover from the title; with `coverIcon` it draws the named glyph over
it. The names: `wave` (a station that learns), `saved` (what the app
downloaded), `device` (the music kept on the device), `folder` (a folder
with folders inside), `album` (a folder of tracks only), `removable` (2.6+, a
USB drive or a card). A front draws the glyph from its own set and ignores a
name it doesn't know; `coverUrl`, when present, wins.

`offer` (1.26+) is for a playlist that only has something in it once the
user has made a choice the source can't make for them — Local Folder's Device
music and Wave, before the user has said whether to show the music other apps
put on the device. When the user opens or plays such a playlist, a front asks
`question` with two answers, `accept.label` and `decline.label`, and sends
`settings.update` (§7.7) with the picked answer's `values`; it opens nothing,
and lists the source's playlists anew. Closing the question without an
answer changes nothing. The source drops `offer` once it has the answer,
and may drop the playlist with it. The values are the source's own settings,
so the user can change them later where the source's settings are. A front
that can't ask — a car's media browser — leaves such a playlist out; one that
doesn't know `offer` opens it as any other.

`kind: "album"` and `kind: "artistTracks"` (2.3+, an artist's popular tracks,
titled with their name)
are never in `catalog.listPlaylists`: a front comes to them from a track or an
artist. They are listed with `catalog.listTracks` and play like a regular
playlist, but can't be a favorite, and a front that restores one on its next
run goes by what it saved of it.

`links` (2.7+) are where else to read about an album, of the same shape as an
artist's (`ArtistDetails`, below). A source that has them, or a `description`,
only once the album is opened sends them in the `playlist` of
`catalog.listTracks`' result. A `description` is plain text; one taken from
Wikipedia keeps naming its source and license, its address being among the
`links`.

### ArtistDetails (2.3+)
```jsonc
{
  "id": "719143",
  "name": "Aurolab",
  "coverUrl": "https://...",       // optional: a photo
  "largeCoverUrl": "https://...",  // optional (2.4+): the same photo, for a whole screen
  "description": "...",            // optional: plain text
  "genres": ["Electronic"],        // optional, to read
  "countries": ["Norway"],         // optional, to read
  "listeners": "29.1M",            // optional, to read as it is
  "webUrl": "https://music.yandex.ru/artist/719143",   // optional: their page at the service
  "links": [{"title": "Wikipedia", "url": "https://...", "kind": "wikipedia"}],
  "albums": [Playlist, ...],       // kind: "album", the latest first
  "similar": [{"id": "719144", "name": "...", "coverUrl": "https://..."}],
  "popular": Playlist              // optional, kind: "artistTracks"
}
```
A link's `kind` is `official` (the artist's own site), `wikipedia`, `social` or
`other`. A source gives what its service tells and looks nothing up elsewhere;
a front shows only what is there, and opens `http` and `https` links alone.

### PlaybackState
```jsonc
{
  "state": "playing",              // one of "idle" | "playing" | "paused" | "buffering" | "stopped"
  "trackId": "51672522",           // optional, absent when state is "idle"
  "positionMs": 12345,             // optional
  "durationMs": 391200,            // optional
  "liked": false                    // optional
}
```
Only emitted by `selfPlayback` sources via `state/changed` (§8) — a
`providesStream` source's playback state is owned and tracked entirely by
the front's own playback engine and never needs to be pushed back.

### StreamDescriptor
```jsonc
{
  "kind": "url",
  "url": "https://api.music.yandex.net/get-mp3/...",
  "mimeType": "audio/mpeg",
  "headers": {"User-Agent": "..."},  // optional, extra HTTP headers the front must send when fetching
  "codec": "mp3",                    // optional (1.15+), lowercase short codec name: "mp3", "aac", "opus", ...
  "bitrateKbps": 320,                // optional (1.15+), the stream's bitrate in kbit/s
  "maxConnections": 4                // optional (1.17+), how many ranges of `url` the front may fetch at once
}
```
`kind` is a discriminator left open for future stream types (e.g. a local
file path) without breaking existing consumers; `"url"` is the only defined
value in v1.

`codec` and `bitrateKbps` say what the source picked among the variants it
has of the track (§7.2), for a front to show the listener; both are plain
information, playback never depends on them. A source leaves out what it
doesn't know — a front shows only what is there.

`maxConnections` (1.17+) is how many HTTP range requests for `url` the
source's service puts up with at once. A front that downloads the stream
may split it into ranges and fetch up to that many in parallel — worth it
where the service holds each connection to a slow pace. Absent means 1: one
request at a time. The listener may override it in the front's settings; a
front never goes above what it caps itself.

---

## 7. Methods (front → source requests)

### 7.1 Catalog / browse

| Method | Params | Result | Requires capability |
|---|---|---|---|
| `catalog.listPlaylists` | `{}` | `{"playlists": [Playlist, ...]}` | `browse.playlists \|\| browse.likedTracks \|\| browse.radio` |
| `catalog.listTracks` | `{"playlistId": string, "cursor"?: string}` | `{"tracks": [Track, ...], "nextCursor"?: string, "playlist"?: Playlist}` | `browse.playlists` (`browse.albums` for an album) |
| `catalog.getArtist` | `{"artistId": string}` | `ArtistDetails` | `browse.artists` |
| `catalog.listSaved` | `{}` | `{"artists": [{"id", "name", "coverUrl"?}, ...], "albums": [Playlist, ...]}` | `browse.savedArtists \|\| browse.savedAlbums` |
| `catalog.search` | `{"query": string}` | `{"artists": [SavedArtist, ...], "albums": [Playlist, ...], "tracks": [Track, ...]}` | `browse.search` |
| `catalog.setSaved` | `{"kind": "artist" \| "album", "id": string, "saved": bool}` | `{}` | `browse.savedArtists` for an artist, `browse.savedAlbums` for an album |
| `catalog.listLiked` | `{"cursor"?: string}` | `{"tracks": [Track, ...], "nextCursor"?: string}` | `browse.likedTracks` |
| `catalog.startRadio` | `{"seed"?: string, "recentTrackIds"?: [string], "recentTracks"?: [RecentTrack]}` | `{"stationId": string, "initialTracks": [Track, ...]}` | `browse.radio` |

`catalog.listPlaylists` is the single source of truth for everything a
front shows as a "playlist" under a source, including the source's built-in
special playlists: a source advertising `browse.radio` includes one or
more `kind: "radioStation"` entries (e.g. Yandex Music's My Wave and its
recommended stations, YouTube Music's personal mixes), and a source
advertising `browse.likedTracks` includes one `kind: "liked"` entry, both
alongside any real `kind: "playlist"` entries. A front therefore calls
`catalog.listPlaylists` whenever any of the three `browse.*` capabilities
above is true, not only `browse.playlists`.

- Recommended client-side timeout: **20 seconds** (longer than the ~5s
  default for other browse/auth calls — some backends fan this out into
  several chained upstream requests, e.g. youtube-music's ytmusicapi
  wrapper does three sequential calls per `listPlaylists`, the last one a
  scan of the home feed for the account's personal mixes).
- `catalog.listTracks` and `catalog.listLiked`: recommended client-side
  timeout **60 seconds** — a long playlist may come from the service page by
  page (youtube-music: 100 tracks at a time), and the first `listTracks` of a large local-folder
  playlist reads music tags for every file, and on a slow fresh Windows
  install that alone can cross a ~5s budget (it used to surface as a
  spurious "request timed out", same fix as the listPlaylists bump above;
  see `protocol-changelog.md` 1.9).

With `browse.albums` (2.3+) a track's `album.id` is a `playlistId` for
`catalog.listTracks`, in one namespace with the source's playlists. All a front
knows of the album is what the track says, so the result carries `playlist`:
the album in full, with `kind: "album"`. The `id` of an artist's `albums` and
`popular` (`catalog.getArtist`) is listed the same way. An unknown id fails
with `1300`. An empty `id` of an artist or an album means there's nowhere to go.

`catalog.listSaved` (2.4+) lists what the user saved at the service, the latest
first, and `catalog.setSaved` saves an artist or an album there or takes it back;
asking for what already is so is no error, so a front may send it late (§7.4,
"Sent late"). For a kind the source has no capability for, a front keeps the
user's own list.

`catalog.search` (2.5+) returns the service's first page for each of artists,
albums, and tracks, best match first. A `SavedArtist` has the same fields as
an artist in `catalog.listSaved`. Use result IDs as regular track, artist,
and album IDs, including in `catalog.getArtist` for an artist and
`catalog.listTracks` for an album (whose `kind` is `"album"`). A result with
no matches has three empty lists. A source that finds videos next to songs
returns them in `tracks` after the songs, each marked `video`. A front never sends a blank query, and a
source returns three empty lists if it receives one. There is no paging in
2.5. The recommended client-side timeout is **20 seconds**.

`cursor` is an **opaque string** — the front only ever passes back exactly
what it last received in `nextCursor`; it has no structure a front is
allowed to depend on. Absence of `nextCursor` in a result means "no more
pages."

`catalog.startRadio`'s `seed` is source-defined (e.g. a genre id, or absent
for a generic personal station like Yandex's "My Wave" / `user:onyourwave`).
After the initial call, the front calls `feedback.trackStarted` /
`feedback.trackFinished` / `feedback.skip` (§7.4) as the station plays, and
the source pushes more tracks proactively via `radio/tracksAdded` (§8) —
there is no `catalog.getMoreRadioTracks` pull method; a source decides when
to top up the queue.

A station tends to come back to the same tracks, and only knows what it
has served since it was started. A front that keeps a history of what was
played passes `recentTrackIds` (1.14+) to `catalog.startRadio`: this
source's tracks it played lately, the latest first, as many as it wants
kept apart from a repeat. The source leaves them out of `initialTracks`
and of every `radio/tracksAdded` of that station while it has others to
serve; when it has none, it serves the ones played longest ago first. A
track the station is seeded with is served all the same.

The same song often comes in several versions with ids of their own — the
original and a sped up or slowed one, a music video and its audio track.
Along with the ids, such a front passes `recentTracks` (1.18+): the same
tracks in the same order as `{"id": string, "title": string, "artists":
[string]}` (artist names). A source may then treat another version of a
recent track as recent too, and, within a station, not serve another
version of a track it has played — matched by artist and title with the
version stripped. Where a version ends and a different song begins (a
remix, a live recording) is the source's call.

By default the front appends a `radio/tracksAdded` batch to its queue. A
source whose upstream recomputes the upcoming sequence in reaction to
feedback may set `replaceUpcoming: true` when that's what the user asked
for — e.g. Yandex's My Wave does it on a skip ("not this"), but after a
track played to the end it leaves the queue alone and only appends once it
runs low. With the flag, the batch replaces every
queued track after the one currently playing (or starting), so the queue
stays "already played + the station's current recommendations" rather
than growing by a full batch per track. Tracks the user queued explicitly
(Play Next / Add to Queue) are kept, and incoming tracks already in the
played part of the queue are dropped by the front.

A skip is the user rejecting the track that plays, and nothing else: the
front sends `feedback.skip` for Next on the playing track (and so for a
dislike that moves on from it), **not** when the user picks another track
of the queue — ahead or behind — or goes back to the previous one. Those
leave the queue as it is. The source learns where the queue stands from
the `feedback.trackStarted` of the track picked: everything it had queued
up to that track counts as passed, and when a jump ahead leaves little
queued after it, the source appends more right then (a `radio/tracksAdded`
without `replaceUpcoming`) rather than waiting for the track to end.

How much is left is the front's to say: the queue is its own, and it
differs from what the source has sent — the front keeps tracks it has
already downloaded when the rest is replaced, drops the ones it already
has, and may be playing tracks of an earlier run of the station. So
`feedback.trackStarted` and `feedback.trackFinished` carry `queuedAfter`
(1.13+), the number of tracks queued after that track, and a source that
gets it tops the queue up by that number rather than by its own count of
what it sent. Tracks of an appended batch that are already queued after
the playing one are dropped by the front.

### 7.2 Playback — `providesStream` sources

| Method | Params | Result |
|---|---|---|
| `playback.play` | `{"trackId": string}` | `{"accepted": true}` (fast ack — see §11.1 for the async resolution flow) |
| `playback.resolveStream` | `{"trackId": string}` | `{"stream": StreamDescriptor}` (1.8+, only with `playback.resolveStream`) |
| `playback.cancel` | `{"requestId": number}` | *(no response required; fire-and-forget notification-style call is also acceptable, but implemented as a request for symmetry — front does not wait on its result)* |

The front never sends `playback.pause/resume/seek/setVolume/next/previous`
to a `providesStream` source — those are handled entirely locally by the
front's own playback engine once it has a `StreamDescriptor`.
`playback.resolveStream` performs only stream resolution: it must not change
playback state, emit `track/streamReady`, or report a track as started. The
front may call it while another track plays, and may discard its result if
the queue changes. Like every request (§3), this potentially slow one
must not hold up the others. The front still uses
`playback.play` with sources that do not declare this optional capability.
`playback.cancel` may also name an in-flight `playback.resolveStream` request;
the source then stops resolution on a best-effort basis.

### 7.3 Playback — `selfPlayback` sources

| Method | Params | Result |
|---|---|---|
| `playback.play` | `{"trackId": string}` | `{"accepted": true}` |
| `playback.pause` | `{}` | `{}` |
| `playback.resume` | `{}` | `{}` |
| `playback.next` | `{}` | `{}` |
| `playback.previous` | `{}` | `{}` |
| `playback.seek` | `{"positionMs": number}` | `{}` |
| `playback.setVolume` | `{"volume": number}` (0–100) | `{}` |

Only send the methods whose corresponding `capabilities.playback.controls.*`
flag is `true` (§5); e.g. don't send `playback.seek` to a source that
declared `controls.seek: false`. All state resulting from these calls is
reflected back via `state/changed` (§8), not via each method's result —
results here are just acks.

### 7.4 Feedback

| Method | Params | Requires capability |
|---|---|---|
| `feedback.like` | `{"trackId": string}` | `feedback.like` |
| `feedback.dislike` | `{"trackId": string}` | `feedback.dislike` |
| `feedback.unlike` | `{"trackId": string}` | `feedback.like` |
| `feedback.undislike` | `{"trackId": string}` | `feedback.dislike` |
| `feedback.trackStarted` | `{"trackId": string, "queuedAfter"?: number}` | `browse.radio` (radio attribution; `queuedAfter`: §7.1) |
| `feedback.trackFinished` | `{"trackId": string, "playedMs": number, "queuedAfter"?: number, "playedAt"?: string, "deferred"?: bool}` | `browse.radio` |
| `feedback.skip` | `{"trackId": string, "playedMs": number, "playedAt"?: string, "deferred"?: bool}` | `feedback.skip` or `browse.radio` |
| `feedback.played` | `{"trackId": string, "playedMs": number, "playedAt": string, "deferred"?: bool}` | `feedback.played` (1.19+) |

All return `{}` on success. `trackStarted`/`trackFinished`/`skip` exist
specifically to let a radio/wave-style source adapt its recommendations —
send them whenever `browse.radio` is the active capability, independent of
whether `feedback.skip` itself is separately declared.

`unlike`/`undislike` reverse a previous `like`/`dislike` (reuse the same
capability flag — a source that can like can un-like). Liking/disliking a
track is exclusive: a successful `like` clears any prior dislike and vice
versa (both shipped sources enforce this server-side), so a front should
mirror that locally rather than showing both states lit up at once.

`feedback.played` (1.19+) reports a track played outside a radio — played to
its end, or for long enough to count (the front decides; CloudMus goes by
30 seconds or half the track). `playedAt` is when it started (ISO-8601 UTC).
The source passes it on to the service's listening history where the service
has one; where it has none, the source declares no `feedback.played`.

**Sent late (1.19+).** With no network, a front may keep these calls and send
them once the source can reach its service again (§7.9), in the order they
were made. `like`/`unlike`/`dislike`/`undislike` and the playlist edits of
§7.6 are sent as they are: they set a state, so sending one late, or twice,
does no harm. `trackFinished`, `skip` and `played` come with `deferred: true`
and the `playedAt` of the play. A deferred event counts for the service's
history and taste (the station's or the account's), but it belongs to a
session that may be long gone: the source changes nothing queued for it —
no `radio/tracksAdded`, no `replaceUpcoming` — and it may drop one that its
service has no use for. A front never defers `trackStarted`: it only says
where the listener is now. A deferred call that fails with a non-retryable
error (§9) is dropped.

### 7.6 Editing playlists

| Method | Params | Result | Requires capability |
|---|---|---|---|
| `catalog.getTrackPlaylists` | `{"trackId": string}` | `{"playlistIds": [string, ...]}` | `browse.editPlaylists` |
| `catalog.addToPlaylist` | `{"playlistId": string, "trackId": string}` | `{"trackCount": number}` | `browse.editPlaylists` |
| `catalog.removeFromPlaylist` | `{"playlistId": string, "trackId": string}` | `{"trackCount": number}` | `browse.editPlaylists` |

- Only playlists the source marked `editable: true` (the user's own) are
  valid targets; `liked` and `radioStation` playlists never are (liking is
  §7.4's job).
- `getTrackPlaylists` answers "which of my editable playlists contain this
  track" in one call, so a front can show membership checkboxes without
  fetching every playlist itself; a source may cache playlist contents to
  answer it, keeping the cache in step with its own add/remove calls.
- `addToPlaylist` appends the track; `removeFromPlaylist` removes its first
  occurrence. Both return the playlist's new `trackCount`.

### 7.5 Download

| Method | Params | Result | Requires capability |
|---|---|---|---|
| `catalog.downloadTrack` | `{"trackId": string, "destDir": string, "downloadId"?: string}` | `{"path": string}` | `download` |
| `catalog.cancelDownload` | `{"downloadId": string}` | `{}` | `downloadControl` (1.7+) |

- `destDir` is an absolute path to an existing directory, supplied by the
  front (e.g. the user's current working directory, or a configured music
  folder).
- The source resolves the track's stream itself, downloads it, writes
  appropriate file tags, and returns the **absolute path of the saved
  file** in `path`.
- This is a plain, synchronous-style request/response — unlike
  `playback.play`, it is not subject to the `track/streamReady` /
  `requestId` correlation flow in §11.1, since it's a one-shot user action
  outside the playback queue.
- Recommended client-side timeout: **60 seconds** (longer than the ~5s
  default for browse/auth calls — this is a file transfer, not a metadata
  fetch).
- To download an entire playlist, the front calls `catalog.downloadTrack`
  once per track; there is no `catalog.downloadPlaylist` method.
- If a source's capability declares `"download": false`, the front must not
  call this method; a source receiving it anyway without the capability
  should reply with a capability error (code `1100`, see §9).

**Progress and cancelling (1.7+, capability `downloadControl`).** The front
may name a download with a `downloadId` of its choosing (unique among its
downloads in flight on that source). A source declaring `downloadControl`
then:

- sends `download/progress` notifications
  `{"downloadId": string, "receivedBytes": integer, "totalBytes"?: integer}`
  while the file transfers — `totalBytes` omitted while unknown — no more
  often than a few times a second;
- accepts `catalog.cancelDownload` `{"downloadId": string}`: it stops that
  download, removes what it had written of the file, replies `{}`, and
  the `catalog.downloadTrack` call fails with code `1410` ("download
  cancelled"). Cancelling a download that already finished, or an unknown
  `downloadId`, is not an error — it replies `{}` and does nothing.

Since progress shows the download is alive, a front may give a named
download a much longer timeout than the 60 seconds above. A source without
`downloadControl` ignores `downloadId`.

**Saving from the stream (1.12+, capability `downloadFromStream`).** A
source that returns a `StreamDescriptor` for `playback.resolveStream` and
declares `downloadFromStream` lets the front save a track itself: it
downloads the stream the same way it does for playback (or takes it from its
playback cache when it is already there), names the file after the track's
title and artists, and writes the tags and cover from the `Track` it has.
The source takes no part and needs no `catalog.downloadTrack`; what is
saved is the stream it resolves, so its audio quality is the one set for
listening. A source without `downloadFromStream` is saved from by
`catalog.downloadTrack`, as above — if it declares `download`.

### 7.7 Settings

| Method | Params | Result | Requires capability |
|---|---|---|---|
| `settings.describe` | `{}` | `SettingsDescription` (below) | `settings` |
| `settings.update` | `{"values": {key: value, ...}}` | `{}` | `settings` |

A source's own options (stream quality, a library folder, API
credentials, ...) are described by the source itself, so a front can
build a settings form for any source without knowing it. The values live
with the source — typically next to its auth token — not with the front;
every front shares them.

```jsonc
{
  "groups": [
    {"id": "playback", "title": "Playback"}      // description optional
  ],
  "fields": [
    {
      "key": "streamQuality",
      "group": "playback",                        // optional
      "label": "Stream quality",
      "description": "Applies from the next track.",  // optional
      "type": "enum",
      "default": "best",
      "value": "high",
      "options": [
        {"value": "best", "label": "Best available"},
        {"value": "high", "label": "Up to 192 kbps"}
      ]
    }
  ]
}
```

- `groups` are listed in display order; `fields` in display order within
  their group. A field without `group` goes into an untitled group shown
  before the titled ones.
- `type` decides both the control and the JSON type of `default`/`value`:

  | `type` | Value | Extra fields |
  |---|---|---|
  | `boolean` | boolean | — |
  | `integer` | integer | `min`, `max` (optional) |
  | `string` | string | `placeholder` (optional) |
  | `secret` | string | `isSet`, `placeholder` (optional) |
  | `enum` | string, one of `options[].value` | `options` (required) |
  | `path` | string, an absolute path or `""` | `pathKind`: `"directory"` or `"file"`; `fileExtensions` (optional, 2.6+): the files to offer, `["m3u", "m3u8"]`; `placeholder` (optional) |

- A `secret`'s `value` is always `""`: it never leaves the source.
  `isSet` says whether one is stored. A front sends a secret in
  `settings.update` only when the user typed a new one; `""` clears it.
- `restartRequired: true` marks a setting the source only picks up at its
  next start. After a successful `settings.update` touching one, the front
  restarts the source (`shutdown`, then spawn and `initialize` again).
  Everything else takes effect as soon as `settings.update` returns.
- `settings.update` carries only the keys being changed and is
  all-or-nothing: the source validates every value first, and on any bad
  one saves nothing and replies `-32602` (invalid params) with
  `data: {"key": <the offending key>, "message": <for the user>}`, which a
  front shows next to that field. An unknown key is an error too.
- Labels, descriptions and option labels are for display, in the language
  in effect (§7.8; English by default). `source.name` is a brand name and
  is not translated.

### 7.8 Localization

| Method | Params | Result | Requires capability |
|---|---|---|---|
| `localization.setLanguage` | `{"locale": "ru"}` | `{"locale": "ru", "description"?: string}` | `localization` |

Switches the language of the source's user-facing strings without a
restart; the front sends the same value in `initialize` at startup. The
result names the language actually in effect: the closest match among
`capabilities.localization.locales` (`pt-BR` falls back to `pt`), else
`"en"`. An unsupported locale is not an error.

What follows the language: `source.description`, settings labels and
validation messages (§7.7), error messages (§9), the text of an
`auth/prompt` and titles the source makes up itself (such as the
"Liked" playlist). Titles that come from the service (track, album and
playlist names) are not translated. The source emits no notification on a
switch; the front re-reads what it displays (`settings.describe`,
`catalog.listPlaylists`). `source.description` is otherwise only sent
in `initialize`, so the result carries it again (`description`, optional)
in the new language.

### 7.9 Connection state (1.19+)

| Method | Params | Result | Requires capability |
|---|---|---|---|
| `connection.check` | `{}` | `{"state": "online" \| "offline", "detail"?: string}` | `connectionCheck` |

Whether the source can reach its service now. The source makes one light
request to the service (a status endpoint, or the front page, through the
source's proxy, §4.3), with a short timeout (about 5 seconds) so that the
answer comes within the method's 10. `"offline"` is an answer, not an
error: it covers no network, a DNS failure, a refused or timed-out
connection, and a service that answers with a server error. `detail` says
which, for a tooltip; it is not shown otherwise. An expired session is not
`"offline"` — that is §10's business — and the check never starts a sign-in.

Besides the check, a source declaring `connectionCheck` sends
`connection/changed` (§8) whenever what it sees changes: a request or a
background task of its own (a radio top-up, say) failing for lack of a
network makes it `"offline"`; a check or a request reaching the service
again makes it `"online"`. Only changes are sent, not every failure.

The front decides how often to check. CloudMus checks every networked
source every 30 seconds while the system says there is a network, at once
before playing a track that is not downloaded from a source it has as
offline, and on demand (a click on its offline indicator); it does not check
at all while the system says there is no network. Without `connectionCheck`
a front falls back to retrying a `catalog.listPlaylists`.

### 7.10 The host's media library (1.20+)

| Method | Params | Result | Requires capability |
|---|---|---|---|
| `media.setLibrary` | `{"path": string, "revision": number}` | `{}` | `hostMedia` |

Some platforms keep an index of the audio on the device, and an app may only
reach most of it through that index (Android's MediaStore and its
`content://` URIs). A source can't link against the platform, so the front
hands the index over. `path` names a JSON file in the shape of
`protocol/schema/media_library.yaml`:

- `scope`: `"own"`, only what this app saved, or `"all"`, the rest of the
  device's audio too.
- `folders`: the app's own folders, `{"id", "path"}`, which the source may
  read as ordinary files.
- `items`: one per track, `{"id", "uri", "title", "artist"?, "album"?,
  "durationMs"?, "mimeType"?, "path"?, "relativePath"?, "size"?,
  "modified"?, "own"?, "codec"?, "bitrateKbps"?, "coverUrl"?}`. An item's
  `id` stays the same while it exists. Its `uri` is what the source gives
  back as a `StreamDescriptor` `url`: the front knows how to open it.
- `volumes` (2.6+, optional): the removable volumes plugged in now — a USB
  drive, a memory card — `{"id", "title", "path", "mount", "writable"?}`,
  which the source may read as ordinary files under `path`. Only ones the app
  can read are there, whatever `scope` says. `id` is the volume's own (its
  file system's UUID) and stays the same each time it's plugged in, on any
  mount point: a source builds its playlist and track ids on it, so that what
  the front keeps by id, the favorites among them, is there again with the
  volume. `mount` is new each time it's plugged in: files may have changed
  meanwhile, so the source reads the volume anew. A volume that is unplugged
  leaves the list; the source then closes what it has open on it and lists it
  no more. `writable`: files on it can be deleted; absent, they can't.

The front writes the file anew and calls `media.setLibrary` with a higher
`revision` each time the library changes: first between `initialize` and
the source's first `catalog.listPlaylists`, then whenever it changes. After
a later call the front lists the source again. The source reads the file
when it needs it; it doesn't keep `path` from one run to the next.

The source says how much it wants with `media/wanted` (§8): `{"scope":
"own" | "all"}`, right after its `initialize` answer and whenever that
changes (a setting of its own, say). For `"all"` the front may have to ask
the user's permission first. Until it has it, the library's `scope` stays
`"own"`, and a source shows nothing beyond what that covers.

### 7.11 Deleting (1.22+)

| Method | Params | Result | Requires capability |
|---|---|---|---|
| `catalog.deleteTracks` | `{"trackIds": [string, ...]}` | `Deletion` | `browse.delete` |
| `catalog.deletePlaylist` | `{"playlistId": string}` | `Deletion` | `browse.delete` |

For a source that keeps the music itself, such as files: a track marked
`deletable` is deleted from where it's kept, not only from a list.
`catalog.deletePlaylist` deletes a `deletable` playlist with every track in
it — a folder with everything under it; a folder a deletion leaves empty
goes too. A playlist that isn't `deletable` fails with `1300`.

`Deletion` (`protocol/schema/deletion.yaml`) is `{"deleted": [trackId,
...], "host": [{"trackId", "uri"}, ...], "failed": [{"trackId",
"message"}, ...]}`. `host` lists the items of the host's media library
(§7.10) among them: the source can't delete those, so the front does, by
their `uri` — asking the user first where the platform wants that, for
another app's files — and then sends the library anew. `failed` says why a
track wasn't deleted, for the user. The front asks the user before it calls
either method; a deletion can't be undone.

---

## 8. Notifications (source → front, unsolicited)

| Notification | Params | Emitted by |
|---|---|---|
| `state/changed` | `PlaybackState` (§6) | `selfPlayback` sources, whenever play/pause/seek/volume/track changes |
| `track/streamReady` | `{"requestId": number, "trackId": string, "stream": StreamDescriptor}` | `providesStream` sources, asynchronously after `playback.play` |
| `radio/tracksAdded` | `{"stationId": string, "tracks": [Track, ...], "replaceUpcoming"?: bool}` | Any source with `browse.radio`, proactively as it tops up the queue (§7.1 for `replaceUpcoming`) |
| `download/progress` | `{"downloadId": string, "receivedBytes": number, "totalBytes"?: number}` | Sources with `downloadControl` (1.7+), while a named download transfers (§7.5) |
| `connection/changed` | `{"state": "online" \| "offline", "detail"?: string}` | Sources with `connectionCheck` (1.19+), when they notice their service go away or come back (§7.9) |
| `media/wanted` | `{"scope": "own" \| "all"}` | Sources with `hostMedia` (1.20+), after `initialize` and when it changes (§7.10) |
| `auth/prompt` | `{"methods": [AuthMethod, ...]}`, see §10 | Sources with `auth.required: true`, while signing in |
| `auth/statusChanged` | `{"status": "authenticated"} \| {"status": "error", "message": string}` | Any source, on auth state transitions |
| `error` | `{"code": number, "message": string, "data"?: object}` | Any source, for non-fatal issues worth surfacing in the UI (e.g. "track unavailable, skipping") |

### 8.1 `track/streamReady` and the `requestId` correlation

`playback.play`'s JSON-RPC `id` is echoed back inside this notification's
params as `requestId` (a notification has no `id` of its own per JSON-RPC
2.0, but nothing prevents its `params` from carrying an application-level
value equal to a prior request's `id` — this is exactly that). See §11.1 for
the full race-condition rationale and handling; in short, the front only
acts on a `track/streamReady` whose `requestId` matches the most recent
`playback.play` it issued and discards any other.

---

## 9. Error codes

Standard JSON-RPC 2.0 codes (`-32700` parse error, `-32600` invalid request,
`-32601` method not found, `-32602` invalid params, `-32603` internal error)
apply as usual and stay in the reserved `-32768..-32000` range.

Application-specific errors use a disjoint **positive** range:

| Range | Meaning |
|---|---|
| 1000–1099 | Auth errors (not authenticated, session expired, flow failed) |
| 1100–1199 | Capability errors (method called without the declaring capability) |
| 1200–1299 | Upstream/network errors (backend unreachable, rate-limited, timed out) |
| 1300–1399 | Resource errors (track/playlist/station not found) |
| 1400–1499 | State errors (e.g. `playback.seek` with nothing loaded); `1410`: a download was cancelled (§7.5, 1.7+) |

All application errors include:
```json
{"code": 1300, "message": "Track not found", "data": {"retryable": false, "detail": "id=51672522"}}
```
`data.retryable` tells the front whether it's reasonable to automatically
retry (e.g. a `1200` network blip) versus surface immediately and stop (e.g.
`1300` not found).

### 9.1 A track that will not play (1.16+)

When a source cannot produce the stream of a track — in the response of
`playback.play`/`playback.resolveStream`, or in an `error` notification
(§8) after `playback.play` was accepted — `data` may also carry:

- `trackId` — the track the error is about. An `error` notification has no
  `requestId`, so this is how the front ties it to the track it started.
- `reason` — why:
  - `"unavailable"` (with `1300`): the track cannot be played at all — it
    was removed, is blocked in the user's region, and so on. Retrying will
    not help.
  - `"offline"` (with `1200`): the source cannot reach its service —
    there is no network. The track itself may well be fine.

The same `data.reason: "offline"` with `1200` can come in the Error Response
to any request a source can't serve without its service (`catalog.*`,
`playback.play`). The front keeps what it has of the source (its playlists),
and asks again once there may be a network.

A front reacts without a retry loop of its own: for `unavailable` it tells
the user and moves on to the next track; for `offline` it tells the user
and moves on to the next track it can play without the network (one it has
cached), and stops when there is none; for `blocked` it stops on that track,
shows `message`, and asks that source for no more streams on its own (no
preloading, no further tracks of a download) until the user asks to play or
save something again, or the source restarts. A source that leaves `reason`
out is treated as before: the front may retry once or twice, then stops.

---

## 10. Signing in

A source says **which ways** it can be signed in to, its preferred one
first; the front takes the first it is able to carry out, or offers the user
those it can with one preselected, and returns the raw outcome, which the
source makes sense of. A front needs no knowledge of any particular source.

- `auth.getStatus` (request) → `{"status": "unauthenticated"|"pending"|"authenticated"|"error", "detail"?: string}`
- `auth.start` (request, `{}`) → `{}` ack; the source begins signing in
- `auth.submit` (request) → `{}` ack; hands the source the outcome of a
  `browser` or `form` method (§10.2, §10.3)
- `auth.cancel` (request, `{}`) → `{}` ack
- `auth.logout` (request, `{}`) → `{}` ack; clears the source's stored session

The front calls `auth.getStatus` right after `initialize` when
`auth.required` is true. If not authenticated, it calls `auth.start` and
waits for `auth/prompt` / `auth/statusChanged` notifications. Either way of
submitting is answered by `auth/statusChanged`:
`{"status": "authenticated"}` or `{"status": "error", "message": "..."}`.

`{"status": "expired"}` (2.2+) is how a sign-in nobody finished ends — a
`code` that ran out: the last `auth/prompt` no longer holds, and it isn't an
error to tell the user about. The front calls `auth.start` again once the
user comes to sign in, not by itself in the background.

`auth/prompt` carries `methods`, the source's preferred one first:

```json
{"methods": [
  {"kind": "browser", "url": "https://...", "cookieUrls": ["https://music.example.com"],
   "doneCookies": ["session"], "freshSession": true},
  {"kind": "form", "message": "Paste the <b>request headers</b> below.",
   "fields": [{"name": "headers", "secret": false, "multiline": true}]}
]}
```

A later `auth/prompt` replaces the earlier one (a new code, say). A front
skips a method whose `kind` it doesn't know or can't carry out — one with no
built-in browser skips `browser` — so a source that must work with every
front lists a `code` or `form` method too.

Any method may carry an optional `message`: what the user has to do, in the
source's own words — a front can't know that a form's field expects, say,
headers copied from a browser. It may use a minimal HTML subset:
`<a href="https://...">`, `<b>`, `<i>`, `<code>`, `<br>`. A front renders
those (links open in the user's browser) and shows anything else as plain
text; without a `message` it uses its own generic wording.

### 10.1 `code`: enter a code on a web page

For a device flow (OAuth's device authorization, e.g. Yandex's).

| Field | Type | Meaning |
|---|---|---|
| `url` | string | The page where the code is entered, on any device. |
| `code` | string | The code to enter. |
| `expiresInSec` | integer | How long the code stays good. |

```
--> auth.start {}
<-- {} (ack)
<-- auth/prompt {"methods":[{"kind":"code","url":"https://oauth.yandex.ru/...","code":"ABCD-1234","expiresInSec":600}]}
      (front displays url + code to the user; user completes this out-of-band, in any browser)
<-- auth/statusChanged {"status":"authenticated"}
```

Nothing is submitted: the source notices by itself.

### 10.2 `browser`: sign in in a built-in browser

The front opens `url` in a browser of its own, waits for the sign-in to
finish, and returns what the browser ended up with. This covers both a
service whose session is a set of cookies and an OAuth redirect.

| Field | Type | Meaning |
|---|---|---|
| `url` | string | Where to start. `https`. |
| `cookieUrls` | string[] | Addresses whose cookies the source wants back; at least one. |
| `doneCookies` | string[] | Optional. Signed in once a page has finished loading and `cookieUrls[0]` has all of these cookies. |
| `doneUrlPrefix` | string | Optional. Signed in once the browser is about to open an address starting with this; the address is not loaded, so it may be one nothing serves. |
| `freshSession` | bool | Optional. Start with no cookies, so the source gets a session of its own rather than one the browser goes on using. |

At least one of `doneCookies` and `doneUrlPrefix` is present; with both,
whichever happens first. The front then submits:

```json
{"browser": {
  "finalUrl": "https://music.example.com/",
  "userAgent": "Mozilla/5.0 ...",
  "cookies": {"https://music.example.com": "session=...; other=..."}
}}
```

`cookies` maps each of `cookieUrls` to the `Cookie` header the browser would
send there (`""` when it has none). The front doesn't read or keep them.

The browser should connect as the source does (§4.3): the session may be tied
to the address it was made from, and the page may only be reachable that way.
It may be on another device than the source: the mobile front can have a phone
carry out a head unit's `browser` method and send the outcome back
(`docs/android.md`). A source can't tell, and needn't.

### 10.3 `form`: fields to fill in

The front draws a generic form from `fields` and submits their values.

| Field | Type | Meaning |
|---|---|---|
| `fields[].name` | string | The key the value is submitted under. |
| `fields[].label` | string | Optional. Shown with the input; `name` is a key, not a caption. |
| `fields[].secret` | bool | Mask the input. |
| `fields[].multiline` | bool | Optional. The value is long pasted text (a browser's raw request headers, say): a multi-line box suits it. A single-line input still carries it. |

```
--> auth.start {}
<-- {} (ack)
<-- auth/prompt {"methods":[{"kind":"form","fields":[
      {"name":"username","secret":false},{"name":"password","secret":true}]}]}
--> auth.submit {"form":{"username":"...","password":"..."}}
<-- {} (ack)
<-- auth/statusChanged {"status":"authenticated"}         // or {"status":"error","message":"..."}
```

`auth.submit` carries exactly one of `form` and `browser`.

Credentials/tokens are stored inside each source's own private config
directory. The front only passes along what the user typed or the built-in
browser ended up with, and never stores it.

---

## 11. Playback flow examples

### 11.1 `providesStream` source — play, with the race condition explained

```
--> playback.play {"trackId":"51672522"}      id=42
<-- {"accepted":true}                          id=42
... (source resolves the stream asynchronously, e.g. an HTTP round-trip) ...
<-- track/streamReady {"requestId":42,"trackId":"51672522","stream":{"kind":"url","url":"https://...","mimeType":"audio/mpeg"}}
      (front's playback engine now hands this URL to its local mpv instance and starts playing)
```

**Why the ack is separated from stream resolution:** blocking the RPC
response on a network round-trip would stall the front's event loop (or at
minimum add needless latency to something that should feel instant, like
pressing "next"). Instead, `playback.play` acks immediately and the actual
stream shows up later as a notification.

**The race this creates, and how it's resolved:** if the user presses "next"
twice quickly, two `playback.play` calls go out (ids `42` then `43`) before
either resolves. Their `track/streamReady` notifications can arrive in
either order. The front's playback engine keeps a single
`latestRequestId` variable, overwritten by every `playback.play` call it
issues. When a `track/streamReady` arrives, the engine **only acts on it if
its `requestId` equals `latestRequestId`** — otherwise it's silently
discarded, regardless of arrival order. Whenever a `playback.play` is
superseded before resolving, the front also sends a fire-and-forget
`playback.cancel {"requestId": <superseded id>}` so the source can drop the
now-pointless in-flight work. A ~10 second client-side timeout applies to
any pending `playback.play`; on timeout the front discards the correlation
entry and surfaces an error to the user.

### 11.2 `selfPlayback` source — play and transport control

```
--> playback.play {"trackId":"radio-track-9"}   id=10
<-- {"accepted":true}                            id=10
<-- state/changed {"state":"playing","trackId":"radio-track-9","positionMs":0,"durationMs":180000}
... time passes, source pushes periodic updates or updates on every transition ...
<-- state/changed {"state":"playing","trackId":"radio-track-9","positionMs":15000,"durationMs":180000}
--> playback.setVolume {"volume":80}             id=11    (only if capabilities.playback.controls.volume)
<-- {}                                            id=11
<-- state/changed {"state":"playing","trackId":"radio-track-9","positionMs":15200,"durationMs":180000}
```

---

## 12. Versioning

`protocolVersion` is a `"MAJOR.MINOR"` string. A front refuses to use a
source whose major version doesn't match what it supports (see §4.1) — no
subset/partial negotiation in v1. Additive, backward-compatible changes
(new optional fields, new notification types, new optional methods) bump
MINOR; anything that changes the meaning of an existing field or removes
something bumps MAJOR. Changes are tracked in `docs/protocol-changelog.md`.

---

## 13. Known gaps / reserved-but-unspecified (not implemented in v1)

- `catalog.resolveUrl` (resolving a pasted service URL/ID directly) is not
  part of the protocol; if a source wants this, it's exposed only through
  that source's own standalone debug CLI, outside RPC.
- `auth/prompt`'s `doneUrlPrefix` (§10.2) is not used by any source yet —
  treat as provisional until a real implementation exercises it.

---

## Appendix: full example session (NDJSON)

```ndjson
{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2.0","front":{"name":"cloudmus-tui","version":"0.1.0"}}}
{"jsonrpc":"2.0","id":1,"result":{"protocolVersion":"2.0","source":{"id":"yandex-music","name":"Yandex Music","version":"0.1.0"},"capabilities":{"playback":{"providesStream":true,"selfPlayback":false,"controls":{"pause":false,"seek":false,"volume":false}},"browse":{"playlists":true,"likedTracks":true,"radio":true,"search":false},"feedback":{"like":true,"dislike":true,"skip":true},"download":true,"auth":{"required":true}}}}
{"jsonrpc":"2.0","id":2,"method":"auth.getStatus","params":{}}
{"jsonrpc":"2.0","id":2,"result":{"status":"unauthenticated"}}
{"jsonrpc":"2.0","id":3,"method":"auth.start","params":{}}
{"jsonrpc":"2.0","id":3,"result":{}}
{"jsonrpc":"2.0","method":"auth/prompt","params":{"methods":[{"kind":"code","url":"https://oauth.yandex.ru/device","code":"WXYZ-9876","expiresInSec":600}]}}
{"jsonrpc":"2.0","method":"auth/statusChanged","params":{"status":"authenticated"}}
{"jsonrpc":"2.0","id":4,"method":"catalog.listPlaylists","params":{}}
{"jsonrpc":"2.0","id":4,"result":{"playlists":[{"id":"3","title":"Favorites","trackCount":42,"kind":"playlist"}]}}
{"jsonrpc":"2.0","id":5,"method":"catalog.listTracks","params":{"playlistId":"3"}}
{"jsonrpc":"2.0","id":5,"result":{"tracks":[{"id":"51672522","title":"Victory","artists":[{"id":"719143","name":"Aurolab"}],"durationMs":391200}]}}
{"jsonrpc":"2.0","id":6,"method":"playback.play","params":{"trackId":"51672522"}}
{"jsonrpc":"2.0","id":6,"result":{"accepted":true}}
{"jsonrpc":"2.0","method":"track/streamReady","params":{"requestId":6,"trackId":"51672522","stream":{"kind":"url","url":"https://api.music.yandex.net/get-mp3/...","mimeType":"audio/mpeg"}}}
{"jsonrpc":"2.0","id":7,"method":"catalog.downloadTrack","params":{"trackId":"51672522","destDir":"/home/vlad/Music"}}
{"jsonrpc":"2.0","id":7,"result":{"path":"/home/vlad/Music/Aurolab - Victory.mp3"}}
{"jsonrpc":"2.0","id":8,"method":"shutdown","params":{}}
{"jsonrpc":"2.0","id":8,"result":{}}
```
