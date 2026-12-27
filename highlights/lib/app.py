"""CloudMus itself, drawn simply: its dark palette and its layout, no words.

Colours are the dark palette of ``fronts/desktop/src/Theme/Tokens.cpp`` and
``fronts/mobile/qml/Theme.qml``; what's where follows ``TrackRow.qml``,
``MainPage.qml`` and the desktop's main window. Titles are bars.
"""

from __future__ import annotations

import math
from typing import Any

from .lottie import Group, Linear, Radial, loop

SURFACE0 = "#14100D"
SURFACE1 = "#1C1714"
SURFACE2 = "#241E1A"
SURFACE3 = "#2E2621"
SURFACE4 = "#3A3029"
BORDER = "#4A3D34"
INK = "#F5EFEA"
INK2 = "#B4A89D"
INK3 = "#7C7167"
ACCENT = "#FF6A45"
ON_ACCENT = "#1C1006"

# What the generated background takes from a cover: base, and two glows.
AURAS = (
    ("#5A1F2E", "#E8703A", "#8E2C6B"),
    ("#1B2350", "#3E63D8", "#6B3FC0"),
    ("#4A2A12", "#D9952F", "#A8412B"),
    ("#0F3B3D", "#25A08D", "#2C5FB8"),
    ("#46163F", "#C23A8F", "#6A2BB0"),
    ("#2B2A55", "#8F86E8", "#D977A8"),
    ("#1D3A1E", "#6FB04A", "#1F7A6C"),
)


def _ground(g: Group, x: float, y: float, s: float, r: float, tops: list[tuple[float, float]], fill: Any) -> None:
    """A hill or a sea: from ``tops`` (shares of the cover) down to its rounded bottom."""
    pts = [(x + px * s, y + py * s) for px, py in tops]
    line = "L".join(f"{px:.2f} {py:.2f}" for px, py in pts)
    g.path(
        f"M{line}V{y + s - r:.2f}A{r:.2f} {r:.2f} 0 0 1 {x + s - r:.2f} {y + s:.2f}"
        f"H{x + r:.2f}A{r:.2f} {r:.2f} 0 0 1 {x:.2f} {y + s - r:.2f}Z",
        fill=fill,
    )


