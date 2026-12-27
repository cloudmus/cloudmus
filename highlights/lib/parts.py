"""Reusable UI components and motion helpers for CloudMus highlight scenes.

Proportions and opacities follow ``core/src/Intro/Art.cpp`` (``sourceRow``,
``paintStart``, ``paintStartOnPhone``) on the 360x360 canvas.
"""

from __future__ import annotations

import math
from typing import Any

from .lottie import AnimValue, Group, Keys, Linear, Loop, Radial, keys, loop

ACCENT = "#FF6A45"
WHITE = "#FFFFFF"
GLASS = (WHITE, 0.16)
GLASS_EDGE = (WHITE, 0.38)

_BLACK = "#000000"
# What a row gives to its grip at the right end.
GRIP_ROOM = 34.0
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
    """Smooth up-and-down cosine drift matching ``Intro::floating``."""
    return loop(lambda p: -amplitude * math.cos(2.0 * math.pi * p), period_ms, steps)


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


def phone_frame(
    g: Group,
    x: float | None = None,
    y: float | None = None,
    w: float = 216,
    h: float = 342,
    radius: float = 22,
    *,
    header: bool = True,
) -> Group:
    """Draw a translucent phone outline matching ``paintStartOnPhone``."""
    px = -w / 2.0 if x is None else x
    py = -h / 2.0 if y is None else y
    unit = w / 216.0
    frame = g.group()
    glass_panel(frame, px, py, w, h, radius=radius, width=1.5 * unit)
    if header:
        frame.rect(
            px + 14.0 * unit,
            py + 18.0 * unit,
            w * 0.4,
            8.0 * unit,
            radius=4.0 * unit,
            fill=(WHITE, 0.7),
        )
    return frame


def window_frame(
    g: Group,
    x: float | None = None,
    y: float | None = None,
    w: float = 340,
    h: float = 238,
    radius: float = 14,
    *,
    sidebar: bool = True,
    transport: bool = True,
    playing: bool = False,
) -> Group:
    """Draw a translucent desktop player window matching ``paintStart``."""
    wx = -w / 2.0 if x is None else x
    wy = -h / 2.0 if y is None else y
    unit = w / 360.0
    frame = g.group()
    glass_panel(frame, wx, wy, w, h, radius=radius, width=1.5 * unit)

    bar_h = 46.0 * (h / 252.0) if transport else 0.0
    sidebar_w = w * 0.4
    divider = (WHITE, 0.22)

    if transport:
        bar_y = wy + h - bar_h
        frame.polyline([(wx, bar_y), (wx + w, bar_y)], stroke=divider, width=1.0, cap="butt")
        play_cx = wx + w * 0.5
        play_cy = bar_y + bar_h * 0.5
        frame.circle(play_cx, play_cy, 24.0 * unit, fill=WHITE)
        frame.icon("pause" if playing else "play_arrow", play_cx, play_cy, 16.0 * unit, fill=ACCENT)
        frame.icon("skip_previous", play_cx - 28.0 * unit, play_cy, 16.0 * unit, fill=WHITE)
        frame.icon("skip_next", play_cx + 28.0 * unit, play_cy, 16.0 * unit, fill=WHITE)

    if sidebar:
        sx = wx + sidebar_w
        frame.polyline([(sx, wy), (sx, wy + h - bar_h)], stroke=divider, width=1.0, cap="butt")

    return frame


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


# Album covers, told apart by their colours: pairs for a diagonal gradient.
_COVERS = (
    ("#FF8A5C", "#D93E1B"),
    ("#8C7BFF", "#4B34C9"),
    ("#4FD1C5", "#1F7A8C"),
    ("#FFD166", "#E07A1F"),
    ("#F78FB3", "#B23A6E"),
    ("#7FC8FF", "#2C5FB8"),
)


