"""A track is dragged up the queue, and the others make way."""

from lib.lottie import Group, Scene, keys
from lib.parts import finger, floating, phone_frame, pointer, tap_ripple, track_row, window_frame

SEED = "CloudMus · Queue"

DURATION = 5600
GRAB, LIFT, FIRST, SECOND, DROP = 900, 1050, 1700, 2300, 2700
# The list goes and comes back in its first order.
FADE_OUT, HIDDEN, BACK = 4500, 4850, 5200


def _queue(scene: Scene, x: float, top: float, w: float, h: float, step: float, count: int, grip: bool) -> Group:
    """``count`` rows; the one at 3 goes to 1. Returns the layer, for what's over it."""
    layer = scene.layer()
    listing = layer.group(
        y=floating(3, 2800),
        opacity=keys((0, 1), (FADE_OUT, 1), (HIDDEN, 0), (BACK, 1), (DURATION, 1)),
    )
    lengths = ((0.62, 0.4), (0.78, 0.5), (0.5, 0.34), (0.7, 0.42), (0.58, 0.46), (0.74, 0.36))
    for i in range(count):
        if i == 3:
            continue
        # Rows 1 and 2 step down as the dragged one passes each.
        passed = {2: LIFT + 250, 1: FIRST + 200}.get(i)
        y = 0 if passed is None else keys(
            (0, 0), (passed, 0), (passed + 260, step, "in_out_cubic"), (HIDDEN, step), (HIDDEN + 1, 0), (DURATION, 0)
        )
        title, artist = lengths[i]
        track_row(listing.group(y=y), x, top + i * step, w, h, i, title=title, artist=artist, grip=grip)
    # On top of the others, a little larger while it's held.
    y3 = top + 3 * step + h / 2
    lifted = listing.group(
        x=x + w / 2,
        y=keys(
            (0, y3), (LIFT, y3), (FIRST, y3 - step, "in_out_sine"), (SECOND, y3 - 2 * step - 4, "in_out_sine"),
            (DROP, y3 - 2 * step, "out_cubic"), (HIDDEN, y3 - 2 * step), (HIDDEN + 1, y3), (DURATION, y3),
        ),
        scale=keys((0, 1), (GRAB, 1), (LIFT + 100, 1.05, "out_cubic"), (SECOND, 1.05), (DROP, 1, "out_cubic"), (DURATION, 1)),
    )
    title, artist = lengths[3]
    track_row(lifted, -w / 2, -h / 2, w, h, 3, playing=True, title=title, artist=artist, grip=grip)
    return layer


def _hand_y(row: float, step: float, away: float):
    return keys(
        (0, row + away), (GRAB - 100, row, "in_out_cubic"), (LIFT, row), (FIRST, row - step, "in_out_sine"),
        (SECOND, row - 2 * step - 4, "in_out_sine"), (DROP + 300, row - 2 * step - 4),
        (DROP + 1200, row + away, "in_out_cubic"), (DURATION, row + away),
    )


def computer() -> Scene:
    s = Scene(DURATION)
    window_frame(s.layer().group(y=floating(3, 2800)), w=344, h=262, sidebar=False)
    x, top, w, h, step = -162, -121, 324, 34, 40
    _queue(s, x, top, w, h, step, 5, grip=False)
    row = top + 3 * step + h / 2
    over = s.layer()
    tap_ripple(over, 40, row, GRAB, 54)
    pointer(
        over,
        keys((0, 120), (GRAB - 100, 40, "in_out_cubic"), (DROP + 300, 40), (DROP + 1200, 120, "in_out_cubic"), (DURATION, 120)),
        _hand_y(row, step, 90),
    )
    return s


def phone() -> Scene:
    s = Scene(DURATION)
    phone_frame(s.layer().group(y=floating(3, 2800)))
    x, top, w, h, step = -98, -128, 196, 42, 48
    _queue(s, x, top, w, h, step, 6, grip=True)
    row = top + 3 * step + h / 2
    over = s.layer()
    tap_ripple(over, x + w - 17, row, GRAB, 60)
    held = keys((0, 0), (GRAB - 100, 0), (GRAB + 50, 1), (SECOND, 1), (DROP, 0), (DURATION, 0))
    # Comes and goes with the touch.
    shown = keys((0, 0), (300, 0), (GRAB - 100, 1), (DROP, 1), (DROP + 400, 0), (DURATION, 0))
    finger(over.group(opacity=shown), x + w - 17, _hand_y(row, step, 40), held)
    return s
