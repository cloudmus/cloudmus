"""A source is picked in the Library, signed in to, and its music is there."""

from lib import app
from lib.lottie import Group, Linear, Scene, keys
from lib.parts import pointer, tap_ripple

DURATION = 8000
PICK, SIGN, OUT = 1500, 3500, 7100
WARNING = "#D89A2B"
# The Library's order; the first is open to begin with, the last gets picked.
SOURCES = ("local-folder", "yandex-music", "youtube-music")
PICKED = 2


def _between(start: int, end: int, fade: int = 250):
    return keys((0, 0), (start, 0), (start + fade, 1), (end, 1), (end + fade, 0), (DURATION, 0))


def _until(start: int, back: int):
    """There but for the time between."""
    return keys((0, 1), (start, 1), (start + 200, 0), (back, 0), (back + 250, 1), (DURATION, 1))


def _way(*stops: tuple[int, float]):
    """From stop to stop, resting at each; ``stops``: (arrival, where)."""
    marks = [(0, stops[0][1])]
    for (_, before), (at, where) in zip(stops, stops[1:]):
        marks += [(at - 650, before), (at, where, "in_out_cubic")]
    return keys(*marks, (DURATION, stops[-1][1]))


def _logo(g: Group, index: int, cx: float, cy: float, d: float) -> None:
    """A source's logo in its own colours."""
    name = SOURCES[index]
    if name == "youtube-music":
        g.circle(cx, cy, d * 0.8, fill="#FFFFFF")
    g.icon(name, cx, cy, d, fill=dict(app.SOURCES)[name])


def _words(g: Group, x: float, cy: float, w: float, h: float, fill: object = app.INK) -> None:
    g.rect(x, cy - h / 2, w, h, radius=h / 2, fill=fill)


def _sign_in(g: Group, x: float, y: float, w: float) -> tuple[float, float]:
    """The card asking to sign in, and what the source can do under it; where the button is."""
    g.rect(x, y, w, 92, radius=8, fill=app.SURFACE2)
    _words(g, x + 9, y + 13, w * 0.62, 6)
    _words(g, x + 9, y + 25, w * 0.4, 4.5, app.INK2)
    g.rect(x + 9, y + 35, w - 18, 20, radius=6, fill=app.SURFACE4)
    for i in range(7):
        typed = keys((0, 0), (PICK + 900 + i * 110, 0), (PICK + 930 + i * 110, 1), (OUT + 300, 1), (OUT + 330, 0), (DURATION, 0))
        g.group(opacity=typed).circle(x + 18 + i * 7, y + 45, 4, fill=app.INK)
    g.rect(x + 9, y + 63, w - 18, 20, radius=10, fill=app.ACCENT)
    _words(g, x + w / 2 - 17, y + 73, 34, 5.5, app.ON_ACCENT)

    top = y + 100
    g.rect(x, top, w, 60, radius=8, fill=app.SURFACE2)
    _words(g, x + 9, top + 11, 48, 4.5, app.INK2)
    for line, chips in enumerate(((34, 42, 26), (26, 48, 30))):
        left = x + 9
        for chip in chips:
            g.rect(left, top + 20 + line * 18, chip, 13, radius=6.5, fill=app.SURFACE3, stroke=app.BORDER, width=0.8)
            _words(g, left + 7, top + 26.5 + line * 18, chip - 14, 3.5, app.INK2)
            left += chip + 5
    return x + w / 2, y + 73


# The local source's favorites: their colours, the picture on them.
_LOCAL = ((("#3F7BE8", "#2B3F9E"), "radio"), (("#B63A9E", "#4B35C8"), "smartphone"), (("#2FA54A", "#8CC63F"), "album"))


def _local_tile(g: Group, x: float, y: float, side: float, index: int) -> None:
    (top, bottom), icon = _LOCAL[index]
    g.rect(x, y, side, side, radius=5, fill=Linear(x, y, x + side, y + side, [(0, top), (1, bottom)]))
    g.icon(icon, x + side / 2, y + side / 2, side * 0.5, fill="#FFFFFF")


def _appear(s: Scene, dx: float, dy: float, order: int) -> Group:
    """What signing in brings: comes in ``order``-th, a little from below."""
    at = SIGN + 350 + order * 130
    return s.layer(opacity=_between(at, OUT)).group(
        x=dx, y=keys((0, dy + 12), (at, dy + 12), (at + 350, dy, "out_cubic"), (DURATION - 1, dy), (DURATION, dy + 12)))