def _draw_cover(g: Group, x: float, y: float, side: float, index: int, radius: float | None = None) -> None:
    """Draw album cover number ``index``: a gradient with a note on it."""
    top, bottom = _COVERS[index % len(_COVERS)]
    g.rect(
        x, y, side, side,
        radius=side * 0.2 if radius is None else radius,
        fill=Linear(x, y, x + side, y + side, [(0, top), (1, bottom)]),
    )
    g.icon("music_note", x + side / 2, y + side / 2, side * 0.56, fill=(WHITE, 0.9))


# Outside track_row(), whose `cover` hides the name.
cover = _draw_cover


def track_row(
    g: Group,
    x: float,
    y: float,
    w: float,
    h: float,
    cover: Any,
    playing: bool = False,
    *,
    title: float = 0.82,
    artist: float = 0.55,
    grip: bool = False,
) -> Group:
    """Draw a track list row with rounded cover and title/artist bars (no text).

    ``cover``: a cover's number, a fill, or an icon's name. ``title`` and
    ``artist`` are the bars' lengths, a share of the room there is; ``grip``
    adds the mobile front's handle the row is moved by.
    """
    row = g.group()
    row.rect(x, y, w, h, radius=8.0, fill=(WHITE, 0.95 if playing else 0.12))

    side = min(h - 12.0, 34.0)
    cx = x + 8.0 + side * 0.5
    cy = y + h * 0.5
    cover_r = min(6.0, side * 0.25)

    if isinstance(cover, int):
        _draw_cover(row, x + 8.0, cy - side * 0.5, side, cover, cover_r)
    elif isinstance(cover, str) and not cover.startswith("#"):
        row.rect(x + 8.0, cy - side * 0.5, side, side, radius=cover_r, fill=ACCENT if playing else (WHITE, 0.22))
        row.icon(cover, cx, cy, side * 0.56, fill=WHITE)
    else:
        row.rect(x + 8.0, cy - side * 0.5, side, side, radius=cover_r, fill=cover)

    left = x + 8.0 + side + 8.0
    right = x + w - (GRIP_ROOM if grip else 8.0)
    avail = max(4.0, right - left)
    title_fill = (ACCENT, 1.0) if playing else (WHITE, 0.75)
    artist_fill = (ACCENT, 0.5) if playing else (WHITE, 0.4)

    row.rect(left, cy - 8.0, avail * title, 6.0, radius=3.0, fill=title_fill)
    row.rect(left, cy + 4.0, avail * artist, 5.0, radius=2.5, fill=artist_fill)
    if grip:
        for dy in (-5.0, 0.0, 5.0):
            row.rect(x + w - 24.0, cy + dy - 1.0, 14.0, 2.0, radius=1.0, fill=title_fill)
    return row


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


def _map_anim(val: Any, fn: Any) -> Any:
    if isinstance(val, Keys):
        return Keys(*((kf.time_ms, fn(kf.value), kf.easing) for kf in val.keyframes), jump=val.jump)
    if isinstance(val, Loop):
        return Loop(lambda p, orig=val.fn: fn(orig(p)), val.period_ms, val.steps)
    return fn(val)


def finger(g: Group, x: Any, y: Any, pressed: Any = False) -> Group:
    """Draw a soft white touch-point disc; ``pressed`` may be bool or animated 0..1."""
    if isinstance(pressed, AnimValue):
        scale_prop: Any = _map_anim(pressed, lambda v: 1.0 - 0.16 * v)
        opacity_prop: Any = _map_anim(pressed, lambda v: 0.72 + 0.28 * v)
    else:
        is_pressed = bool(pressed)
        scale_prop = 0.84 if is_pressed else 1.0
        opacity_prop = 1.0 if is_pressed else 0.72

    touch = g.group(x=x, y=y, scale=scale_prop, opacity=opacity_prop)
    touch.circle(
        0,
        0,
        34.0,
        fill=Radial(0, 0, 17.0, [(0.0, WHITE, 0.9), (0.5, WHITE, 0.45), (1.0, WHITE, 0.0)]),
    )
    # The thin dark edge tells it from a white row.
    touch.circle(0, 0, 18.0, fill=(WHITE, 0.9), stroke=(_BLACK, 0.4), width=1.2)
    return touch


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
