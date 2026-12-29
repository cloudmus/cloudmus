# Protocol changelog

Tracks changes to the CloudMus front/backend JSON-RPC protocol
(`docs/protocol.md`). See that document §12 for versioning rules: MINOR bumps
are additive/backward-compatible, MAJOR bumps change or remove existing
meaning.

## 2.7 — an album's links

- New optional `links` of `Playlist` (§6), for `kind: "album"`: where else to
  read about it, of the same shape as an artist's.

## 2.6 — removable volumes

- New optional `volumes` of the host's media library (§7.10): the USB drives
  and cards plugged in, for a source to read as files. A volume's `id` stays
  the same each time it's plugged in; its `mount` is new.
- New optional `fileExtensions` of a `path` setting (§7.7): the files to offer.
- New `coverIcon` name `removable` (§6).

## 2.5 — catalog search

- New `catalog.search` (§7.1, capability `browse.search`): the first page of
  matching artists, albums, and tracks, best match first.
- New optional `video` of `Track` (§6): a video, not a release of the service.

## 2.4 — saved artists and albums

- New `catalog.listSaved` and `catalog.setSaved` (§7.1, capabilities
  `browse.savedArtists`, `browse.savedAlbums`): the artists and albums the user
  saved at the service.
- New optional `largeCoverUrl` of `Playlist` and `ArtistDetails` (§6).

## 2.3 — artists and albums

- New `catalog.getArtist` (§7.1, capability `browse.artists`): an artist's
  photo, description, links, albums, similar artists and popular tracks, as
  `ArtistDetails` (§6).
- With `browse.albums`, `catalog.listTracks` lists an album by a track's
  `album.id`, and its result may carry the `playlist` itself.
- New `Playlist.kind`s `album` and `artistTracks`, never in
  `catalog.listPlaylists`; new optional `artists`, `year`, `releaseType`.

## 2.2 — a sign-in that ran out

- `auth/statusChanged` may say `"status": "expired"` (§10): the code wasn't
  confirmed in time. Yandex Music sends it instead of an error; a front
  asks for a new code when the user next comes to sign in.
- No wire change: the recommended client-side timeout for
  `catalog.listTracks`/`catalog.listLiked` is 60s instead of 30s. YouTube
  Music now loads playlists whole, 100 tracks at a time.

## 2.1 — a connection the service refuses

- New `data.reason: "blocked"` (§9.1), with `1201` and `retryable: false`:
  the service refuses to serve this connection, so every track would fail
  alike. A front stops there and stops asking for streams on its own; an
  older one treats it as an error without a reason. YouTube Music sends it
  when YouTube asks to verify that the listener is human.

## 2.0 — ways to sign in

- **Breaking**: `capabilities.auth.flow` is gone; `auth` is just
  `{"required": bool}`. `auth/prompt` is now `{"methods": [AuthMethod, ...]}`
  (§10), the source's preferred method first, and a front takes the first it
  can carry out. `code` replaces `deviceCode`, `form` replaces
  `usernamePassword` (fields may carry a `label`), and `message` moved onto
  each method.
- **Breaking**: `auth.submit` takes `{"form": {...}}` or
  `{"browser": {...}}` instead of `{"fields": {...}}`.
- New method `browser` (§10.2): sign in in a front's built-in browser, which
  returns the cookies and the final address. It replaces the reserved,
  never used `oauthRedirect`. YouTube Music offers it first, so signing in
  on a phone no longer means copying request headers by hand.

## 1.26 — a question before a playlist opens

- **Additive, backward-compatible**: optional `Playlist.offer` (§6): a
  question a front asks when the user opens the playlist, whose two answers
  each name the `settings.update` values they set. Local Folder offers it on
  Android for the Wave and Device music until the user has said whether to
  show all the device's music or only their own; Device music is listed
  before that, empty, to be asked for. The setting stays in the source's
  settings, and `false` is now kept as an answer rather than dropped.

## 1.25 — an icon on a generated cover

- **Additive, backward-compatible**: optional `Playlist.coverIcon` (§6): a
  glyph a front draws over the coloured cover it generates when there's no
  `coverUrl`. Local Folder gives it for the Wave, Saved tracks and Device
  music, and for each folder: `folder` with folders inside, `album` without.

## 1.24 — a folder's size

- **Additive, backward-compatible**: optional `Playlist.sizeBytes` (§6): how
  much the playlist's files take. Local Folder gives it for each folder and
  for the host's media library, from the item's `size`.

## 1.23 — where a track is kept

