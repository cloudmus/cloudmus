"""A track leaves the queue: swiped away on a phone, from its menu on a computer."""

from lib.lottie import Group, Scene, keys
from lib.parts import ACCENT, WHITE, finger, floating, phone_frame, pointer, tap_ripple, track_row, window_frame

SEED = "CloudMus · Swipe"

DURATION = 5200
FADE_OUT, HIDDEN, BACK = 4100, 4450, 4800
LENGTHS = ((0.7, 0.42), (0.55, 0.36), (0.78, 0.5), (0.6, 0.4), (0.72, 0.34), (0.5, 0.44))
LEAVES = 2


def _queue(
    scene: Scene, x: float, top: float, w: float, h: float, step: float, count: int, grip: bool,
    clip: tuple, gone_at: int, away, fading,
) -> None:
    """Rows, of which LEAVES goes by ``away`` (x) and ``fading``; the rest close up at ``gone_at``."""
    listing = scene.layer(clip=clip).group(
        opacity=keys((0, 1), (FADE_OUT, 1), (HIDDEN, 0), (BACK, 1), (DURATION, 1)),
    )
    up = keys(
        (0, 0), (gone_at, 0), (gone_at + 420, -step, "in_out_cubic"), (HIDDEN, -step), (HIDDEN + 1, 0), (DURATION, 0)
    )
    # One more than fits comes up from under the edge.
    for i in range(count + 1):
        leaves = i == LEAVES
        g = listing.group(x=away, opacity=fading) if leaves else listing.group(y=up if i > LEAVES else 0)
        title, artist = LENGTHS[i % len(LENGTHS)]
        track_row(g, x, top + i * step, w, h, i, playing=leaves, title=title, artist=artist, grip=grip)


def _menu(g: Group, x: float, y: float, lit) -> None:
    """The row's menu, removing it the last entry; ``lit`` 0..1 as it's pointed at."""
    w, h, line = 126, 84, 25
    g.rect(x, y, w, h, radius=10, fill=("#241B26", 0.97), stroke=(WHITE, 0.3), width=1)
    g.rect(x + 5, y + 5 + 2 * line, w - 10, line - 1, radius=6, fill=(ACCENT, lit))
    for i, (icon, length) in enumerate((("playlist_play", 62), ("playlist_add", 74), ("close", 68))):
        cy = y + 5 + line * i + line / 2
        g.icon(icon, x + 19, cy, 15, fill=WHITE)
        g.rect(x + 34, cy - 3, length, 6, radius=3, fill=(WHITE, 0.85 if i == 2 else 0.6))


def computer() -> Scene:
    s = Scene(DURATION)
    window_frame(s.layer(), w=344, h=262, sidebar=False)
    x, top, w, h, step = -162, -121, 324, 34, 40
    opened, picked = 900, 2100
    fading = keys((0, 1), (picked + 100, 1), (picked + 400, 0, "in_cubic"), (HIDDEN, 0), (HIDDEN + 1, 1), (DURATION, 1))
    _queue(s, x, top, w, h, step, 5, False, (-172, -127, 344, 210, 6), picked + 350, 0, fading)

    row = top + LEAVES * step + h / 2
    px, py = -30, row + 2
    over = s.layer()
    shown = keys((0, 0), (opened, 0), (opened + 160, 1), (picked + 80, 1), (picked + 240, 0), (DURATION, 0))
    menu = over.group(x=px + 6, y=py + 6, opacity=shown)
    _menu(menu, 0, 0, keys((0, 0), (picked - 400, 0), (picked - 280, 1), (picked + 300, 1), (picked + 400, 0), (DURATION, 0)))
    tap_ripple(over, px, py, opened - 60, 48)
    tap_ripple(over, px + 70, py + 72, picked, 48)
    pointer(
        over,
        keys((0, 110), (opened - 100, px, "in_out_cubic"), (opened + 350, px), (picked - 200, px + 70, "in_out_cubic"),
             (picked + 500, px + 70), (picked + 1400, 110, "in_out_cubic"), (DURATION, 110)),
        keys((0, 100), (opened - 100, py, "in_out_cubic"), (opened + 350, py), (picked - 200, py + 72, "in_out_cubic"),
             (picked + 500, py + 72), (picked + 1400, 100, "in_out_cubic"), (DURATION, 100)),
    )
    return s


def phone() -> Scene:
    s = Scene(DURATION)
    phone_frame(s.layer())
    x, top, w, h, step = -98, -128, 196, 42, 48
    touch, pull, off = 800, 1000, 1750
    away = keys((0, 0), (pull, 0), (off, -120, "in_out_quad"), (off + 260, -230, "linear"), (HIDDEN, -230), (HIDDEN + 1, 0), (DURATION, 0))
    fading = keys((0, 1), (off, 1), (off + 260, 0), (HIDDEN, 0), (HIDDEN + 1, 1), (DURATION, 1))
    # Inside the phone's edge, its corners with it.
    _queue(s, x, top, w, h, step, 6, True, (-107, -136, 214, 306, 20), off + 220, away, fading)

    row = top + LEAVES * step + h / 2
    over = s.layer()
    shown = keys((0, 0), (300, 0), (touch, 1), (off, 1), (off + 250, 0), (DURATION, 0))
    held = keys((0, 0), (touch, 0), (touch + 120, 1), (off, 1), (off + 200, 0), (DURATION, 0))
    tap_ripple(over, 50, row, touch, 60)
    finger(over.group(opacity=shown),
           keys((0, 50), (pull, 50), (off, -70, "in_out_quad"), (off + 250, -100), (HIDDEN, -100), (HIDDEN + 1, 50), (DURATION, 50)),
           row, held)
    return s