def computer() -> Scene:
    s = Scene(DURATION)
    dy = -4
    g = s.layer().group(y=dy)
    app.window(g)
    x, y, side, row = -app.WINDOW_W / 2, app.LIST_Y, 98, 16.4
    left, w = x + side, app.WINDOW_W - side

    def line(i: int) -> float:
        return y + 11 + i * row

    # The sidebar: search, history, the sources with their playlists.
    for i, (name, width) in enumerate((("search", 26), ("history", 28))):
        g.icon(name, x + 18, line(i), 9, fill=app.INK2)
        _words(g, x + 28, line(i), width, 4.5)
    picked = 6
    rows = {2: 0, 5: 1, picked: 2}
    for i, index in rows.items():
        g.icon(SOURCES[index], x + 18, line(i), 10, fill=app.INK2)
        _words(g, x + 28, line(i), (42, 46, 50)[index], 5)
    g.icon("expand_more", x + 7, line(2), 9, fill=app.INK2)
    for i, width in ((3, 24), (4, 34)):
        _words(g, x + 28, line(i), width, 4.5, app.INK2)
    lit = s.layer(opacity=_between(PICK, OUT, 120)).group(y=dy)
    lit.rect(x + 0.6, line(picked) - row / 2, side - 0.6, row, fill=app.SURFACE4)
    lit.rect(x + side - 2, line(picked) - row / 2, 2, row, fill=app.ACCENT)
    lit.icon(SOURCES[PICKED], x + 18, line(picked), 10, fill=app.ACCENT)
    _words(lit, x + 28, line(picked), 50, 5, app.ACCENT)
    s.layer(opacity=_until(SIGN + 150, OUT)).group(y=dy).icon("warning", x + side - 11, line(picked), 9, fill=WARNING)
    tree = _appear(s, 0, dy, 0)
    tree.icon("expand_more", x + 7, line(picked), 9, fill=app.INK2)
    for i, width in enumerate((34, 40, 28, 44)):
        _words(tree, x + 28, line(picked + 1 + i), width, 4.5, app.INK2)

    # The rest of the window: nothing yet, then the source's page.
    g.rect(left, y, w, app.LIST_H, fill=app.SURFACE0)
    s.layer(opacity=_until(PICK, OUT + 200)).group(y=dy).icon("logo", left + w / 2, y + app.LIST_H / 2, 76)
    page = s.layer(opacity=_between(PICK + 150, OUT)).group(y=dy)
    page.icon("arrow_back", left + 14, y + 17, 11, fill=app.INK)
    page.circle(left + 36, y + 17, 22, fill=app.SURFACE2)
    _logo(page, PICKED, left + 36, y + 17, 17)
    _words(page, left + 53, y + 13, 66, 7)
    _words(page, left + 53, y + 23, 48, 4, app.INK3)
    page.icon("more_vert", left + w - 14, y + 17, 11, fill=app.INK)
    form = s.layer(clip=(left, y + dy, w, app.LIST_H, 0), opacity=_between(PICK + 200, SIGN + 80)).group(y=dy)
    bx, by = _sign_in(form, left + 10, y + 36, w - 40)

    cover, gap = 62, 9
    for i in range(6):
        col, line_ = i % 3, i // 3
        tile = _appear(s, 0, dy, i)
        tx, ty = left + 12 + col * (cover + gap), y + 38 + line_ * (cover + 14)
        app.cover(tile, tx, ty, cover, i, 5)
        _words(tile, tx, ty + cover + 5.5, (40, 48, 30, 44, 34, 50)[i], 4.5)

    over = s.layer().group(y=dy)
    first = (x + 62, line(picked) + 2)
    tap_ripple(over, *first, PICK, 56)
    tap_ripple(over, bx + 22, by, SIGN, 56)
    pointer(over, _way((0, 96), (PICK, first[0]), (SIGN, bx + 22), (SIGN + 1400, 96)),
            _way((0, 96), (PICK, first[1]), (SIGN, by), (SIGN + 1400, 96)))
    return s