def cover(g: Group, x: float, y: float, s: float, index: int, radius: float | None = None) -> None:
    """Album cover ``index``, ``s`` across: a flat little picture of its own."""
    r = s * 0.2 if radius is None else radius
    i = index % len(AURAS)

    def sky(top: str, bottom: str) -> None:
        g.rect(x, y, s, s, radius=r, fill=Linear(x, y, x, y + s, [(0, top), (1, bottom)]))

    def at(px: float, py: float) -> tuple[float, float]:
        return x + px * s, y + py * s

    if i == 0:  # a sunset
        sky("#7A2E6E", "#FF9A4D")
        g.circle(*at(0.5, 0.56), s * 0.42, fill="#FFE0A3")
        _ground(g, x, y, s, r, [(0, 0.62), (1, 0.62)], "#5A1F4A")
        for k, w in enumerate((0.36, 0.24, 0.12)):
            g.rect(x + s * (0.5 - w / 2), y + s * (0.68 + k * 0.08), s * w, s * 0.035, radius=s * 0.017, fill="#FFB36B")
    elif i == 1:  # the moon over mountains
        sky("#16204F", "#4C6FE0")
        g.circle(*at(0.68, 0.3), s * 0.24, fill="#F3F0D8")
        _ground(g, x, y, s, r, [(0, 0.66), (0.3, 0.4), (0.55, 0.68), (0.75, 0.52), (1, 0.72)], "#2A3B8F")
        _ground(g, x, y, s, r, [(0, 0.84), (0.35, 0.66), (0.7, 0.88), (1, 0.76)], "#121A40")
    elif i == 2:  # a record
        sky("#F2D9A6", "#E8B45C")
        g.circle(*at(0.5, 0.5), s * 0.72, fill="#2B1B14")
        g.circle(*at(0.5, 0.5), s * 0.54, stroke="#5B4030", width=s * 0.02)
        g.circle(*at(0.5, 0.5), s * 0.28, fill="#D9482B")
        g.circle(*at(0.5, 0.5), s * 0.07, fill="#F2D9A6")
    elif i == 3:  # waves
        sky("#BDEFE0", "#58C9B9")
        for k, colour in enumerate(("#2FA59A", "#1F7F88", "#134F63")):
            top = 0.42 + 0.18 * k
            wave = [(p / 12, top + 0.055 * math.sin(p / 12 * 4 * math.pi + k * 1.9)) for p in range(13)]
            _ground(g, x, y, s, r, wave, colour)
    elif i == 4:  # a flower
        sky("#3B1447", "#8A2A78")
        for k in range(6):
            petal = g.group(x=x + s * 0.5, y=y + s * 0.5, rotation=60 * k)
            petal.rect(-s * 0.11, -s * 0.38, s * 0.22, s * 0.32, radius=s * 0.11, fill="#FF8FC1")
        g.circle(*at(0.5, 0.5), s * 0.2, fill="#FFD166")
    elif i == 5:  # a cloud
        sky("#8F86E8", "#F6B8CF")
        g.icon("cloud", *at(0.5, 0.52), s * 0.66, fill="#FFFFFF")
    else:  # hills
        sky("#D7F0C2", "#A9DB8A")
        g.circle(*at(0.28, 0.3), s * 0.2, fill="#FFF3B0")
        _ground(g, x, y, s, r, [(0, 0.6), (0.25, 0.5), (0.55, 0.62), (0.8, 0.5), (1, 0.56)], "#5FA047")
        _ground(g, x, y, s, r, [(0, 0.8), (0.3, 0.72), (0.65, 0.82), (1, 0.7)], "#2F6B3A")


def _mix(a: str, b: str, share: float) -> str:
    """``share`` of ``b`` over ``a``."""
    pairs = zip(bytes.fromhex(a[1:]), bytes.fromhex(b[1:]))
    return "#" + "".join(f"{round(x + (y - x) * share):02X}" for x, y in pairs)


def aura(g: Group, x: float, y: float, w: float, h: float, index: int, radius: float = 0) -> None:
    """The player's background: the cover's colours, flowing across it.

    One opaque gradient: glows laid over one another look closer to the app's,
    but over an area this large each costs a slow device more than the rest
    of the picture.
    """
    base, warm, cold = AURAS[index % len(AURAS)]
    g.rect(x, y, w, h, radius=radius, fill=Linear(
        x + w * 0.15, y, x + w * 0.85, y + h, [(0, _mix(base, warm, 0.8)), (0.5, _mix(_mix(base, warm, 0.3), cold, 0.3)), (1, _mix(base, cold, 0.75))]))


def bars(g: Group, cx: float, cy: float, side: float, colour: Any = "#FFFFFF", period_ms: int = 800) -> None:
    """The equalizer that marks what plays, moving."""
    step = side / 3
    for i, (beats, start) in enumerate(((1, 0.0), (2, 0.35), (1, 0.6))):
        bar = g.group(x=cx + (i - 1) * step, y=cy + side / 2, scale=loop(
            lambda p, b=beats, o=start: (1.0, 0.25 + 0.75 * abs(math.sin(math.pi * (p * b + o)))), period_ms, 8))
        bar.rect(-step * 0.3, -side, step * 0.6, side, radius=step * 0.3, fill=colour)


# Titles' and artists' lengths, for the rows not to look stamped.
_WORDS = ((0.62, 0.4), (0.8, 0.52), (0.5, 0.34), (0.7, 0.42), (0.56, 0.5), (0.76, 0.36), (0.44, 0.3))


