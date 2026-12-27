"""A track leaves the queue: swiped away on a phone, from its menu on a computer."""

from lib import app
from lib.lottie import Group, Scene, keys
from lib.parts import pointer, tap_ripple

SEED = "CloudMus · Swipe"

DURATION = 5600
FADE_OUT, HIDDEN, BACK = 4500, 4850, 5200
PLAYING, LEAVES = 0, 2


def _queue(listing: Group, x: float, top: float, w: float, h: float, count: int, grip: bool, gone_at: int, away, fading) -> None:
    """Rows, of which LEAVES goes by ``away`` (x) and ``fading``; the rest close up at ``gone_at``."""
    up = keys((0, 0), (gone_at, 0), (gone_at + 420, -h, "in_out_cubic"), (HIDDEN, -h), (HIDDEN + 1, 0), (DURATION, 0))
    # One more than fits comes up from under the edge.
    for i in range(count + 1):
        leaves = i == LEAVES
        g = listing.group(x=away, opacity=fading) if leaves else listing.group(y=up if i > LEAVES else 0)
        app.row(g, x, top + i * h, w, h, i, current=i == PLAYING, grip=grip)


def _shown():
    return keys((0, 1), (FADE_OUT, 1), (HIDDEN, 0), (BACK, 1), (DURATION, 1))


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
    h = 32
    opened, picked = 900, 2100
    fading = keys((0, 1), (picked + 100, 1), (picked + 400, 0, "in_cubic"), (HIDDEN, 0), (HIDDEN + 1, 1), (DURATION, 1))
    top = app.LIST_Y + 24
    listing = s.layer(clip=(app.LIST_X, top, app.LIST_W, app.LIST_H - 24, 0)).group(opacity=_shown())
    _queue(listing, app.LIST_X, top, app.LIST_W, h, 5, False, picked + 350, 0, fading)

    px, py = 22, top + LEAVES * h + h / 2 + 2
    over = s.layer()
    menu = over.group(x=px + 5, y=py + 5, opacity=keys(
        (0, 0), (opened, 0), (opened + 160, 1), (picked + 80, 1), (picked + 240, 0), (DURATION, 0)))
    _menu(menu, keys((0, 0), (picked - 400, 0), (picked - 280, 1), (picked + 300, 1), (picked + 400, 0), (DURATION, 0)))
    tap_ripple(over, px, py, opened - 60, 46)
    tap_ripple(over, px + 62, py + 64, picked, 46)
    pointer(over,
            keys((0, 118), (opened - 100, px, "in_out_cubic"), (opened + 350, px), (picked - 200, px + 62, "in_out_cubic"),
                 (picked + 500, px + 62), (picked + 1400, 118, "in_out_cubic"), (DURATION, 118)),
            keys((0, 96), (opened - 100, py, "in_out_cubic"), (opened + 350, py), (picked - 200, py + 64, "in_out_cubic"),
                 (picked + 500, py + 64), (picked + 1400, 96, "in_out_cubic"), (DURATION, 96)))
    return s


def phone() -> Scene:
    s = Scene(DURATION)
    w, h, step = 196, 350, 37
    left = -22
    g = s.layer().group(x=left)
    app.phone(g, w, h)
    app.phone_status(g, w, h)
    app.phone_header(g, w, -140)
    touch, pull, off = 800, 1000, 1750
    away = keys((0, 0), (pull, 0), (off, -118, "in_out_quad"), (off + 260, -230), (HIDDEN, -230), (HIDDEN + 1, 0), (DURATION, 0))
    fading = keys((0, 1), (off, 1), (off + 260, 0), (HIDDEN, 0), (HIDDEN + 1, 1), (DURATION, 1))
    # Within the screen: the row goes off its edge.
    x, top = -w / 2 + 4, -120
    listing = s.layer(clip=(left + x, top, w - 8, 226, 0)).group(x=left, opacity=_shown())
    _queue(listing, x, top, w - 8, step, 6, True, off + 220, away, fading)
    front = s.layer().group(x=left)
    app.mini_player(front, w, h, 66, PLAYING)
    front.rect(-w * 0.14, h / 2 - 9, w * 0.28, 2, radius=1, fill=app.INK)

    row = top + LEAVES * step + step / 2
    start = left + 46
    over = s.layer()
    tap_ripple(over, start, row, touch, 56)
    shown = keys((0, 0), (150, 0), (400, 1), (off + 1000, 1), (off + 1250, 0), (DURATION, 0))
    app.hand(over.group(opacity=shown),
             keys((0, start + 70), (touch - 100, start, "in_out_cubic"), (pull, start), (off, start - 118, "in_out_quad"),
                  (off + 250, start - 135), (off + 1300, start + 70, "in_out_cubic"), (DURATION, start + 70)),
             keys((0, row + 60), (touch - 100, row, "in_out_cubic"), (off, row), (off + 250, row - 6),
                  (off + 1300, row + 60, "in_out_cubic"), (DURATION, row + 60)),
             keys((0, 1.06), (touch - 100, 1.06), (touch + 50, 1), (off, 1), (off + 200, 1.06), (DURATION, 1.06)))
    return s
