# Release highlights

Animated slides shown in **What's New** and in the update dialog before a
release's notes. Both Qt fronts (desktop and mobile) show them; the TUI does
not. Each slide pairs a short title and description with a looping 360×360
Lottie animation rendered in software by ThorVG (`Lottie::Animation` in
`core/src/Lottie/`). The first-launch introduction uses the same deck and
Lottie renderer, with its slides bundled in `core/resources/intro/`.

## Where they are shown

- **After an update**: once on the first launch after moving to a newer release
  (`WhatsNewDialog` on desktop, `WhatsNewPage` on mobile), showing slides for
  the releases since the last seen version (or the current minor series if none
  was recorded yet) with the release notes as the last page. A fresh install
  does not show What's New — it only remembers the running version so the
  launch stays with the introduction. If there are no slides, nothing opens
  automatically.
- **From the About page**: **What's New** (Overview tab) opens the current minor series up to the
  running version (`x.y.0`..`x.y.z`), showing slides followed by release notes,
  the notes alone when there are no slides, or `"Couldn't load what's new."` if
  neither is available.
- **In the update offer**: before downloading an update, `UpdateDialog` /
  `UpdatePage` show the slides for the offered releases ahead of their release
  notes (or the notes alone if no slides arrive).

On both fronts, What's New and the update offer never stack over each other:
whichever opens first finishes before the other is shown (`Ui::UpdateFlow` on
desktop, `Main.qml` on mobile).

## Who decides what

`Highlights::Feed` (`core/src/Highlights/Feed.h`) fetches and caches
`index.json` and the Lottie files, selects the `computer` or `phone` variant,
checks SHA-256 prefixes and Lottie limits, and returns `Highlights::Slide`
items. `Highlights::Rules` (`core/src/Highlights/Rules.h`) decides whether
startup ignores, remembers (`newInstall`), or fetches (`startupAction()`),
computes the release-version filters (`afterUpdateFilter()` for `(seen, current]`
or the current minor series, `minorSeriesFilter()` for the menu), and persists
`highlights/seenVersion` without ever moving it backwards (`rememberSeen()`).
`ViewModel::HighlightsScreen` drives What's New — fetching slides from `Feed`
and release notes from `UpdateChecker` in parallel, emitting `"shown"` /
`"seen"` for analytics, and recording `highlights/seenVersion` once content is
viewed or a complete fresh response confirms an update has no slides.
`ViewModel::UpdateScreen` asks `Feed` for the offered releases before emitting
`offered()`, attaches any loaded slides to the offer, and records
`"slides_seen"` along with `highlights/seenVersion` when the user reaches the
last page.

## Feed format

The default feed URL is `https://cloudmus.github.io/cloudmus/highlights/v1/index.json`, on this
repository's GitHub Pages (see "Publishing"):

```json
{
  "releases": [
    {
      "version": "0.9.0",
      "slides": [
        {
          "id": "queue-reorder",
          "seed": "CloudMus · Queue",
          "art": "0.9.0/queue-reorder-a1b2c3d4.json",
          "texts": {
            "en": {
              "title": "Your queue, your order",
              "text": "Drag a track in the list to where it should play.",
              "textPhone": "Hold a track by the grip at its right and drag it to where it should play."
            },
            "ru": {
              "title": "Очередь в вашем порядке",
              "text": "Перетащите трек в списке туда, где он должен прозвучать.",
              "textPhone": "Возьмите трек за ручку справа и перетащите туда, где он должен прозвучать."
            }
          }
        },
        {
          "id": "desktop-only-tip",
          "seed": "CloudMus · Desktop",
          "art": {
            "computer": "0.9.0/desktop-only-tip-computer-1234abcd.json"
          },
          "devices": ["computer"],
          "texts": {
            "en": { "title": "…", "text": "…" }
          }
        }
      ]
    }
  ]
}
```

Fields:

- `releases`: array of release entries, sorted descending by `version` at parse
  time. Entries whose `version` is invalid or a dev build are skipped.
- `version`: `"x.y.z"` release string.
- `slides`: ordered array of slide objects for that release.
- `id`: non-empty slide identifier.
- `seed`: optional string seeding the generated aura background (`MeshAura`).
- `art`: either a relative path string or an object keyed by `"computer"` /
  `"phone"`. Every path must match `^<x.y.z>/<id>-<hash8>.json$` (where
  `<hash8>` is 8 lowercase hex digits matching the SHA-256 prefix of the Lottie
  file), and is resolved relative to `index.json`.
- `devices`: optional array of `"computer"` / `"phone"`. If present and the
  current device is not listed, the slide is skipped.
- `texts`: map of language code to `{ "title", "text", "textPhone"? }`.
  `"en"` with non-empty `title` and `text` is required. On mobile
  (`Intro::Device::Phone`), `textPhone` replaces `text` when present and
  non-empty.