def row(
    g: Group, x: float, y: float, w: float, h: float, track: int, *, current: bool = False, held: bool = False,
    grip: bool = False,
) -> None:
    """Track ``track`` in the list; ``held``: lifted off it by whoever moves it."""
    if held:
        g.rect(x + 1, y + 4, w - 2, h, radius=7, fill=("#000000", 0.35))
        g.rect(x, y, w, h, radius=7, fill=SURFACE4, stroke=BORDER, width=1)
    elif current:
        g.rect(x, y, w, h, fill=SURFACE3)
    if current:
        g.rect(x, y + 5, 2.5, h - 10, radius=1.25, fill=ACCENT)
    side = h - 9
    cy = y + h / 2
    cover(g, x + 8, cy - side / 2, side, track, side * 0.22)
    if current:
        g.rect(x + 8, cy - side / 2, side, side, radius=side * 0.22, fill=("#000000", 0.5))
        bars(g, x + 8 + side / 2, cy, side * 0.44)
    left = x + 8 + side + 9
    # The grip, then the track's length before it.
    right = x + w - (28 if grip else 8)
    g.rect(right - 15, cy - 2, 15, 4, radius=2, fill=INK3)
    room = right - 24 - left
    title, artist = _WORDS[track % len(_WORDS)]
    g.rect(left, cy - 8, room * title, 5.5, radius=2.75, fill=ACCENT if current else INK)
    g.rect(left, cy + 3.5, room * artist, 4.5, radius=2.25, fill=INK3)
    if grip:
        for dy in (-3.0, 3.0):
            g.rect(x + w - 21, cy + dy - 1, 13, 2, radius=1, fill=INK2 if held else INK3)


def seek(g: Group, x: float, y: float, w: float, share: float) -> None:
    """The seek bar: played in the accent, and its handle."""
    g.rect(x, y - 1.25, w, 2.5, radius=1.25, fill=("#FFFFFF", 0.35))
    g.rect(x, y - 1.25, w * share, 2.5, radius=1.25, fill=ACCENT)
    g.circle(x + w * share, y, 7, fill="#FFFFFF")


def pause_button(g: Group, cx: float, cy: float, d: float) -> None:
    """The one round accent button there is."""
    g.circle(cx, cy, d, fill=ACCENT)
    g.icon("pause", cx, cy, d * 0.6, fill=ON_ACCENT)


def controls(g: Group, cx: float, cy: float, d: float, gap: float) -> None:
    """Back, pause, on."""
    pause_button(g, cx, cy, d)
    g.icon("skip_previous", cx - gap, cy, d * 0.6, fill=INK)
    g.icon("skip_next", cx + gap, cy, d * 0.6, fill=INK)


def phone(g: Group, w: float, h: float, fill: Any = SURFACE0) -> None:
    """A phone around its origin, its screen empty; ``w`` and ``h`` with the body."""
    r = w * 0.13
    g.rect(-w / 2 + 2, -h / 2 + 6, w, h, radius=r, fill=("#000000", 0.3))
    g.rect(-w / 2, -h / 2, w, h, radius=r, fill="#0A0807", stroke="#6B5B50", width=1.4)
    # A small one has a thinner frame, or there would be no screen.
    b = min(4.0, w * 0.1)
    g.rect(-w / 2 + b, -h / 2 + b, w - 2 * b, h - 2 * b, radius=max(1.0, r - b), fill=fill)


def phone_status(g: Group, w: float, h: float) -> None:
    """What a phone has at its top and bottom, over whatever's on the screen."""
    top = -h / 2 + 13
    g.rect(-w / 2 + 17, top - 2, 14, 4, radius=2, fill=INK)
    g.circle(0, top, 6, fill="#000000")
    g.rect(w / 2 - 33, top - 3, 13, 6, radius=2, fill=INK)
    g.rect(-w * 0.14, h / 2 - 9, w * 0.28, 2, radius=1, fill=INK)


