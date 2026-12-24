# cloudmus-backend-youtube-music

CloudMus backend for YouTube Music (package `cloudmus_backend_ytmusic`),
built on [`ytmusicapi`](https://ytmusicapi.readthedocs.io/) for the
catalog and library, and [`yt-dlp`](https://github.com/yt-dlp/yt-dlp) to
resolve stream URLs.

## What it supports

- Library, liked tracks, playlists (editable), like/dislike.
- Radio from any track, and the account's personal mixes (My Supermix,
  My Mix 1–7, Discover, Replay…) played like My Wave — see `radio.py`.
  Listened tracks are added to the account's YouTube history, which feeds
  its recommendations; there's no other radio feedback on YouTube's side.
- Streams (`providesStream`, with preloading), usually audio-only. The
  **Quality** setting caps the bitrate (best ≈130 kbps, or up to 70 / 50
  kbps to save traffic); Opus is preferred to AAC at the same tier.
  Saving a track is the front's job (`downloadFromStream`): it downloads
  the stream and writes the tags and cover itself.
- Catalog search (tracks, albums, artists).

## When YouTube asks "are you human"

YouTube may refuse streams to a connection ("Sign in to confirm you're not a
bot"). For 30 minutes after a guest sees this check, the backend asks for a
small progressive stream with both video and audio before trying ordinary
audio-only streams again. It tries the same fallback if every guest audio
attempt gets HTTP 403. These streams carry video data and use their own
bitrate, regardless of the **Quality** setting.

The backend keeps the last guest cookies that produced an accepted ordinary
stream. It can try a new visitor after HTTP 403 or an unavailable answer and
saves that visitor's cookies only after an ordinary stream passes the check.
The progressive guest clients keep their own cookies in memory.

If the fallback also fails after a bot check, the backend reports the track as
`blocked` (`docs/protocol.md` §9.1) and the front stops advancing through the
queue. A different **Connection** in the source settings can help.
**Settings → Get streams with your account** is off by default. When enabled,
yt-dlp uses the first signed-in browser account's cookies in memory. If that
audio stream gets HTTP 403 before yt-dlp's availability time, the backend
rechecks the same URL while YouTube makes it available. After a refusal, it
checks the same answer for a progressive stream, then tries the progressive
guest clients. YouTube may restrict or ban an account used for streams.

## JavaScript engine

yt-dlp solves YouTube's challenges with the scripts of `yt-dlp-ejs` run in a
JavaScript engine. Ordinary guest playback starts without the engine for a
quicker request and can use it when no audio stream is available or the URL
gets HTTP 403. Account streams and the progressive guest clients
(`web_music` and `web_embedded`) use the engine from the start. The packages
carry QuickJS-ng (`CLOUDMUS_JS_RUNTIME`, or `qjs` in the bundled
interpreter's scripts folder); from a checkout, `deno`, Node 22+ or QuickJS on
`PATH` is used. The newest few players that yt-dlp prepares are kept in
`yt-dlp/` under the [CloudMus cache directory](../../README.md#file-locations).

## Authentication

The session is a browser's cookies. The backend offers two ways to get them
(`docs/protocol.md` §10), in this order:

1. **`browser`** — Google's sign-in page in the front's built-in browser; the
   front returns the cookies. The mobile front does
   this, and the desktop one (on Linux, with WebKitGTK): press **Sign in**.
2. **`form`** — pasting request headers copied from a browser, for a front
   with no built-in browser (the TUI, a desktop without one).

Device-code OAuth isn't offered: it logs in fine, but every data call made
with its token fails with `HTTP 400` — a confirmed upstream break,
[sigma67/ytmusicapi#676](https://github.com/sigma67/ytmusicapi/issues/676).

### Pasting request headers

1. Open [music.youtube.com](https://music.youtube.com) in a private window,
   signed in to the Google account you want CloudMus to use.
2. Open DevTools (F12) → **Network** tab.
3. Click any request to `music.youtube.com` (reload the page if the list is
   empty).
4. Copy its request headers as raw text:
   - **Firefox**: right-click the request → *Copy Value* → *Copy Request
     Headers*.
   - **Chrome**: right-click the request → *Copy* → *Copy as cURL (bash)*.
     The pasted `curl` command is converted to headers automatically.
5. Close the window without signing out. In CloudMus, open YouTube Music's
   page in **Settings**, paste the copied text into the sign-in box and
   submit.

If the headers lack a `cookie` with `__Secure-3PAPISID` or an
`x-goog-authuser` header, the app says which one is missing — copy them
again from a request made while signed in, and retry.

The cookie can't be refreshed: once it expires (signing out elsewhere,
Google forcing re-auth), sign in again.

### Config files

The following files are in `backends/youtube-music/` under the
[CloudMus configuration directory](../../README.md#file-locations).

| File | Purpose |
|---|---|
| `browser_headers.json` | The signed-in session, written `chmod 0600`. Delete it (or sign out) to force re-authentication. |
| `config.json` | `"settings"`: what's chosen in **Settings** (stream quality, streams with the account). |

## Dependencies

- `ytmusicapi>=1.8,<2` — catalog and library, and the session headers.
- `yt-dlp` (pinned in `pyproject.toml`, bumped by hand) — stream URLs (`playback.py`).
- `yt-dlp-ejs` — at the version that yt-dlp expects (a test checks it). The
  Android bundle pins both too (`fronts/mobile/tools/bundle-python.sh`).
- `cloudmus-rpc-common` — shared transport (`backends/py-rpc-common`).

Tests and the conformance suite: see [`docs/development.md`](../../docs/development.md#tests).
