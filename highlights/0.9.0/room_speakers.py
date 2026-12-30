"""Phones with speakers come into a room one by one, each playing a channel of its own."""

import math

from lib import app
from lib.lottie import Group, Scene, keys, loop

SEED = "CloudMus · Room"

DURATION = 8000
OUT = 7000
BEAT = 800
# The listener, whom every speaker faces.
EAR = (0, 62)
# Where it stands, when it joins, whose colours its screen has.
SPEAKERS = (
    (-124, -92, 1000, 4),
    (124, -92, 1550, 3),
    (-130, 84, 2100, 1),
    (130, 84, 2650, 2),
)
SUBWOOFER = (74, -14, 3200, 5)


def _joined(at: int) -> dict:
    """Popping into its place at ``at``, and gone at the end."""
    return {
        "scale": keys((0, 0.6), (at, 0.6), (at + 420, 1, "out_back"), (OUT + 450, 1), (OUT + 451, 0.6), (DURATION, 0.6)),
        "opacity": keys((0, 0), (at, 0), (at + 160, 1), (OUT, 1), (OUT + 400, 0), (DURATION, 0)),
    }


def _waves(g: Group, x: float, y: float, colour: str, since: int, size: float = 92, wide: float = 38) -> None:
    """Sound going from (x, y) to the listener, on and on after ``since``."""
    turn = math.degrees(math.atan2(EAR[0] - x, -(EAR[1] - y)))
    on = keys((0, 0), (since, 0), (since + 300, 1), (OUT - 200, 1), (OUT + 100, 0), (DURATION, 0)) if since else 1
    way = g.group(x=x, y=y, rotation=turn, opacity=on)
    for shift in (0.0, 0.5):
        wave = way.group(
            scale=loop(lambda p, s=shift: 0.42 + 0.58 * ((p + s) % 1), 2 * BEAT, 10),
            opacity=loop(lambda p, s=shift: 0.9 * math.sin(math.pi * ((p + s) % 1)), 2 * BEAT, 10),
        )
        wave.arc(0, 0, 2 * size, -wide, wide, stroke=colour, width=3.5)


def _pulse(strength: float):
    """A cone on the beat: out at once, back slowly."""
    return loop(lambda p: 1 + strength * (1 - p % 1) ** 2 if p % 1 > 0 else 1 + strength, BEAT, 4)


def _speaker(g: Group, w: float, h: float) -> None:
    g.rect(-w / 2 + 2, -h / 2 + 5, w, h, radius=8, fill=("#000000", 0.35))
    g.rect(-w / 2, -h / 2, w, h, radius=8, fill=app.SURFACE4, stroke="#6B5B50", width=1.4)
    g.circle(0, -h * 0.29, w * 0.24, fill=app.SURFACE0)
    g.circle(0, -h * 0.29, w * 0.1, fill=app.INK3)
    cone = g.group(y=h * 0.14, scale=_pulse(0.1))
    cone.circle(0, 0, w * 0.68, fill=app.SURFACE0, stroke=app.INK3, width=1.4)
    cone.circle(0, 0, w * 0.26, fill=app.ACCENT)


def _phone(g: Group, x: float, y: float, track: int) -> None:
    p = g.group(x=x, y=y, rotation=-6)
    w, h = 27, 50
    app.phone(p, w, h)
    app.aura(p, -w / 2 + 3, -h / 2 + 3, w - 6, h - 6, track, 2.5)
    p.icon("volume_up", 0, -3, 15, fill="#FFFFFF")
    p.rect(-6, 13, 12, 2, radius=1, fill=("#FFFFFF", 0.7))


