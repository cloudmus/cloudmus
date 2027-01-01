"""Speakers play out of step; a microphone listens, and their beats fall into line."""

from lib import app
from lib.lottie import Group, Scene, keys, loop

SEED = "CloudMus · In step"

DURATION = 8000
BEAT = 800
LISTENS, HEARD, OUT = 1400, 4700, 6900
RESET = OUT + 450
GOOD = "#6FD08C"
# Where its row is, whose colours its screen has, how late it is (ms), when it's put right.
SPEAKERS = ((-46, 4, 230, 2700), (32, 3, -170, 3300), (110, 1, 330, 3900))
LEFT, RIGHT = -78, 160
SPACING = 58
PIXELS_PER_MS = 0.085
# A beat on the strip: its bars' heights.
BURST = (12, 30, 20, 9)


def _late(late: float, right_at: int):
    shift = late * PIXELS_PER_MS
    return keys((0, shift), (right_at, shift), (right_at + 450, 0, "in_out_cubic"), (RESET, 0), (RESET + 1, shift), (DURATION, shift))


def _cone(late: int, right_at: int):
    """Out on each beat, as late as the speaker then is."""
    frames = [(0, 1.0)]
    for beat in range(DURATION // BEAT + 1):
        at = beat * BEAT + (late if beat * BEAT < right_at or beat * BEAT > RESET else 0)
        if at <= frames[-1][0] + 60 or at + 360 >= DURATION:
            continue
        frames += [(at, 1.0), (at + 50, 1.16), (at + 350, 1.0, "out_cubic")]
    return keys(*frames, (DURATION, 1.0))


def _speaker(g: Group, track: int, cone) -> None:
    w, h = 42, 58
    g.rect(-w / 2 + 2, -h / 2 + 4, w, h, radius=8, fill=("#000000", 0.35))
    g.rect(-w / 2, -h / 2, w, h, radius=8, fill=app.SURFACE4, stroke="#6B5B50", width=1.4)
    g.circle(0, -h * 0.29, 10, fill=app.SURFACE0)
    g.circle(0, -h * 0.29, 4, fill=app.INK3)
    beat = g.group(y=h * 0.14, scale=cone)
    beat.circle(0, 0, 28, fill=app.SURFACE0, stroke=app.INK3, width=1.4)
    beat.circle(0, 0, 11, fill=app.ACCENT)
    p = g.group(x=22, y=10, rotation=-6)
    app.phone(p, 24, 44)
    app.aura(p, -9, -19, 18, 38, track, 2.5)
    p.icon("volume_up", 0, -2, 13, fill="#FFFFFF")


def scene() -> Scene:
    s = Scene(DURATION)
    g = s.layer()
    g.rect(-174, -166, 348, 332, radius=22, fill=app.SURFACE0, stroke=app.BORDER, width=1.5)

    for y, *_ in SPEAKERS:
        g.rect(LEFT, y - 25, RIGHT - LEFT, 50, radius=12, fill=app.SURFACE1)
    # Where the beats belong: lit once all are there.
    beats = [LEFT + 32 + i * SPACING for i in range(4)]
    lit = s.layer(opacity=keys((0, 0), (HEARD - 300, 0), (HEARD, 1), (OUT, 1), (OUT + 350, 0), (DURATION, 0)))
    for x in beats:
        lit.rect(x - 1, SPEAKERS[0][0] - 33, 2, SPEAKERS[-1][0] - SPEAKERS[0][0] + 66, radius=1, fill=(GOOD, 0.75))

    strips = s.layer(clip=(LEFT, -80, RIGHT - LEFT, 230, 0))
    for y, track, late, right_at in SPEAKERS:
        strip = strips.group(x=_late(late, right_at), y=y)
        for x in beats:
            for i, height in enumerate(BURST):
                strip.rect(x - 2.25 + (i - 1) * 7, -height / 2, 4.5, height, radius=2.25, fill=app.AURAS[track][1])

    over = s.layer()
    for y, track, late, right_at in SPEAKERS:
        _speaker(over.group(x=-130, y=y), track, _cone(late, right_at))
        done = over.group(x=-150, y=y - 24, scale=keys(
            (0, 0), (right_at + 350, 0), (right_at + 700, 1, "out_back"), (OUT, 1), (OUT + 300, 0, "in_cubic"), (DURATION, 0)))
        done.circle(0, 0, 20, fill=GOOD, stroke=app.SURFACE0, width=2)
        done.icon("check", 0, 0, 14, fill=app.SURFACE0)

    ears = s.layer(opacity=keys((0, 0), (LISTENS, 0), (LISTENS + 250, 1), (HEARD - 200, 1), (HEARD + 150, 0), (DURATION, 0)))
    for shift in (0.0, 0.5):
        # Sound comes in, so the rings close on it.
        ring = ears.group(y=-112, scale=loop(lambda p, o=shift: 1.9 - ((p + o) % 1), BEAT * 2, 10),
                          opacity=loop(lambda p, o=shift: 0.8 * min(1.0, 4 * ((p + o) % 1), 4 * (1 - (p + o) % 1)), BEAT * 2, 10))
        ring.circle(0, 0, 46, stroke=app.ACCENT, width=2)
    mic = s.layer().group(y=-112, scale=keys(
        (0, 1), (LISTENS - 100, 1), (LISTENS + 200, 1.12, "out_back"), (HEARD, 1.12), (HEARD + 300, 1, "out_cubic"), (DURATION, 1)))
    mic.circle(0, 0, 44, fill=app.SURFACE4, stroke=app.BORDER, width=1.4)
    mic.circle(0, 0, 44, fill=(app.ACCENT, keys(
        (0, 0), (LISTENS - 100, 0), (LISTENS + 150, 1), (HEARD, 1), (HEARD + 300, 0), (DURATION, 0))))
    mic.icon("mic", 0, 0, 27, fill=app.INK)
    return s
