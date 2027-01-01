"""Pieces and motions for any scene; the app itself is drawn in ``app.py``."""

from __future__ import annotations

import math
from typing import Any

from .lottie import Group, Keys, Loop, keys, loop

ACCENT = "#FF6A45"
WHITE = "#FFFFFF"
GLASS = (WHITE, 0.16)
GLASS_EDGE = (WHITE, 0.38)

_BLACK = "#000000"
_POINTER_POLY = (
    (0.0, 0.0),
    (0.0, 17.0),
    (4.0, 13.4),
    (6.8, 19.6),
    (9.4, 18.4),
    (6.7, 12.4),
    (12.0, 12.0),
)


def floating(amplitude: float, period_ms: float = 3200, steps: int = 16) -> Loop:
    """Smooth up-and-down cosine drift."""
    return loop(lambda p: -amplitude * math.cos(2.0 * math.pi * p), period_ms, steps)


def spreading(
    duration_ms: int, period_ms: int, shift: float = 0.0, *, start: float = 0.42, peak: float = 0.9, steps: int = 10
) -> dict[str, Keys]:
    """A ring's ``scale`` and ``opacity`` as it spreads over and over, ``shift`` of a period ahead.

    It goes back to the start unseen: a ``loop()`` would show it shrink on
    the way from its last sample to the first.
    """
    frame = 1000 / 60
    scale: list[tuple] = []
    opacity: list[tuple] = []

    def add(t: float, phase: float, *easing: str) -> None:
        scale.append((t, start + (1 - start) * phase, *easing))
        opacity.append((t, peak * math.sin(math.pi * phase) if 0 < phase < 1 else 0.0))

    add(0, shift)
    for period in range(duration_ms // period_ms + 1):
        for step in range(steps + 1):
            t = (period + step / steps - shift) * period_ms
            if not 0 < t < duration_ms:
                continue
            if step == 0:
                add(t + frame, 0.0, "hold")
            else:
                add(t, step / steps)
    # It ends as it began.
    if shift:
        add(duration_ms, shift)
    else:
        add(duration_ms - frame, 1.0)
        add(duration_ms, 0.0, "hold")
    return {"scale": keys(*scale), "opacity": keys(*opacity)}


def glass_panel(
    g: Group,
    x: Any,
    y: Any,
    w: Any,
    h: Any,
    radius: Any = 14,
    *,
    fill: Any = GLASS,
    stroke: Any = GLASS_EDGE,
    width: Any = 1.5,
) -> None:
    """Draw a translucent glass rounded rectangle."""
    g.rect(x, y, w, h, radius=radius, fill=fill, stroke=stroke, width=width)


def badge(g: Group, icon: str, cx: Any, cy: Any, d: Any) -> Group:
    """Draw a white circular badge with an accent-coloured icon."""
    holder = g.group(x=cx, y=cy)
    holder.circle(0, 0, d, fill=WHITE)
    if isinstance(d, (int, float)):
        icon_size: Any = d * 0.52
    elif isinstance(d, Keys):
        icon_size = Keys(*((kf.time_ms, kf.value * 0.52, kf.easing) for kf in d.keyframes), jump=d.jump)
    else:
        assert isinstance(d, Loop)
        icon_size = Loop(lambda p, fn=d.fn: fn(p) * 0.52, d.period_ms, d.steps)
    holder.icon(icon, 0, 0, icon_size, fill=ACCENT)
    return holder


def pointer(g: Group, x: Any, y: Any) -> Group:
    """Draw a mouse pointer arrow in white with a thin dark outline."""
    ptr = g.group(x=x, y=y, scale=1.5)
    ptr.polyline(
        _POINTER_POLY,
        closed=True,
        fill=WHITE,
        stroke=(_BLACK, 150.0 / 255.0),
        width=1.0,
        cap="round",
        join="round",
    )
    return ptr


def tap_ripple(
    g: Group,
    cx: Any,
    cy: Any,
    at_ms: float,
    d: float = 72.0,
    *,
    duration_ms: float = 600.0,
) -> Group:
    """Draw an expanding fading tap ring starting at ``at_ms``."""
    end_ms = at_ms + duration_ms
    if at_ms <= 0:
        op_anim = keys((0.0, 0.9), (end_ms, 0.0, "linear"), jump=True)
        sc_anim = keys((0.0, 0.3), (end_ms, 1.0, "out_cubic"), jump=True)
    else:
        op_anim = keys((0.0, 0.0), (at_ms, 0.9, "hold"), (end_ms, 0.0, "linear"))
        sc_anim = keys((0.0, 0.3), (at_ms, 0.3), (end_ms, 1.0, "out_cubic"), jump=True)

    ring = g.group(x=cx, y=cy, scale=sc_anim, opacity=op_anim)
    ring.circle(0, 0, d, stroke=WHITE, width=2.5)
    return ring