Limits and resilience:

- **Caps**: at most `8` slides returned per fetch (`Feed::kMaxSlides`), `4 s`
  total wait (`Feed::kWaitMs = 4000`, also used for release notes in
  `HighlightsScreen`), `1 MB` max `index.json` (`Feed::kMaxIndexBytes`),
  `512 KB` max per Lottie file (`Lottie::Animation::kMaxBytes`), and up to 5
  same-host HTTP/HTTPS redirects with no `https` → `http` downgrade.
- **No external resources**: `Lottie::Animation` validates every JSON before
  passing it to ThorVG — 360×360 at 60 fps, shape layers only (up to 32
  layers, 4096 shapes, depth 16), and `assets` / `markers` must be empty.
  External images, fonts, or network fetches are rejected.
- **Unknown fields**: ignored in `index.json` for forward compatibility;
  rejected inside Lottie JSON by `Lottie::Animation`.
- **Missing languages**: at runtime `Slide::title()` and `Slide::text()` fall
  back to `"en"` when the current language is missing. (At build time,
  `highlights/build.py` requires all 8 languages from
  `core/src/I18n/Languages.cpp`.)
- **No network or timeout**: `Feed` requests the network first. If `index.json`
  cannot be fetched or parsed within 4 s, it falls back to the cached
  `index.json` and already-cached verified Lottie files under
  `<CacheLocation>/cloudmus/highlights/` (`complete = false`). When a fresh
  index arrives, stale cached art files no longer named anywhere in it are
  deleted. If a picture download fails or times out, only the leading ready
  slides up to the first unfinished one are returned (`complete = false`), so
  `showAfterUpdate()` does not mark the version as seen until a complete
  response succeeds.

## Adding a slide

Create a release folder under `highlights/<x.y.z>/` with `texts.json`
(containing all 8 languages) and one `<slide_id>.py` scene script per slide,
then build and inspect `preview.html`:

```bash
python highlights/build.py --out dist/highlights --preview
```

See [`highlights/README.md`](../highlights/README.md) for the scene helpers,
`texts.json` schema, and validation rules.

## Publishing

`.github/workflows/pages.yml` builds the slides of every release and publishes
them on GitHub Pages, beside the update check's `releases.json`, on each push to
`develop` that changes them and after each release. Nothing built is committed.
So a release's slides are up before its tag, and a slide or a translation can be
corrected after the release with a commit to `develop`. The app shows a
release's slides only to those who have it or are offered it; anything else that
reads the index has to leave out the releases that aren't out yet itself.

What is in `highlights/<x.y.z>/` when that version is released is shown: take a
slide out if its feature didn't make it.

The address is built into the released apps, and `Feed` follows redirects only
within the same host: these Pages must keep it, with no custom domain.

## Trying unpublished slides

Build the bundle locally (`python highlights/build.py --out /tmp/hl`) and serve
that directory over HTTP (for example `python -m http.server` inside it).

- **Desktop**: pass `--highlights-feed=<url>` to point `Highlights::Feed` at
  your `index.json`. Pair with `--update-from=<x.y.z>` to pretend an older or
  target version is running (enables startup checks on dev builds too) and
  `--update-feed=<url>` for a test `releases.json`.
- **Android**: put the URLs in
  `Android/data/app.cloudmus.mobile/files/update-feed.txt` (line 3 is
  `CLOUDMUS_HIGHLIGHTS_FEED`), as described in
  [`docs/android.md`](android.md#updates). On Linux debug builds of the mobile
  front, set `CLOUDMUS_HIGHLIGHTS_FEED`, `CLOUDMUS_UPDATE_FEED`, and
  `CLOUDMUS_UPDATE_FROM` in the environment.

## Keep it cheap

ThorVG renders every frame on the CPU (`SwCanvas`), so frame cost scales with
the **area painted**, not just shape count: large gradients and translucent
layers stacked over one another dominate render time.

Measured on a Pixel 7's slow Cortex-A55 core (close to a car head unit's
CPU), an 870 px square frame normally takes `8–20 ms`. In the web-remote
slide, two translucent radial glows over two phones' screens took `50 ms` per
frame; replacing the background with a single opaque linear gradient
(`app.aura()` in `highlights/lib/app.py`) dropped it to `20 ms`.

The mobile front (`fronts/mobile/src/Ui/LottieArt.cpp`) therefore renders off
the interface thread on `QThreadPool` — one frame at a time, dropping
intermediate ticks while busy so scrolling and UI animations stay smooth —
and tracks the fastest of every 4 frames. Whenever that still exceeds `12 ms`
(`kSlowMs`), it scales the render resolution down (`maxPixels_`, floored at
`320 px`) and lets the GPU stretch the texture.