- **Additive, backward-compatible**: optional `Track.location` (§6): a local
  track's path, shown among its details. Local Folder gives it for its
  files and for the host's media library items.

## 1.22 — deleting

- **Additive, backward-compatible**: optional capability `browse.delete`
  with `catalog.deleteTracks` and `catalog.deletePlaylist` (§7.11), and
  optional `deletable` on `Track` and `Playlist`: a source that keeps the
  music itself deletes tracks, or a folder with everything in it. Items of
  the host's media library come back for the front to delete.

## 1.21 — playlists inside playlists

- **Additive, backward-compatible**: optional `Playlist.parentId` (§6): a
  playlist listed inside another, as a folder inside a folder. Local
  Folder lists all its music first, then each folder with everything under
  it, a folder's subfolders inside it. A front that doesn't know the field
  shows the list flat.

## 1.20 — the host's media library

- **Additive, backward-compatible**: optional capability `hostMedia` with
  the request `media.setLibrary` → `{}` and the notification `media/wanted`
  (§7.10): the front hands a source the media library its platform keeps
  (Android's MediaStore), in a JSON file shaped as
  `protocol/schema/media_library.yaml`, and the source says whether it
  wants the whole device's audio or only what the app saved. Replaces the
  Android app's `CLOUDMUS_ANDROID_MUSIC_INDEX` variable, which only the
  Local Folder source read.

## 1.19 — connection state, and feedback sent late

- **Additive, backward-compatible**: optional capability `connectionCheck`
  with the request `connection.check` → `{"state": "online"|"offline",
  "detail"?}` and the notification `connection/changed` (§7.9): the source
  says whether it can reach its service, when asked and when it notices a
  change. A front without it falls back to retrying a
  `catalog.listPlaylists`.
- **Additive, backward-compatible**: optional `playedAt` and `deferred` on
  `feedback.trackFinished` and `feedback.skip` (§7.4): the event was kept
  while there was no network and is sent late. It counts for the service's
  history and taste, and changes nothing queued.
- **Additive, backward-compatible**: optional capability `feedback.played`
  with the request `feedback.played` (§7.4): a track played outside a radio,
  for the service's listening history.

## Offline in any response (no version change)

- **Additive, no wire change for older fronts** (§9.1): a failed request can
  carry `data.reason: "offline"` with `1200`, as `error` notifications about
  a track could. A front that doesn't look at it sees an ordinary error.

## Requests handled concurrently (no version change)

- **Clarified, no wire change** (§3): a source handles requests
  concurrently and answers them in any order, matched by `id`; a slow one
  must not hold up the others. A front that needs an order waits for a
  Response before sending the next request. Before, the shipped backends
  handled requests one at a time, and a playlist that took long to load
  held up a `playback.play` behind it past the front's timeout.

## 1.18 — versions of a song a radio should not repeat yet

- **Additive, backward-compatible**: optional param `recentTracks` of
  `catalog.startRadio` (§7.1) — the tracks of `recentTrackIds`, in the
  same order, with their title and artist names. A source may keep other
  versions of a recent track (sped up, slowed, its music video) from
  coming again too, and other versions of a track a station has played.
  A source that ignores it goes by the ids, as before.

## 1.17 — streams fetched over several connections

- **Additive, backward-compatible**: optional `maxConnections` of
  `StreamDescriptor` (§6) — how many range requests for the stream's URL
  the front may make at once. A front that downloads the track splits it
  into ranges and fetches that many in parallel, which speeds up a service
  that holds each connection to a slow pace. Absent means one at a time,
  as before.

## 1.16 — why a track will not play

- **Additive, backward-compatible**: optional `data.trackId` and
  `data.reason` (`"unavailable"` | `"offline"`) of an application error
  and of the `error` notification (§9.1). A front skips a track that is
  unavailable at once, and, with no network, goes on to the next cached
  track, instead of retrying the same one until it times out.

## 1.15 — what a track's audio is

- **Additive, backward-compatible**: optional fields `codec` (a lowercase
  short name — `mp3`, `aac`, `opus`) and `bitrateKbps` of
  `StreamDescriptor` and of `Track` (§6). A front shows them in a track's
  details: a source gives them with the track when it knows them before
  streaming (a local file), and the stream's own replace them once it is
  resolved. A source that leaves them out shows nothing there.

## 1.14 — tracks a radio should not repeat yet

- **Additive, backward-compatible**: optional param `recentTrackIds` of
  `catalog.startRadio` (§7.1) — the source's tracks the front played
  lately, the latest first. The source serves none of them from that
  station while it has others, and the ones played longest ago first when
  it has not. How many tracks keep a repeat away is the front's choice:
  the length of the list. Without the param a station avoids, as before,
  only what it has played since it was started.

## 1.13 — what a radio has left queued

- **Additive, backward-compatible**: optional param `queuedAfter` of
  `feedback.trackStarted` and `feedback.trackFinished` (§7.1, §7.4) — the
  number of tracks the front has queued after that track. A source tops a
  radio's queue up by it instead of by its own count of the tracks it
  sent, which the front's queue does not follow (downloaded tracks kept
  through a replacement, duplicates dropped, tracks of an earlier run):
  a station could take its queue for full and let it run out. Without the
  param a source counts as before.
