"""Another phone reads the QR code, gets a page with the player, and changes the track."""

import math
import random

from lib.lottie import Group, Scene, keys, loop
from lib.parts import ACCENT, WHITE, badge, cover, finger, phone_frame, tap_ripple, window_frame

SEED = "CloudMus · Remote"

DURATION = 8000
SCAN, LINKED, TAP1, TAP2, OUT = 900, 2100, 3400, 5100, 6900
DARK = ("#1D1620", 0.94)


def _qr(g: Group, cx: float, cy: float, side: float) -> None:
    """Something like a QR code; it leads nowhere."""
    g.rect(cx - side / 2, cy - side / 2, side, side, radius=side * 0.08, fill=WHITE)
    cells = 15
    unit = side * 0.86 / cells
    left, top = cx - side * 0.43, cy - side * 0.43
    ink = "#241B26"
    for ex, ey in ((0, 0), (cells - 5, 0), (0, cells - 5)):
        x, y = left + ex * unit, top + ey * unit
        g.rect(x + unit / 2, y + unit / 2, 4 * unit, 4 * unit, radius=unit, stroke=ink, width=unit)
        g.rect(x + 1.75 * unit, y + 1.75 * unit, 1.5 * unit, 1.5 * unit, radius=unit * 0.4, fill=ACCENT)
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


def _covers(g: Group, cx: float, cy: float, side: float, delay: int) -> None:
    """Three tracks one after another, as the taps change them."""
    marks = (LINKED, TAP1 + delay, TAP2 + delay, OUT)
    for i in range(3):
        # The next one comes over the last, which goes only once it's covered.
        end = marks[i + 1] + (0 if i == 2 else 300)
        c = g.group(x=cx, y=cy, opacity=_between(marks[i], end), scale=keys(
            (0, 0.8), (marks[i], 0.8), (marks[i] + 420, 1, "out_back"), (OUT + 400, 1), (OUT + 401, 0.8), (DURATION, 0.8)))
        cover(c, -side / 2, -side / 2, side, (1, 3, 2)[i], radius=side * 0.12)


def _bars(g: Group, cx: float, bottom: float, width: float, height: float) -> None:
    for i, (beats, start) in enumerate(((2, 0.0), (3, 0.3), (2, 0.6), (1, 0.15), (3, 0.75))):
        size = loop(lambda p, b=beats, o=start: height * (0.25 + 0.75 * abs(math.sin(math.pi * (p * b + o)))), 2000, 24)
        step = width / 5
        # Grown from the bottom: scaled, as a rect's height moves its top too.
        bar = g.group(x=cx - width / 2 + step * (i + 0.5), y=bottom,
                      scale=loop(lambda p, f=size.fn: (1.0, f(p) / height), 2000, 24))
        bar.rect(-step * 0.3, -height, step * 0.6, height, radius=step * 0.3, fill=WHITE)


