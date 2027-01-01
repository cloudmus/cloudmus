"""Tests for highlights/lib/parts.py and highlights/lib/app.py."""

import pytest

from lib import app
from lib.lottie import Scene, keys
from lib.parts import badge, floating, glass_panel, pointer, spreading, tap_ripple


def test_parts_go_together() -> None:
    s = Scene(3200)
    g = s.layer().group(y=floating(4, 3200))
    glass_panel(g, -100, -100, 200, 200, radius=14)
    badge(g, "cloud", 0, -40, 48)
    pointer(g, keys((0, 0), (1600, 40), (3200, 0)), 10)
    tap_ripple(g, 20, 20, at_ms=800, d=72)
    assert s.to_dict()["op"] == 192


@pytest.mark.parametrize("track", range(len(app.AURAS) + 1))
def test_the_app_is_drawn_for_any_track(track: int) -> None:
    s = Scene(3200)
    g = s.layer()
    app.window(g)
    app.hero(g, track)
    app.list_header(g)
    app.row(g, app.LIST_X, app.LIST_Y, app.LIST_W, 32, track, current=True)
    app.row(g, app.LIST_X, app.LIST_Y + 32, app.LIST_W, 32, track, held=True, grip=True)
    # A small phone too: its frame is thinner than its corners are round.
    app.phone(g, 27, 50)
    app.mini_player(g, 196, 350, 66, track)
    app.hand(g, 0, keys((0, 0), (1600, 9), (3200, 0)))
    s.check()


@pytest.mark.parametrize("shift", [0.0, 1 / 3, 0.5])
def test_a_spreading_ring_goes_back_unseen(shift: float) -> None:
    ring = spreading(4800, 1600, shift)
    scale, opacity = ring["scale"].keyframes, ring["opacity"].keyframes
    shrinks = [i for i, (a, b) in enumerate(zip(scale, scale[1:])) if b.value < a.value]
    assert len(shrinks) == 3
    for i in shrinks:
        assert scale[i + 1].easing == "hold"
        assert opacity[i].value == opacity[i + 1].value == 0
    Scene(4800).layer().group(**ring).circle(0, 0, 10, fill="#FFFFFF")