- **Clarified, no wire change**: a front drops the tracks of an appended
  `radio/tracksAdded` batch that it already has queued after the playing
  one.

## 1.12 — saving a track from its stream

- **Additive, backward-compatible**: optional capability
  `downloadFromStream` (§5, §7.5). The front saves a track itself from the
  stream `playback.resolveStream` returns — downloading it as it does for
  playback, or taking it from its playback cache, and writing the file name,
  tags and cover — so a source needs no `catalog.downloadTrack` of its own
  and a track already played is saved at once. `catalog.downloadTrack`
  stays for sources that declare `download`.
- **Clarified, no wire change**: `feedback.skip` means the user rejected
  the playing track (Next, a dislike that moves on) — a front does not send
  it for picking another queued track or going back, so a radio's queue is
  only replaced when asked for. A source appends more tracks on the
  `feedback.trackStarted` of a track jumped ahead to, when little is left
  queued after it (§7.1).

## 1.11 — localization

- **Additive, backward-compatible**: optional `initialize` param `locale`,
  optional capability `localization` (`{locales: [...]}`) and method
  `localization.setLanguage` (§7.8). Sources answer user-facing strings
  (settings labels, error messages, auth prompts, self-made titles) in the
  selected language, English when unsupported. `setLanguage` answers with the
  source's description in that language too.

## 1.10 — sources without a network

- **Additive, backward-compatible**: optional capability `network` (§5),
  `true` when absent. A source declaring `false` (local-folder) has no
  Connection setting in the front, and its streams and covers are never
  routed through a proxy.

## 1.9 — recommended client-side timeouts (no wire change)

- **No wire change** (`protocolVersion` stays 1.8): bumped the *recommended
  client-side timeouts* for `catalog.listTracks`/`catalog.listLiked` to 30s
  and `settings.describe` to 20s (mirroring the 1.4-era `listPlaylists`
  bump). Rationale: the first `listTracks` against a large local-folder
  playlist reads music-file tags for every entry, and on a cold,
  AV-indexed Windows install — including the current Wine test rig — that
  can cross a 5s budget and surface as a spurious "request timed out" even
  though the backend answers fine once warm. Fronts MAY keep any shorter
  timeout of their own; the bump just raises the default guidance.

## 1.8 — resolving future streams

- **Additive, backward-compatible**: optional `playback.resolveStream`
  capability and method let a front obtain a `StreamDescriptor` for a future
  track without starting it, so it can preload audio while the current track
  continues. Sources without the capability keep the `playback.play` flow.

## 1.7 — download progress and cancelling

- **Additive, backward-compatible**: capability `downloadControl` (§5).
  `catalog.downloadTrack` takes an optional `downloadId`; a source with the
  capability reports `download/progress` (`receivedBytes`, `totalBytes`)
  for it and stops it on `catalog.cancelDownload`, failing the download
  with the new code `1410` (§7.5, §9). Sources without it ignore
  `downloadId`; fronts show those downloads without progress.

## 1.6 — several stations per source, `Playlist.featured`

- **Clarified**: `catalog.listPlaylists` may return more than one
  `kind: "radioStation"` entry (§7.1) — e.g. YouTube Music's personal mixes
  or Yandex Music's recommended stations next to My Wave. Each one starts
  with `catalog.startRadio` using its `id` as `seed`, as before.
- **Additive, backward-compatible**: `Playlist` gains an optional `featured`
  (§6) — the source's suggestion for what a front shows at the source's top
  level until the user chooses their own favorites. Without it a front
  features every `liked`/`radioStation` entry, as it effectively did before.

## 1.5 — `auth/prompt.message`

