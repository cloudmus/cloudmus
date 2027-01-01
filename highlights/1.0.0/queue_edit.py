"""The queue by hand: a track is dragged up it, then another leaves it.

Swiped away on a phone, from its menu on a computer.
"""

from lib import app
from lib.lottie import Group, Scene, keys
from lib.parts import pointer, tap_ripple

SEED = "CloudMus · Queue"

DURATION = 8000
GRAB, LIFT, FIRST, SECOND, DROP = 800, 950, 1600, 2200, 2600
# The list goes and comes back in its first order.
FADE_OUT, HIDDEN, BACK = 6700, 7050, 7400
PLAYING, MOVED = 0, 4
# The one MOVED ends up in front of, and so its row by then.
LEAVES, LEAVES_ROW = 2, 3


def _steps(h: float, *at: tuple[int, int]):
    """Rows down from its own, a step of ``h`` at each time, back at the start once hidden."""
    frames, y = [(0, 0)], 0
    for when, rows in at:
        frames += [(when, y), (when + 300, y + rows * h, "in_out_cubic")]
        y += rows * h
    return keys(*frames, (HIDDEN, y), (HIDDEN + 1, 0), (DURATION, 0))


def _shown():
    return keys((0, 1), (FADE_OUT, 1), (HIDDEN, 0), (BACK, 1), (DURATION, 1))


def _queue(s: Scene, left: float, x: float, top: float, w: float, h: float, count: int, room: float, grip: bool,
           gone_at: int, away, fading) -> float:
    """``count`` rows in ``room``: MOVED goes up by two, LEAVES by ``away`` (x) and ``fading``.

    Returns the middle of the row MOVED is taken from.
    """
    # Within the list: a row goes off its edge, and one more comes up from under it.
    listing = s.layer(clip=(left + x, top, w, room, 0), opacity=_shown()).group(x=left)
    for i in range(count + 1):
        if i == MOVED:
            continue
        if i == LEAVES:
            # Each steps down as the dragged one passes it.
            g = listing.group(x=away, y=_steps(h, (FIRST + 200, 1)), opacity=fading)
        elif i == MOVED - 1:
            g = listing.group(y=_steps(h, (LIFT + 250, 1), (gone_at, -1)))
        else:
            g = listing.group(y=_steps(h, (gone_at, -1)) if i > MOVED else 0)
        app.row(g, x, top + i * h, w, h, i, current=i == PLAYING, grip=grip)

    was = top + MOVED * h + h / 2
    lifted = s.layer(opacity=_shown()).group(
        x=left + x + w / 2,
        y=keys((0, was), (LIFT, was), (FIRST, was - h, "in_out_sine"), (SECOND, was - 2 * h - 4, "in_out_sine"),
               (DROP, was - 2 * h, "out_cubic"), (HIDDEN, was - 2 * h), (HIDDEN + 1, was), (DURATION, was)),
        scale=keys((0, 1), (GRAB, 1), (LIFT + 100, 1.04, "out_cubic"), (SECOND, 1.04), (DROP, 1, "out_cubic"), (DURATION, 1)),
    )
    # Held, it's off the list; put down, a row like the rest.
    app.row(lifted, -w / 2, -h / 2, w, h, MOVED, grip=grip)
    app.row(lifted.group(opacity=keys((0, 0), (GRAB, 0), (LIFT, 1), (SECOND + 100, 1), (DROP, 0), (DURATION, 0))),
            -w / 2, -h / 2, w, h, MOVED, held=True, grip=grip)
    return was


def _menu(g: Group, lit) -> None:
    """The row's menu, removing it the last entry; ``lit`` 0..1 as it's pointed at."""
    w, line = 116, 23
    g.rect(1, 4, w, 3 * line + 10, radius=8, fill=("#000000", 0.35))
    g.rect(0, 0, w, 3 * line + 10, radius=8, fill="#362D27", stroke=app.BORDER, width=1)
    g.rect(4, 5 + 2 * line, w - 8, line, radius=5, fill=(app.ACCENT, lit))
    for i, (icon, length) in enumerate((("playlist_play", 58), ("playlist_add", 70), ("close", 64))):
        cy = 5 + line * i + line / 2
        g.icon(icon, 17, cy, 14, fill=app.INK)
        g.rect(31, cy - 2.75, length, 5.5, radius=2.75, fill=app.INK if i == 2 else app.INK2)


