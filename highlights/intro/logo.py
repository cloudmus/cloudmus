"""Welcome: the logo, all the music around it, clouds drifting by."""

import math

from lib import app
from lib.lottie import Scene, loop

DURATION = 6400
# Covers around: angle, how far, side, turn, period.
COVERS = (
    (-150, 128, 62, -10, 3200),
    (-92, 122, 54, 5, 6400),
    (-34, 130, 66, 11, 3200),
    (28, 132, 56, -7, 6400),
    (90, 126, 62, 6, 3200),
    (150, 132, 58, 9, 6400),
)
CLOUDS = ((-148, -52, 58, 0.5, 6400), (146, 4, 50, 0.4, 3200), (-62, 158, 46, 0.35, 6400), (64, -156, 40, 0.35, 3200))


def _drift(amplitude: float, period: int, shift: float):
    return loop(lambda p: amplitude * math.sin(2 * math.pi * (p + shift)), period, 12)


def scene() -> Scene:
    s = Scene(DURATION)
    back = s.layer()
    halo = back.group(scale=loop(lambda p: 1 - 0.05 * math.cos(2 * math.pi * p), 3200, 12))
    halo.circle(0, 0, 262, fill=("#FFFFFF", 0.09))
    halo.circle(0, 0, 196, fill=("#FFFFFF", 0.1))
    for i, (x, y, side, alpha, period) in enumerate(CLOUDS):
        back.group(x=x, y=y, opacity=alpha).group(x=_drift(8, period, i * 0.23)).icon("cloud", 0, 0, side, fill="#FFFFFF")
    for i, (angle, far, side, turn, period) in enumerate(COVERS):
        x, y = far * math.cos(math.radians(angle)), far * math.sin(math.radians(angle))
        at = back.group(x=x, y=y, rotation=turn).group(y=_drift(5, period, i * 0.37))
        at.rect(-side / 2 + 1, -side / 2 + 5, side, side, radius=side * 0.2, fill=("#000000", 0.28))
        app.cover(at, -side / 2, -side / 2, side, i)
    front = s.layer().group(y=_drift(3, 3200, 0.1))
    front.circle(1, 6, 134, fill=("#000000", 0.28))
    front.circle(0, 0, 134, fill=app.SURFACE0, stroke=app.BORDER, width=1.5)
    front.icon("logo", 0, 0, 94)
    return s