def _guest(s: Scene, x: float, y: float, w: float, h: float, away: float) -> None:
    """The guest's phone, coming from the side; its camera, then the page."""
    slide = keys((0, x + away), (250, x + away), (SCAN, x, "out_cubic"), (OUT + 200, x), (OUT + 800, x + away, "in_cubic"), (DURATION, x + away))
    # Faded, for the picture's edge not to cut it.
    g = s.layer().group(x=slide, y=y, opacity=keys(
        (0, 0), (250, 0), (SCAN - 150, 1), (OUT + 200, 1), (OUT + 650, 0), (DURATION, 0)))
    g.rect(-w / 2, -h / 2, w, h, radius=16, fill=DARK, stroke=(WHITE, 0.55), width=1.5)

    look = g.group(opacity=keys((0, 1), (LINKED - 100, 1), (LINKED + 150, 0), (OUT + 850, 0), (OUT + 1000, 1), (DURATION, 1)))
    side = w * 0.62
    for turn in (0, 90, 180, 270):
        look.group(rotation=turn).polyline(
            [(-side / 2, -side / 2 + 13), (-side / 2, -side / 2), (-side / 2 + 13, -side / 2)], stroke=WHITE, width=2.5)
    scan = keys((0, -side * 0.38), (SCAN, -side * 0.38), (SCAN + 550, side * 0.38, "in_out_sine"),
                (LINKED, -side * 0.38, "in_out_sine"), (DURATION, -side * 0.38))
    look.rect(-side * 0.42, scan, side * 0.84, 2.5, radius=1.2, fill=ACCENT)

    page = g.group(opacity=_between(LINKED, OUT + 500))
    side = w * 0.7
    _covers(page, 0, -h * 0.17, side, 0)
    page.rect(-side / 2, h * 0.14, side * 0.8, 5, radius=2.5, fill=(WHITE, 0.85))
    page.rect(-side / 2, h * 0.14 + 9, side * 0.5, 4, radius=2, fill=(WHITE, 0.45))
    cy = h * 0.34
    page.circle(0, cy, 26, fill=WHITE)
    page.icon("pause", 0, cy, 17, fill=ACCENT)
    page.icon("skip_previous", -w * 0.28, cy, 18, fill=WHITE)
    page.icon("skip_next", w * 0.28, cy, 18, fill=WHITE)
    over = s.layer()
    for at in (TAP1, TAP2):
        tap_ripple(over, x + w * 0.28, y + cy, at, 52)
        finger(over.group(opacity=keys((0, 0), (at - 450, 0), (at - 100, 1), (at + 200, 1), (at + 500, 0), (DURATION, 0))),
               x + w * 0.28 + 2, y + cy + 3,
               keys((0, 0), (at - 100, 0), (at, 1), (at + 200, 0), (DURATION, 0)))


def _playing(g: Group, cx: float, cy: float, side: float) -> None:
    """The app: the code first, then what plays, changing as the guest says."""
    code = g.group(x=cx, y=cy, opacity=keys(
        (0, 1), (LINKED, 1), (LINKED + 260, 0), (OUT + 500, 0), (OUT + 800, 1), (DURATION, 1)))
    _qr(code, 0, 0, side)
    # A moment after the tap: the word has to get there.
    _covers(g, cx, cy, side, 220)


def computer() -> Scene:
    s = Scene(DURATION)
    g = s.layer().group(x=-14, y=-14)
    window_frame(g, w=316, h=236, sidebar=False, playing=True)
    _playing(g, -62, -24, 122)
    here = g.group(opacity=_between(LINKED + 100, OUT + 200))
    here.rect(20, -76, 48, 7, radius=3.5, fill=(WHITE, 0.85))
    here.rect(20, -62, 32, 6, radius=3, fill=(WHITE, 0.45))
    _bars(here, 43, 34, 46, 36)
    # The guest, as the app shows them.
    badge(g.group(opacity=_between(LINKED + 100, OUT + 200)), "smartphone", -134, 97, 24)
    _guest(s, 112, 40, 108, 206, 34)
    return s


def phone() -> Scene:
    s = Scene(DURATION)
    g = s.layer().group(x=-62, y=-10)
    phone_frame(g, w=190, h=316, header=False)
    _playing(g, 0, -62, 140)
    here = g.group(opacity=_between(LINKED + 100, OUT + 200))
    here.rect(-70, 28, 88, 8, radius=4, fill=(WHITE, 0.85))
    here.rect(-70, 43, 56, 6, radius=3, fill=(WHITE, 0.45))
    _bars(here, 48, 58, 40, 30)
    g.circle(0, 116, 38, fill=WHITE)
    g.icon("pause", 0, 116, 24, fill=ACCENT)
    g.icon("skip_previous", -48, 116, 24, fill=WHITE)
    g.icon("skip_next", 48, 116, 24, fill=WHITE)
    badge(g.group(opacity=_between(LINKED + 100, OUT + 200)), "smartphone", -76, -138, 24)
    _guest(s, 108, 44, 112, 210, 34)
    return s
