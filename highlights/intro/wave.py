"""One cover after another, without an end, over a sound wave."""

import math

from lib import app
from lib.lottie import Scene, keys, loop

STEP = 1600
COVERS = 6
DURATION = STEP * COVERS
MOVE = 700
# By how far a cover is from the middle: x, scale, opacity.
PLACES = {-2: (-190, 0.4, 0), -1: (-122, 0.62, 1), 0: (0, 1, 1), 1: (122, 0.62, 1), 2: (190, 0.4, 0), 3: (190, 0.4, 0)}
SIDE = 146
BARS = 23


def _place(cover: int, step: int) -> tuple:
    return PLACES[(cover - step + 2) % COVERS - 2]


def scene() -> Scene:
    s = Scene(DURATION)
    back = s.layer()
    for i in range(3):
        ring = back.group(y=-40, scale=loop(lambda p, o=i / 3: 0.42 + 0.58 * ((p + o) % 1), 4800, 12),
                          opacity=loop(lambda p, o=i / 3: 0.55 * math.sin(math.pi * ((p + o) % 1)), 4800, 12))
        ring.circle(0, 0, 274, stroke="#FFFFFF", width=2.5)

    g = s.layer()
    # The middle one last, over its neighbours: they don't overlap by much.
    for cover in range(COVERS):
        def track(part: int, c: int = cover):
            marks = [(0, _place(c, 0)[part])]
            for step in range(COVERS):
                marks.append(((step + 1) * STEP - MOVE, _place(c, step)[part]))
                marks.append(((step + 1) * STEP, _place(c, step + 1)[part], "in_out_cubic"))
            return keys(*marks)

        at = g.group(x=track(0), y=-40, scale=track(1), opacity=track(2))
        at.rect(-SIDE / 2 + 2, -SIDE / 2 + 9, SIDE, SIDE, radius=18, fill=("#000000", 0.3))
        app.cover(at, -SIDE / 2, -SIDE / 2, SIDE, cover, 18)

    wave = s.layer()
    gap = 12.5
    for i in range(BARS):
        off = (i - (BARS - 1) / 2) / ((BARS - 1) / 2)
        tall = 62 * (1 - 0.72 * off * off)
        bar = wave.group(x=(i - (BARS - 1) / 2) * gap, y=86, scale=loop(
            lambda p, o=i: (1.0, 0.3 + 0.7 * abs(math.sin(math.pi * (p + o * 0.137) + math.sin(o)))), STEP, 8))
        bar.rect(-3.2, -tall / 2, 6.4, tall, radius=3.2, fill=app.ACCENT if i <= BARS // 2 else ("#FFFFFF", 0.85))
    player = s.layer()
    player.circle(1, 147, 46, fill=("#000000", 0.25))
    app.pause_button(player, 0, 144, 46)
    player.icon("skip_previous", -52, 144, 28, fill="#FFFFFF")
    player.icon("skip_next", 52, 144, 28, fill="#FFFFFF")
    return s