def phone_header(g: Group, w: float, y: float) -> None:
    """The main page's bar: the source, the playlist, search."""
    x = -w / 2 + 16
    g.icon("logo", x + 9, y, 19)
    g.rect(x + 25, y - 7, 62, 5.5, radius=2.75, fill=INK)
    g.rect(x + 25, y + 3, 40, 4.5, radius=2.25, fill=INK3)
    g.icon("search", w / 2 - 38, y, 14, fill=INK)
    g.icon("more_vert", w / 2 - 20, y, 14, fill=INK)


def mini_player(g: Group, w: float, h: float, height: float, track: int) -> None:
    """The phone's player at the bottom of its lists. ``w``, ``h``: the phone's."""
    x, y, inner = -w / 2 + 4, h / 2 - 4 - height, w - 8
    r = w * 0.13 - 4
    base, warm, _ = AURAS[track % len(AURAS)]
    g.path(
        f"M{x} {y}H{x + inner}V{y + height - r}A{r} {r} 0 0 1 {x + inner - r} {y + height}"
        f"H{x + r}A{r} {r} 0 0 1 {x} {y + height - r}Z",
        fill=Linear(x, y + height, x + inner, y, [(0, base), (1, warm)]),
    )
    g.rect(x, y - 1, inner, 2, fill=("#FFFFFF", 0.35))
    g.rect(x, y - 1, inner * 0.36, 2, fill=ACCENT)
    cover(g, x + 9, y + 9, 25, track, 6)
    g.rect(x + 42, y + 13, 74, 5.5, radius=2.75, fill="#FFFFFF")
    g.rect(x + 42, y + 24, 44, 4.5, radius=2.25, fill=("#FFFFFF", 0.6))
    cy = y + 47
    for name, share in (("favorite_border", 0.12), ("skip_previous", 0.31), ("pause", 0.5), ("skip_next", 0.69), ("repeat", 0.88)):
        g.icon(name, x + inner * share, cy, 17, fill="#FFFFFF")


# The desktop window and what's in it, around the origin.
WINDOW_W, WINDOW_H = 344, 252
TITLE_H, TRANSPORT_H = 20, 44
LIST_X = -32
LIST_Y = -WINDOW_H / 2 + TITLE_H
LIST_W = WINDOW_W / 2 - LIST_X
LIST_H = WINDOW_H - TITLE_H - TRANSPORT_H


def window(g: Group) -> None:
    """The main window without its list and hero: the frame, the title, the transport."""
    x, y = -WINDOW_W / 2, -WINDOW_H / 2
    g.rect(x + 2, y + 7, WINDOW_W, WINDOW_H, radius=11, fill=("#000000", 0.3))
    g.rect(x, y, WINDOW_W, WINDOW_H, radius=11, fill=SURFACE1, stroke=BORDER, width=1.2)
    g.icon("logo", x + 14, y + TITLE_H / 2, 12)
    g.rect(-22, y + TITLE_H / 2 - 2.5, 44, 5, radius=2.5, fill=INK2)
    for i, name in enumerate(("expand_more", "expand_less", "close")):
        g.icon(name, -x - 42 + i * 15, y + TITLE_H / 2, 11, fill=INK2)
    top = y + WINDOW_H - TRANSPORT_H
    g.rect(x, top, WINDOW_W, 1, fill=SURFACE3)
    controls(g, x + 48, top + 16, 23, 25)
    for i, name in enumerate(("favorite_border", "playlist_add", "file_download")):
        g.icon(name, x + 112 + i * 22, top + 16, 13, fill=INK2)
    seek(g, x + 18, top + 35, 252, 0.3)
    g.icon("volume_up", -x - 58, top + 35, 11, fill=INK2)
    g.rect(-x - 47, top + 34, 32, 2, radius=1, fill=INK2)


def hero(g: Group, track: int) -> None:
    """The big cover on its background, left of the list."""
    x = -WINDOW_W / 2 + 0.6
    w = LIST_X - x
    aura(g, x, LIST_Y, w, LIST_H, track)
    side = 92
    cx = x + w / 2
    cover(g, cx - side / 2, LIST_Y + 24, side, track, 9)
    g.rect(cx - 40, LIST_Y + 130, 80, 8, radius=4, fill="#FFFFFF")
    g.rect(cx - 25, LIST_Y + 146, 50, 6, radius=3, fill=("#FFFFFF", 0.6))