def phone() -> Scene:
    s = Scene(DURATION)
    w, h, dx = 184, 346, -8
    g = s.layer().group(x=dx)
    app.phone(g, w, h)
    # The column of sources, along the screen's left edge to its rounded corner.
    x, y, column, cell = -w / 2 + 4, -h / 2 + 24, 29, 27
    bottom, r = h / 2 - 4, w * 0.13 - 4
    mid = x + column / 2
    g.path(f"M{x} {y}H{x + column}V{bottom}H{x + r}A{r} {r} 0 0 1 {x} {bottom - r}Z", fill=app.SURFACE1)
    g.icon("arrow_back", mid, y + cell / 2, 13, fill=app.INK)

    def middle(i: int) -> float:
        return y + cell * (i + 1.5)

    for i, name in enumerate(SOURCES):
        g.icon(name, mid, middle(i), 14, fill=app.INK)
    for i, name in enumerate(("search", "history", "tune", "cloudmus")):
        g.icon(name, mid, bottom - 82 + i * 20, 12, fill=app.INK)
    for i, shown in ((0, _until(PICK, OUT)), (PICKED, _between(PICK, OUT, 200))):
        lit = s.layer(opacity=shown).group(x=dx)
        lit.rect(x, middle(i) - cell / 2, column, cell, fill=app.SURFACE3)
        lit.rect(x + column - 1.8, middle(i) - cell / 2, 1.8, cell, fill=app.ACCENT)
        lit.icon(SOURCES[i], mid, middle(i), 14, fill=app.ACCENT)
    s.layer(opacity=_until(SIGN + 150, OUT)).group(x=dx).icon("warning", mid + 6, middle(PICKED) + 5, 8, fill=WARNING)

    left, room = x + column + 7, w - 8 - column - 14
    top = y + 34

    def header(to: Group, index: int, name: float) -> None:
        _logo(to, index, left + 8, y + 15, 17)
        _words(to, left + 21, y + 15, name, 8)
        to.icon("more_vert", left + room - 4, y + 15, 12, fill=app.INK)

    side, gap = (room - 7) / 2, 7
    local = s.layer(opacity=_until(PICK + 50, OUT + 150)).group(x=dx)
    header(local, 0, 58)
    _words(local, left, top, 42, 4.5, app.INK2)
    for i, name in enumerate((26, 48, 36)):
        tx, ty = left + i % 2 * (side + gap), top + 9 + i // 2 * (side + 20)
        _local_tile(local, tx, ty, side, i)
        _words(local, tx, ty + side + 6.5, name, 4.5)

    head = s.layer(opacity=_between(PICK + 200, OUT)).group(x=dx)
    header(head, PICKED, 72)
    form = s.layer(opacity=_between(PICK + 200, SIGN + 80)).group(x=dx)
    bx, by = _sign_in(form, left, top - 4, room)

    # Signed in: the favorites, the artists, the playlists.
    tiles = _appear(s, dx, 0, 0)
    _words(tiles, left, top, 42, 4.5, app.INK2)
    for i, name in enumerate((44, 38)):
        tx = left + i * (side + gap)
        app.cover(tiles, tx, top + 9, side, i, 5)
        _words(tiles, tx, top + 9 + side + 6.5, name, 4.5)
    under = top + side + 33
    artists = _appear(s, dx, 0, 2)
    _words(artists, left, under, 32, 4.5, app.INK2)
    d = (room - 2 * gap) / 3
    for i, name in enumerate((26, 32, 22)):
        tx = left + i * (d + gap)
        app.cover(artists, tx, under + 9, d, i + 2, d / 2)
        _words(artists, tx + (d - name) / 2, under + d + 15.5, name, 4)
    under += d + 32
    for i, name in enumerate((48, 60, 40)):
        line = _appear(s, dx, 0, 4 + i)
        if i == 0:
            _words(line, left, under, 64, 4.5, app.INK2)
        cy = under + 20 + i * 25
        app.cover(line, left, cy - 10, 20, i + 5, 4)
        _words(line, left + 28, cy - 4, name, 5)
        _words(line, left + 28, cy + 5, 24, 4, app.INK3)
        line.icon("star_border", left + room - 6, cy, 10, fill=app.INK2)

    over = s.layer().group(x=dx)
    app.phone_status(over, w, h)
    tap_ripple(over, mid, middle(PICKED), PICK, 50)
    tap_ripple(over, bx + 20, by, SIGN, 60)
    app.hand(s.layer(opacity=keys((0, 0), (500, 0), (800, 1), (SIGN + 500, 1), (SIGN + 800, 0), (DURATION, 0))).group(x=dx),
             _way((0, 84), (PICK, mid), (SIGN, bx + 20), (SIGN + 1100, 84)),
             _way((0, 84), (PICK, middle(PICKED)), (SIGN, by), (SIGN + 1100, 84)), 0.8)
    return s
