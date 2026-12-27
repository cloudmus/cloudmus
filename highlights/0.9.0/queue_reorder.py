"""A track is dragged up the queue, and the others make way."""

from lib import app
from lib.lottie import Group, Scene, keys
from lib.parts import pointer, tap_ripple

SEED = "CloudMus · Queue"

DURATION = 5600
GRAB, LIFT, FIRST, SECOND, DROP = 900, 1050, 1700, 2300, 2700
# The list goes and comes back in its first order.
FADE_OUT, HIDDEN, BACK = 4500, 4850, 5200
PLAYING, MOVED = 0, 4


def _queue(listing: Group, x: float, top: float, w: float, h: float, count: int, grip: bool) -> float:
    """``count`` rows, MOVED going up by two. Returns where it was, its middle."""
    for i in range(count):
        if i == MOVED:
            continue
        # Each steps down as the dragged one passes it.
        passed = {MOVED - 1: LIFT + 250, MOVED - 2: FIRST + 200}.get(i)
        y = 0 if passed is None else keys(
            (0, 0), (passed, 0), (passed + 260, h, "in_out_cubic"), (HIDDEN, h), (HIDDEN + 1, 0), (DURATION, 0))
        app.row(listing.group(y=y), x, top + i * h, w, h, i, current=i == PLAYING, grip=grip)
    was = top + MOVED * h + h / 2
    lifted = listing.group(
        x=x + w / 2,
        y=keys((0, was), (LIFT, was), (FIRST, was - h, "in_out_sine"), (SECOND, was - 2 * h - 4, "in_out_sine"),
               (DROP, was - 2 * h, "out_cubic"), (HIDDEN, was - 2 * h), (HIDDEN + 1, was), (DURATION, was)),
        scale=keys((0, 1), (GRAB, 1), (LIFT + 100, 1.04, "out_cubic"), (SECOND, 1.04), (DROP, 1, "out_cubic"), (DURATION, 1)),
    )
    # Held, it's off the list; put down, a row like the rest.
    app.row(lifted, -w / 2, -h / 2, w, h, MOVED, grip=grip)
    app.row(lifted.group(opacity=keys((0, 0), (GRAB, 0), (LIFT, 1), (SECOND + 100, 1), (DROP, 0), (DURATION, 0))),
            -w / 2, -h / 2, w, h, MOVED, held=True, grip=grip)
    return was


def _shown():
    return keys((0, 1), (FADE_OUT, 1), (HIDDEN, 0), (BACK, 1), (DURATION, 1))


def _hand_y(row: float, step: float, away: float):
    return keys(
        (0, row + away), (GRAB - 100, row, "in_out_cubic"), (LIFT, row), (FIRST, row - step, "in_out_sine"),
        (SECOND, row - 2 * step - 4, "in_out_sine"), (DROP + 250, row - 2 * step - 4),
        (DROP + 1100, row + away, "in_out_cubic"), (DURATION, row + away))


def computer() -> Scene:
    s = Scene(DURATION)
    g = s.layer()
    app.window(g)
    app.hero(g, PLAYING)
    app.list_header(g)
    h = 32
    row = _queue(s.layer().group(opacity=_shown()), app.LIST_X, app.LIST_Y + 24, app.LIST_W, h, 5, False)
    over = s.layer()
    tap_ripple(over, 84, row, GRAB, 50)
    pointer(over,
            keys((0, 120), (GRAB - 100, 84, "in_out_cubic"), (DROP + 250, 84), (DROP + 1100, 120, "in_out_cubic"), (DURATION, 120)),
            _hand_y(row, h, 66))
    return s


def phone() -> Scene:
    s = Scene(DURATION)
    w, h, step = 196, 350, 37
    g = s.layer().group(x=-22)
    app.phone(g, w, h)
    app.phone_status(g, w, h)
    app.phone_header(g, w, -140)
    row = _queue(s.layer().group(x=-22, opacity=_shown()), -w / 2 + 4, -120, w - 8, step, 6, True)
    front = s.layer().group(x=-22)
    app.mini_player(front, w, h, 66, PLAYING)
    front.rect(-w * 0.14, h / 2 - 9, w * 0.28, 2, radius=1, fill=app.INK)
    over = s.layer()
    x = -22 + w / 2 - 18
    tap_ripple(over, x, row, GRAB, 60)
    # Comes and goes at the picture's edge.
    shown = keys((0, 0), (200, 0), (450, 1), (DROP + 800, 1), (DROP + 1050, 0), (DURATION, 0))
    app.hand(over.group(opacity=shown),
             keys((0, x + 30), (GRAB - 100, x, "in_out_cubic"), (DROP + 250, x), (DROP + 1100, x + 30, "in_out_cubic"), (DURATION, x + 30)),
             _hand_y(row, step, 14),
             keys((0, 1.06), (GRAB - 100, 1.06), (GRAB + 50, 1), (SECOND, 1), (DROP + 100, 1.06), (DURATION, 1.06)))
    return s
