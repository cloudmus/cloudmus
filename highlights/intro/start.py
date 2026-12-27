"""A source is picked, signed in to, and its music is there."""

from lib import app
from lib.lottie import Group, Scene, keys
from lib.parts import pointer, tap_ripple

DURATION = 8000
PICK, SIGN, OUT = 1500, 3500, 7100
PICKED = 0


def _between(start: int, end: int, fade: int = 250):
    return keys((0, 0), (start, 0), (start + fade, 1), (end, 1), (end + fade, 0), (DURATION, 0))


def _until(start: int, back: int):
    """There but for the time between."""
    return keys((0, 1), (start, 1), (start + 200, 0), (back, 0), (back + 350, 1), (DURATION, 1))


def _way(*stops: tuple[int, float]):
    """From stop to stop, resting at each; ``stops``: (arrival, where)."""
    marks = [(0, stops[0][1])]
    for (_, before), (at, where) in zip(stops, stops[1:]):
        marks += [(at - 650, before), (at, where, "in_out_cubic")]
    return keys(*marks, (DURATION, stops[-1][1]))


def _sign_in(g: Group, cx: float, cy: float) -> tuple[float, float]:
    """The source's page asking to sign in; where its button is."""
    app.source(g, cx, cy - 46, 58, PICKED)
    g.rect(cx - 42, cy - 4, 84, 7, radius=3.5, fill=app.INK)
    g.rect(cx - 30, cy + 9, 60, 5.5, radius=2.75, fill=app.INK3)
    g.rect(cx - 50, cy + 28, 100, 28, radius=14, fill=app.ACCENT)
    g.icon("person", cx - 26, cy + 42, 16, fill=app.ON_ACCENT)
    g.rect(cx - 12, cy + 39, 42, 6, radius=3, fill=app.ON_ACCENT)
    return cx, cy + 42


def _music(s: Scene, dx: float, dy: float, x: float, y: float, w: float, h: float, count: int) -> None:
    """The tracks come in one after another, all moved by ``dx``, ``dy``."""
    for i in range(count):
        at = SIGN + 350 + i * 110
        row = s.layer(opacity=_between(at, OUT)).group(
            x=dx, y=keys((0, dy + 14), (at, dy + 14), (at + 350, dy, "out_cubic"), (DURATION - 1, dy), (DURATION, dy + 14)))
        app.row(row, x, y + i * h, w, h, i, current=i == 0)


def computer() -> Scene:
    s = Scene(DURATION)
    g = s.layer().group(y=-4)
    app.window(g)
    x, y, side = -app.WINDOW_W / 2, app.LIST_Y, 120
    g.rect(x + 0.6, y, side, app.LIST_H, fill=app.SURFACE0)
    g.rect(x + 12, y + 12, 46, 6, radius=3, fill=app.INK2)
    row = 40
    for i in range(3):
        app.source_row(g, x + 6, y + 28 + i * (row + 4), side - 12, row, i)
    lit = g.group(opacity=_between(PICK, OUT, 120))
    lit.rect(x + 6, y + 28, side - 12, row, fill=app.SURFACE0)
    app.source_row(lit, x + 6, y + 28, side - 12, row, PICKED, lit=True)

    left, w = x + side, app.WINDOW_W - side
    cx, cy = left + w / 2, y + app.LIST_H / 2
    idle = g.group(opacity=_until(PICK, OUT + 200))
    idle.icon("logo", cx, cy, 76)
    bx, by = _sign_in(s.layer(opacity=_between(PICK + 150, SIGN + 80)).group(y=-4), cx, cy)
    head = g.group(opacity=_between(SIGN + 250, OUT))
    app.source(head, left + 24, y + 19, 24, PICKED)
    head.rect(left + 44, y + 16, 70, 6.5, radius=3.25, fill=app.INK)
    _music(s, 0, -4, left + 4, y + 37, w - 8, 36, 4)

    over = s.layer().group(y=-4)
    first = (x + 88, y + 28 + row / 2 + 2)
    tap_ripple(over, *first, PICK, 56)
    tap_ripple(over, bx + 22, by, SIGN, 56)
    pointer(over, _way((0, 96), (PICK, first[0]), (SIGN, bx + 22), (SIGN + 1400, 96)),
            _way((0, 96), (PICK, first[1]), (SIGN, by), (SIGN + 1400, 96)))
    return s


def phone() -> Scene:
    s = Scene(DURATION)
    w, h = 184, 346
    g = s.layer().group(x=-8)
    app.phone(g, w, h)
    x, y = -w / 2 + 12, -h / 2 + 34
    row = 54
    library = g.group(opacity=_until(PICK + 100, OUT + 200))
    library.rect(x + 4, y, 70, 8, radius=4, fill=app.INK)
    for i in range(3):
        library.rect(x, y + 24 + i * (row + 8), w - 24, row, radius=10, fill=app.SURFACE2)
        app.source_row(library, x, y + 24 + i * (row + 8), w - 24, row, i)
    press = library.group(opacity=keys((0, 0), (PICK, 0), (PICK + 80, 1), (OUT, 1), (OUT + 100, 0), (DURATION, 0)))
    app.source_row(press, x, y + 24, w - 24, row, PICKED, lit=True)

    page = g.group(opacity=_between(PICK + 250, OUT))
    page.icon("arrow_back", x + 9, y + 3, 16, fill=app.INK)
    page.rect(x + 26, y - 0.5, 72, 7, radius=3.5, fill=app.INK)
    bx, by = _sign_in(s.layer(opacity=_between(PICK + 300, SIGN + 80)).group(x=-8), 0, 0)
    _music(s, -8, 0, -w / 2 + 4, y + 20, w - 8, 43, 6)
    app.phone_status(g, w, h)

    over = s.layer().group(x=-8)
    first = (28, y + 24 + row / 2)
    tap_ripple(over, *first, PICK, 60)
    tap_ripple(over, bx + 24, by, SIGN, 60)
    app.hand(s.layer(opacity=keys((0, 0), (500, 0), (800, 1), (SIGN + 500, 1), (SIGN + 800, 0), (DURATION, 0))).group(x=-8),
             _way((0, 84), (PICK, first[0]), (SIGN, bx + 24), (SIGN + 1100, 84)),
             _way((0, 84), (PICK, first[1]), (SIGN, by), (SIGN + 1100, 84)), 0.8)
    return s