def list_header(g: Group) -> None:
    g.rect(LIST_X + 10, LIST_Y + 9, 58, 6, radius=3, fill=INK)
    g.rect(LIST_X + 74, LIST_Y + 9.5, 12, 5, radius=2.5, fill=INK3)
    g.icon("search", LIST_X + LIST_W - 15, LIST_Y + 12, 12, fill=INK2)


def hand(g: Group, x: Any, y: Any, pressed: Any = 1.0) -> Group:
    """A pointing hand, its fingertip at ``x``, ``y``; ``pressed``: its scale."""
    at = g.group(x=x, y=y, rotation=-14, scale=pressed)
    skin, shade, line = "#FFD9BF", "#F0B492", "#5A3426"
    # The sleeve, the palm, the thumb, the folded fingers, the pointing one:
    # (x, y, w, h, radius, turn, colour), the outline of all of them first.
    parts = (
        (-3, 84, 45, 40, 6, 0, ACCENT),
        (-7, 43, 51, 49, 17, 0, skin),
        (-19, 40, 17, 40, 8.5, -24, skin),
        (32, 37, 13, 27, 6.5, 0, skin),
        (20, 32, 14, 30, 7, 0, skin),
        (7.5, 29, 14, 32, 7, 0, skin),
        (-8, -8, 16, 68, 8, 0, skin),
    )

    def part(to: Group, p: tuple, **paint: Any) -> None:
        px, py, pw, ph, pr, turn, _ = p
        cx, cy = px + pw / 2, py + ph / 2
        to.group(x=cx, y=cy, rotation=turn).rect(-pw / 2, -ph / 2, pw, ph, radius=pr, **paint)

    for p in parts:
        part(at, p, fill=line, stroke=line, width=3.2)
    for p in parts:
        part(at, p, fill=p[6])
    # Folds between the fingers, the nail, the cuff.
    for fx in (20.8, 33):
        at.polyline([(fx, 42), (fx, 58)], stroke=shade, width=1.6)
    at.polyline([(8, 38), (8, 60)], stroke=shade, width=1.6)
    at.rect(-4.5, -5, 9, 10, radius=4, fill="#FFF1E6")
    at.rect(-5, 83, 49, 9, radius=4, fill="#FFFFFF")
    return at


# The sources, by their backends' ids, and the colours they're known by.
SOURCES = (("youtube-music", "#FF4E45"), ("yandex-music", "#FFCC33"), ("local-folder", ACCENT))


def source(g: Group, cx: float, cy: float, d: float, index: int) -> None:
    """Source ``index``'s own icon on a dark disc."""
    name, colour = SOURCES[index]
    g.circle(cx, cy, d, fill=SURFACE0, stroke=BORDER, width=1.2)
    # The folder is square, the services are round.
    g.icon(name, cx, cy, d * (0.52 if name == "local-folder" else 0.7), fill=colour)


def source_row(g: Group, x: float, y: float, w: float, h: float, index: int, *, lit: bool = False) -> None:
    """A source in the Library or the sidebar; ``lit``: the one picked."""
    if lit:
        g.rect(x, y, w, h, radius=8, fill=SURFACE4)
        g.rect(x, y + 6, 3, h - 12, radius=1.5, fill=ACCENT)
    d = h - 10
    source(g, x + 9 + d / 2, y + h / 2, d, index)
    left = x + 9 + d + 9
    room = x + w - 10 - left
    g.rect(left, y + h / 2 - 7.5, room * (0.86, 0.96, 0.7)[index], 5.5, radius=2.75, fill=ACCENT if lit else INK)
    g.rect(left, y + h / 2 + 3, room * (0.5, 0.42, 0.56)[index], 4.5, radius=2.25, fill=INK3)
