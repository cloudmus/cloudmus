# CloudMus Highlights Builder

This folder builds Lottie JSON animations (360×360, 60 fps, endless loop) and
release slide bundles for What's New (published on GitHub Pages, see
[`docs/highlights.md`](../docs/highlights.md)) and the CloudMus intro.

## Adding a release slide

Create `highlights/<x.y.z>/` with `texts.json` and one `<slide_id>.py` per
slide (replace dashes `-` in the slide ID with underscores `_` in the filename):

```
highlights/0.9.0/
  texts.json
  queue_reorder.py
```

### `texts.json`

```json
{
  "order": ["queue-reorder"],
  "slides": {
    "queue-reorder": {
      "en": {
        "title": "Reorder the queue",
        "text": "Drag tracks or move them with the keyboard.",
        "textPhone": "Drag tracks to reorder them."
      },
      "ru": { "title": "…", "text": "…" }
    }
  }
}
```

Rules checked at build time:
- Every language from `core/src/I18n/Languages.cpp` must be present; unknown
  codes are rejected.
- `title` (≤ 60 chars) and `text` / optional `textPhone` (≤ 240 chars) must be
  non-empty and contain no `<` or `>` markup characters.
- Every ID in `order` must have a matching `<slide_id>.py` and `slides` entry,
  and vice versa.

### Scene script (`<slide_id>.py`)

Define `SEED = "CloudMus · …"` and either:
- `scene() -> Scene` for one animation shared by desktop and mobile, or
- `computer() -> Scene` and/or `phone() -> Scene` for device-specific art.

Units are canvas pixels (360×360) with the origin `(0, 0)` at the canvas
centre and `y` pointing down. All times are in milliseconds. Shapes, groups, and
layers draw in painter's order (later calls draw on top).

```python
from lib import app
from lib.lottie import Scene
from lib.parts import floating

SEED = "CloudMus · Queue"

def scene() -> Scene:
    s = Scene(3200)
    window = s.layer().group(y=floating(4, 3200))
    app.window(window)
    app.hero(window, 0)
    for i in range(5):
        app.row(window, app.LIST_X, app.LIST_Y + 24 + i * 32, app.LIST_W, 32, i, current=i == 0)
    return s
```

Useful helpers:
- `lib.lottie`: `Scene`, `Group` (`group`, `rect`, `circle`, `arc`, `path`,
  `polyline`, `icon`), `keys((t_ms, val[, easing]), ..., jump=False)`,
  `loop(fn, period_ms, steps)`, `Linear`, `Radial`.
  Easings: `linear`, `in_out_sine`, `in_out_quad`, `in_out_cubic`, `out_cubic`,
  `in_cubic`, `out_back`, `hold`.
- `lib.app`: the app drawn simply, in its dark palette: `window`, `hero`,
  `list_header`, `phone`, `phone_status`, `phone_header`, `mini_player`, `row`,
  `cover`, `aura`, `controls`, `seek`, `source`, `source_row`, and `hand`, a
  pointing finger. Titles are
  bars: a picture has no words, they'd need translating.
- `lib.parts`: `ACCENT`, `WHITE`, `GLASS`, `GLASS_EDGE`, `glass_panel`, `badge`,
  `pointer`, `tap_ripple`, `floating`.
- `lib.svgpath`: `load_svg`, `parse_svg_path` (icons live in
  `core/resources/icons/symbols/<name>.svg`, plus `logo`, `cloud`,
  `yandex-music`, `youtube-music`, `local-folder`).

Each exported Lottie file must be at most 512 KB and loop cleanly (`state(0) ==
state(duration)` unless `jump=True` is passed to `keys`).

### Fading

Fade what comes and goes with its layer: `s.layer(opacity=keys(...))`. A
group's opacity goes to each of its shapes by itself, as Lottie has it, so
whatever they cover shows through them while it changes; a layer's is the
finished picture's. A group will do for shapes that don't overlap.

## Intro pictures

Place scripts in `highlights/intro/*.py` defining `scene()`, or `computer()` /
`phone()` (no `texts.json` or `SEED` needed). The words, resource paths and the
background's seeds are in `core/src/Intro/Slides.cpp`; a built file is named
`<slide_id>[-computer|-phone].json`.

The built JSON files in `core/resources/intro/` are committed to the repository
so that no build needs Python for them. After editing `highlights/intro/*.py`,
regenerate them with:

```bash
python3 highlights/build.py --intro-out core/resources/intro
```

## Building and previewing

```bash
python3 highlights/build.py --out dist/highlights --preview
python3 highlights/build.py --out dist/highlights --only 0.9.0
python3 highlights/build.py --intro-out core/resources/intro
```

`--preview` writes `preview.html` alongside `index.json` for local viewing via
`file://` (never deploy `preview.html`).

## Running tests

```bash
python3 -m pytest highlights/tests -q
```