def computer() -> Scene:
    s = Scene(DURATION)
    g = s.layer()
    app.window(g)
    app.hero(g, PLAYING)
    app.list_header(g)
    h, top = 32, app.LIST_Y + 24
    opened, picked = 3800, 4900
    fading = keys((0, 1), (picked + 100, 1), (picked + 400, 0, "in_cubic"), (HIDDEN, 0), (HIDDEN + 1, 1), (DURATION, 1))
    row = _queue(s, 0, app.LIST_X, top, app.LIST_W, h, 5, app.LIST_H - 24, False, picked + 350, 0, fading)

    grip, px, py = 84, 22, top + LEAVES_ROW * h + h / 2 + 2
    menu = s.layer(opacity=keys(
        (0, 0), (opened, 0), (opened + 160, 1), (picked + 80, 1), (picked + 240, 0), (DURATION, 0))).group(x=px + 5, y=py + 5)
    _menu(menu, keys((0, 0), (picked - 400, 0), (picked - 280, 1), (picked + 300, 1), (picked + 400, 0), (DURATION, 0)))
    over = s.layer()
    tap_ripple(over, grip, row, GRAB, 50)
    tap_ripple(over, px, py, opened - 60, 46)
    tap_ripple(over, px + 62, py + 64, picked, 46)
    pointer(over,
            keys((0, 120), (GRAB - 100, grip, "in_out_cubic"), (DROP + 250, grip), (opened - 100, px, "in_out_cubic"),
                 (opened + 300, px), (picked - 200, px + 62, "in_out_cubic"), (picked + 500, px + 62),
                 (picked + 1400, 120, "in_out_cubic"), (DURATION, 120)),
            keys((0, row + 50), (GRAB - 100, row, "in_out_cubic"), (LIFT, row), (FIRST, row - h, "in_out_sine"),
                 (SECOND, row - 2 * h - 4, "in_out_sine"), (DROP + 250, row - 2 * h - 4), (opened - 100, py, "in_out_cubic"),
                 (opened + 300, py), (picked - 200, py + 64, "in_out_cubic"), (picked + 500, py + 64),
                 (picked + 1400, row + 50, "in_out_cubic"), (DURATION, row + 50)))
    return s


def phone() -> Scene:
    s = Scene(DURATION)
    w, h, step = 196, 350, 37
    left, x, top = -22, -w / 2 + 4, -120
    g = s.layer().group(x=left)
    app.phone(g, w, h)
    app.phone_status(g, w, h)
    app.phone_header(g, w, -140)
    touch, pull, off = 3900, 4100, 4850
    away = keys((0, 0), (pull, 0), (off, -118, "in_out_quad"), (off + 260, -230), (HIDDEN, -230), (HIDDEN + 1, 0), (DURATION, 0))
    fading = keys((0, 1), (off, 1), (off + 260, 0), (HIDDEN, 0), (HIDDEN + 1, 1), (DURATION, 1))
    taken = _queue(s, left, x, top, w - 8, step, 6, 226, True, off + 220, away, fading)
    front = s.layer().group(x=left)
    app.mini_player(front, w, h, 66, PLAYING)
    front.rect(-w * 0.14, h / 2 - 9, w * 0.28, 2, radius=1, fill=app.INK)

    grip = left + w / 2 - 18
    start, row = left + 46, top + LEAVES_ROW * step + step / 2
    over = s.layer()
    tap_ripple(over, grip, taken, GRAB, 60)
    tap_ripple(over, start, row, touch, 56)
    # Comes and goes at the picture's edge.
    shown = keys((0, 0), (200, 0), (450, 1), (off + 800, 1), (off + 1050, 0), (DURATION, 0))
    app.hand(s.layer(opacity=shown),
             keys((0, grip + 30), (GRAB - 100, grip, "in_out_cubic"), (DROP + 250, grip), (touch - 100, start, "in_out_cubic"),
                  (pull, start), (off, start - 118, "in_out_quad"), (off + 250, start - 135),
                  (off + 1300, grip + 30, "in_out_cubic"), (DURATION, grip + 30)),
             keys((0, taken + 14), (GRAB - 100, taken, "in_out_cubic"), (LIFT, taken), (FIRST, taken - step, "in_out_sine"),
                  (SECOND, taken - 2 * step - 4, "in_out_sine"), (DROP + 250, taken - 2 * step - 4),
                  (touch - 100, row, "in_out_cubic"), (off, row), (off + 250, row - 6),
                  (off + 1300, taken + 14, "in_out_cubic"), (DURATION, taken + 14)),
             keys((0, 1.06), (GRAB - 100, 1.06), (GRAB + 50, 1), (SECOND, 1), (DROP + 100, 1.06), (touch - 100, 1.06),
                  (touch + 50, 1), (off, 1), (off + 200, 1.06), (DURATION, 1.06)))
    return s
