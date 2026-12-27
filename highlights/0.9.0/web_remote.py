"""Another phone reads the QR code, gets a page with the player, and changes the track."""

import random

from lib import app
from lib.lottie import Group, Scene, keys
from lib.parts import tap_ripple

SEED = "CloudMus · Remote"

DURATION = 8000
SCAN, LINKED, TAP1, TAP2, OUT = 900, 2100, 3400, 5100, 6900
TRACKS = (1, 4, 3)


def _qr(g: Group, cx: float, cy: float, side: float) -> None:
    """Something like a QR code; it leads nowhere."""
    g.rect(cx - side / 2, cy - side / 2, side, side, radius=side * 0.08, fill="#FFFFFF")
    cells = 15
    unit = side * 0.86 / cells
    left, top = cx - side * 0.43, cy - side * 0.43
    ink = app.SURFACE0
    for ex, ey in ((0, 0), (cells - 5, 0), (0, cells - 5)):
        x, y = left + ex * unit, top + ey * unit
        g.rect(x + unit / 2, y + unit / 2, 4 * unit, 4 * unit, radius=unit, stroke=ink, width=unit)
        g.rect(x + 1.75 * unit, y + 1.75 * unit, 1.5 * unit, 1.5 * unit, radius=unit * 0.4, fill=app.ACCENT)
    # The same at every build.
    rng = random.Random(9)
    for row in range(cells):
        run = 0
        for col in range(cells + 1):
            corner = (row < 6 and (col < 6 or col >= cells - 6)) or (row >= cells - 6 and col < 6)
            if col < cells and not corner and rng.random() < 0.5:
                run += 1
            elif run:
                g.rect(left + (col - run) * unit, top + row * unit, run * unit, unit, radius=unit * 0.3, fill=ink)
                run = 0


def _between(start: int, end: int, fade: int = 260):
    """Shown from ``start`` to ``end``."""
    return keys((0, 0), (start, 0), (start + fade, 1), (end, 1), (end + fade, 0), (DURATION, 0))


def _each_track(s: Scene, delay: int, draw, x, y: float) -> None:
    """``draw(group, track)``, its origin at ``x``, ``y``, for the tracks one after another, as the taps change them."""
    marks = (LINKED, TAP1 + delay, TAP2 + delay, OUT)
    for i, track in enumerate(TRACKS):
        # The next one comes over the last, which goes only once it's covered.
        end = marks[i + 1] + (0 if i == 2 else 300)
        draw(s.layer(opacity=_between(marks[i], end)).group(x=x, y=y), track)


def _guest(s: Scene, x: float, y: float, w: float, h: float) -> None:
    """The guest's phone: its camera, then the page."""
    slide = keys((0, x + 34), (250, x + 34), (SCAN, x, "out_cubic"), (OUT + 200, x), (OUT + 800, x + 34, "in_cubic"), (DURATION, x + 34))
    there = keys((0, 0), (250, 0), (SCAN - 150, 1), (OUT + 200, 1), (OUT + 650, 0), (DURATION, 0))
    g = s.layer(opacity=there).group(x=slide, y=y)
    app.phone(g, w, h, "#2A2522")
    look = g.group(opacity=keys((0, 1), (LINKED - 100, 1), (LINKED + 150, 0), (OUT + 850, 0), (OUT + 1000, 1), (DURATION, 1)))
    side = w * 0.62
    _qr(look, 0, 0, side * 0.72)
    for turn in (0, 90, 180, 270):
        look.group(rotation=turn).polyline(
            [(-side / 2, -side / 2 + 13), (-side / 2, -side / 2), (-side / 2 + 13, -side / 2)], stroke="#FFFFFF", width=2.5)
    scan = keys((0, -side * 0.38), (SCAN, -side * 0.38), (SCAN + 550, side * 0.38, "in_out_sine"),
                (LINKED, -side * 0.38, "in_out_sine"), (DURATION, -side * 0.38))
    look.rect(-side * 0.46, scan, side * 0.92, 2.5, radius=1.2, fill=app.ACCENT)

    side = w * 0.72

    def page(to: Group, track: int) -> None:
        app.aura(to, -w / 2 + 4, -h / 2 + 4, w - 8, h - 8, track, w * 0.13 - 4)
        app.cover(to, -side / 2, -h * 0.36, side, track, 9)

    _each_track(s, 0, page, slide, y)
    still = s.layer(opacity=_between(LINKED, OUT)).group(x=slide, y=y)
    still.rect(-side / 2, h * 0.09, side * 0.8, 6, radius=3, fill="#FFFFFF")
    still.rect(-side / 2, h * 0.09 + 11, side * 0.5, 5, radius=2.5, fill=("#FFFFFF", 0.6))
    app.seek(still, -side / 2, h * 0.225, side, 0.4)
    cy = h * 0.345
    app.controls(still, 0, cy, 28, w * 0.29)
    app.phone_status(s.layer(opacity=there).group(x=slide, y=y), w, h)
    over = s.layer()
    tx, ty = x + w * 0.29, y + cy
    for at in (TAP1, TAP2):
        tap_ripple(over, tx, ty, at, 48)
    hand = s.layer(opacity=keys((0, 0), (TAP1 - 800, 0), (TAP1 - 550, 1), (TAP2 + 500, 1), (TAP2 + 800, 0), (DURATION, 0)))
    app.hand(hand,
             keys((0, tx + 26), (TAP1 - 800, tx + 26), (TAP1 - 100, tx, "in_out_cubic"), (TAP1 + 250, tx), (TAP1 + 800, tx + 12, "in_out_cubic"),
                  (TAP2 - 400, tx + 12), (TAP2 - 50, tx, "in_out_cubic"), (TAP2 + 250, tx), (TAP2 + 800, tx + 26, "in_out_cubic"), (DURATION, tx + 26)),
             keys((0, ty + 14), (TAP1 - 800, ty + 14), (TAP1 - 100, ty, "in_out_cubic"), (TAP1 + 250, ty), (TAP1 + 800, ty + 8, "in_out_cubic"),
                  (TAP2 - 400, ty + 8), (TAP2 - 50, ty, "in_out_cubic"), (TAP2 + 250, ty), (TAP2 + 800, ty + 14, "in_out_cubic"), (DURATION, ty + 14)),
             0.72)