def _listener(g: Group) -> None:
    """On the sofa, from above."""
    x, y = EAR
    g.rect(x - 62, y - 14, 124, 66, radius=16, fill="#4A2A20")
    g.rect(x - 62, y + 26, 124, 28, radius=13, fill="#6A3A29")
    for side in (-1, 1):
        g.rect(x + side * 53 - 10, y - 18, 20, 66, radius=10, fill="#6A3A29")
    g.rect(x - 27, y + 1, 54, 25, radius=12.5, fill=app.ACCENT)
    head = g.group(x=x, y=y + 6, scale=_pulse(0.04))
    head.circle(-13, 0, 7, fill="#FFD9BF")
    head.circle(13, 0, 7, fill="#FFD9BF")
    head.circle(0, 0, 27, fill="#5A3426")
    head.path("M-10 -8Q0 -16 10 -8Q0 -4 -10 -8Z", fill="#FFD9BF")


def _room(s: Scene) -> Group:
    g = s.layer()
    g.rect(-174, -160, 348, 326, radius=22, fill=app.SURFACE0, stroke=app.BORDER, width=1.5)
    g.circle(0, 40, 236, fill=app.SURFACE1)
    g.circle(0, 40, 206, stroke=app.SURFACE3, width=2)
    return g


def _scene(player) -> Scene:
    s = Scene(DURATION)
    _room(s)
    waves = s.layer(clip=(-173, -159, 346, 324, 21))
    _waves(waves, 0, -104, app.ACCENT, 0, 100)
    for x, y, at, track in SPEAKERS:
        _waves(waves, x, y, app.AURAS[track][1], at + 300)
    _waves(waves, SUBWOOFER[0], SUBWOOFER[1], app.AURAS[SUBWOOFER[3]][1], SUBWOOFER[2] + 300, 58, 44)

    g = s.layer()
    _listener(g)
    player(g.group(y=-112))
    for x, y, at, track in SPEAKERS:
        place = g.group(x=x, y=y, **_joined(at))
        _speaker(place, 44, 66)
        _phone(place, -20 if x > 0 else 20, 16, track)
    x, y, at, track = SUBWOOFER
    place = g.group(x=x, y=y, **_joined(at))
    _speaker(place, 48, 48)
    _phone(place, 24, 8, track)
    return s


def _laptop(g: Group) -> None:
    w, h = 116, 72
    g.rect(-w / 2, -h / 2, w, h, radius=6, fill="#0A0807", stroke="#6B5B50", width=1.4)
    app.aura(g, -w / 2 + 4, -h / 2 + 4, 44, h - 18, 0)
    app.cover(g, -w / 2 + 12, -h / 2 + 12, 28, 0, 4)
    g.rect(-w / 2 + 48, -h / 2 + 4, w - 52, h - 18, fill=app.SURFACE1)
    for i in range(4):
        y = -h / 2 + 8 + i * 12.5
        app.cover(g, -w / 2 + 52, y, 9, i, 2)
        g.rect(-w / 2 + 65, y + 1, (30, 38, 24, 34)[i], 3, radius=1.5, fill=app.ACCENT if i == 0 else app.INK)
        g.rect(-w / 2 + 65, y + 6, (20, 24, 16, 18)[i], 2.4, radius=1.2, fill=app.INK3)
    app.pause_button(g, 0, h / 2 - 8.5, 10)
    app.seek(g, -w / 2 + 8, h / 2 - 8.5, 40, 0.4)
    g.path(f"M{-w / 2 - 12} {h / 2 + 2}H{w / 2 + 12}L{w / 2 + 6} {h / 2 + 9}H{-w / 2 - 6}Z", fill="#6B5B50")


def _player_phone(g: Group) -> None:
    w, h = 56, 92
    app.phone(g, w, h)
    app.aura(g, -w / 2 + 4, -h / 2 + 4, w - 8, h - 8, 0, 4)
    app.cover(g, -18, -34, 36, 0, 5)
    g.rect(-18, 8, 28, 3.5, radius=1.75, fill="#FFFFFF")
    g.rect(-18, 14, 18, 3, radius=1.5, fill=("#FFFFFF", 0.6))
    app.controls(g, 0, 29, 14, 15)


def computer() -> Scene:
    return _scene(_laptop)


def phone() -> Scene:
    return _scene(_player_phone)
