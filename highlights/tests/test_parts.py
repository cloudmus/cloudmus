"""Tests for highlights/lib/parts.py."""

from lib.lottie import Scene, keys
from lib.parts import (
    ACCENT,
    GLASS,
    GLASS_EDGE,
    WHITE,
    badge,
    finger,
    floating,
    glass_panel,
    phone_frame,
    pointer,
    tap_ripple,
    track_row,
    window_frame,
)


def test_parts_constants_and_helpers() -> None:
    assert ACCENT == "#FF6A45"
    assert WHITE == "#FFFFFF"
    assert GLASS == (WHITE, 0.16)
    assert GLASS_EDGE == (WHITE, 0.38)

    s = Scene(3200)
    layer = s.layer()
    g = layer.group(y=floating(4, 3200))
    glass_panel(g, -100, -100, 200, 200, radius=14)
    phone_frame(g)
    window_frame(g)
    badge(g, "cloud", 0, -40, 48)
    track_row(g, -90, 0, 180, 42, cover=ACCENT, playing=True)
    track_row(g, -90, 48, 180, 42, cover=(WHITE, 0.3), playing=False)
    pointer(g, keys((0, 0), (1600, 40), (3200, 0)), 10)
    finger(g, 20, 20, pressed=True)
    tap_ripple(g, 20, 20, at_ms=800, d=72)

    d = s.to_dict()
    assert d["op"] == 192