def _code(g: Group, cx: float, cy: float, side: float) -> None:
    _qr(g.group(x=cx, y=cy, opacity=keys((0, 1), (LINKED, 1), (LINKED + 260, 0), (OUT + 500, 0), (OUT + 800, 1), (DURATION, 1))), 0, 0, side)


def computer() -> Scene:
    s = Scene(DURATION)
    g = s.layer().group(x=-6, y=-16)
    app.window(g)
    # The code is on the settings' page; the hero comes in its place.
    left, w = -app.WINDOW_W / 2 + 0.6, app.LIST_X + app.WINDOW_W / 2
    g.rect(left, app.LIST_Y, w, app.LIST_H, fill=app.SURFACE0)
    _code(g, left + w / 2, app.LIST_Y + app.LIST_H / 2, 112)
    # A moment after the tap: the word has to get there.
    _each_track(s, 220, app.hero, -6, -16)
    g = s.layer().group(x=-6, y=-16)
    app.list_header(g)
    for i, track in enumerate((1, 4, 3, 5, 6)):
        app.row(g, app.LIST_X, app.LIST_Y + 24 + i * 32, app.LIST_W, 32, track)

    def lit(to: Group, track: int) -> None:
        i = TRACKS.index(track)
        # The rows under it are as they were.
        to.rect(app.LIST_X, app.LIST_Y + 24 + i * 32, app.LIST_W, 32, fill=app.SURFACE1)
        app.row(to, app.LIST_X, app.LIST_Y + 24 + i * 32, app.LIST_W, 32, track, current=True)

    _each_track(s, 220, lit, -6, -16)
    _guest(s, 94, -2, 112, 224)
    return s


def phone() -> Scene:
    s = Scene(DURATION)
    w, h = 172, 336
    g = s.layer().group(x=-86, y=-6)
    app.phone(g, w, h)
    side = 132
    _code(g, 0, -42, side)

    def player(to: Group, track: int) -> None:
        app.aura(to, -w / 2 + 4, -h / 2 + 4, w - 8, h - 8, track, w * 0.13 - 4)
        app.cover(to, -side / 2, -42 - side / 2, side, track, 11)

    _each_track(s, 220, player, -86, -6)
    still = s.layer(opacity=_between(LINKED, OUT)).group(x=-86, y=-6)
    still.rect(-side / 2, 44, 96, 8, radius=4, fill="#FFFFFF")
    still.rect(-side / 2, 59, 58, 6, radius=3, fill=("#FFFFFF", 0.6))
    app.seek(still, -side / 2, 84, side, 0.4)
    app.controls(still, 0, 118, 42, 48)
    app.phone_status(s.layer().group(x=-86, y=-6), w, h)
    _guest(s, 84, -12, 124, 246)
    return s