- **Additive, backward-compatible**: `auth/prompt` gains an optional
  `message` (§10) — the source's own instructions for the user, in a minimal
  HTML subset (`<a href>`, `<b>`, `<i>`, `<code>`, `<br>`). Fronts render it
  above the prompt; without it they keep their generic wording.

## Proxies through the environment (no version change)

- Documented (§4.3): the front may spawn a source with `HTTP_PROXY` /
  `HTTPS_PROXY` / `ALL_PROXY` (`http://` or `socks5h://`) and `NO_PROXY` set
  for a user-chosen per-source proxy, and the source must route all its
  traffic through them. No message changes; sources built on `requests` /
  `yt-dlp` already comply once they can speak SOCKS (`PySocks`).

## 1.4 — source settings

- **Additive, backward-compatible**: capability `settings` and the methods
  `settings.describe` / `settings.update` (§7.7). A source describes its own
  options — key, type (`boolean`/`integer`/`string`/`secret`/`enum`/`path`),
  label, description, default, current value, group — and a front builds
  the form from that alone. Values stay stored by the source. Sources and
  fronts without the capability are unaffected.

## 1.3 — `feedback.unlike` / `feedback.undislike`

- **Additive, backward-compatible**: two new methods, `feedback.unlike` and
  `feedback.undislike` (§7.4), reverse a previous `like`/`dislike` — same
  params shape as `feedback.like`/`feedback.dislike`, same required
  capability flags. A source that never declared `feedback.like`/`.dislike`
  is simply never sent these either.
- **Additive, backward-compatible**: `Track` gains an optional `disliked`
  field, the counterpart of `liked` — omitted when the source doesn't know
  (or doesn't track) dislike state. A source that does know should set
  `liked`/`disliked` on every track it returns, not just in `listLiked`.
- **Additive, backward-compatible**: playlist editing (§7.6) —
  `Playlist.editable`, capability `browse.editPlaylists`, and the methods
  `catalog.getTrackPlaylists`, `catalog.addToPlaylist`,
  `catalog.removeFromPlaylist`. Sources/fronts without them are unaffected.
- **Additive, backward-compatible**: `radio/tracksAdded` gains an optional
  `replaceUpcoming` flag (§7.1): the batch replaces the queue's unplayed
  tail instead of being appended. Absent means append, as before.

## 1.2 — `source.description`

- **Additive, backward-compatible**: `initialize`'s result gains an optional
  `source.description` field — a short human-readable description of the
  service/source (e.g. "Yandex Music streaming service"), for a front to
  display alongside the source's name. Absent when a source doesn't supply
  one. Same precedent as `Track.webUrl` below: a front just checks presence.

## 1.1 — schema-first protocol + `Track.webUrl`

- The protocol's data shapes and RPC surface are now schema-first: hand
  authored in `protocol/schema/*.yaml` (data types, JSON Schema draft-07,
  moved from `backends/py-rpc-common/schema/*.json`) and `protocol/methods.yaml`
  (methods/notifications/error ranges — the RPC surface itself, previously
  only prose). Python and C++ stubs are generated from these via
  `protocol/codegen/generate.py`; see `protocol/README.md`. No wire-format
  change from this move by itself.
- **Additive, backward-compatible**: `Track` gains an optional `webUrl`
  field — a browsable page for the track (e.g. a `music.yandex.ru` track
  page), when the source has one. Absent when a source has no such page
  (e.g. `local-folder`). No new capability flag, same precedent as
  `coverUrl`/`liked`/`explicit`: a front just checks presence.
- **Clarification, no version bump**: `Playlist.kind`'s `liked` and
  `radioStation` values (and the optional `description`/`coverUrl` fields)
  were part of the schema from the start but never actually produced or
  consumed — a front had to synthesize "My Wave"/"Liked Tracks" sidebar
  entries itself from capability flags instead of reading them from
  `catalog.listPlaylists`. §7.1 now documents that a source **must**
  include a `kind: radioStation`/`liked` entry in `catalog.listPlaylists`
  when it advertises the corresponding `browse.*` capability, and that a
  front should call `catalog.listPlaylists` based on any of
  `browse.playlists`/`browse.likedTracks`/`browse.radio`, not
  `browse.playlists` alone. No wire-format change — every field involved
  was already valid per the 1.0 schema, so this doesn't bump the version.

## 1.0 — initial version

Initial protocol design: NDJSON/JSON-RPC 2.0 transport, `initialize`
handshake with capability negotiation, catalog/playback/feedback/auth
namespaces, download capability, `track/streamReady` request/notification
correlation. See `docs/protocol.md` for the full spec.
