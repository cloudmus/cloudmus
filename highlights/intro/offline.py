"""The playlist is saved track by track; then the internet goes, the music doesn't."""

from lib import app
from lib.lottie import Group, Scene, keys

DURATION = 8000
SAVE, EACH, GONE, OUT = 500, 620, 4200, 7300
ROWS = 5


def _mark(g: Group, x: float, y: float, i: int) -> None:
    """To be saved, being saved, saved."""
    start = SAVE + i * EACH
    done = start + EACH
    wait = g.group(x=x, y=y, opacity=keys((0, 1), (start, 1), (start + 80, 0), (OUT, 0), (OUT + 400, 1), (DURATION, 1)))
    wait.icon("file_download", 0, 0, 15, fill=app.INK3)
    ring = g.group(x=x, y=y, opacity=keys((0, 0), (start, 0), (start + 80, 1), (done, 1), (done + 100, 0), (DURATION, 0)))
    ring.circle(0, 0, 15, stroke=app.SURFACE4, width=2.4)
    ring.group(rotation=-90).arc(0, 0, 15, 0, keys((0, 1), (start, 1), (done, 359, "in_out_sine"), (DURATION - 1, 359), (DURATION, 1)),
                                 stroke=app.ACCENT, width=2.4)
    saved = g.group(x=x, y=y, scale=keys((0, 0.4), (done, 0.4), (done + 300, 1, "out_back"), (DURATION - 1, 1), (DURATION, 0.4)),
                    opacity=keys((0, 0), (done, 0), (done + 100, 1), (OUT, 1), (OUT + 400, 0), (DURATION, 0)))
    saved.circle(0, 0, 17, fill=app.ACCENT)
    saved.icon("check", 0, 0, 12, fill=app.ON_ACCENT)


def _list(g: Group, x: float, y: float, w: float, h: float) -> None:
    for i in range(ROWS):
        top = y + i * h
        if i == 0:
            g.rect(x, top, w, h, fill=app.SURFACE3)
        app.row(g, x, top, w - 24, h, i, current=i == 0)
        _mark(g, x + w - 17, top + h / 2, i)


def _no_internet(s: Scene, x: float, y: float) -> None:
    shown = keys((0, 0), (GONE, 0), (GONE + 150, 1), (OUT, 1), (OUT + 350, 0), (DURATION, 0))
    g = s.layer(opacity=shown).group(
        x=x, y=y,
        scale=keys((0, 0.5), (GONE, 0.5), (GONE + 450, 1, "out_back"), (DURATION - 1, 1), (DURATION, 0.5)))
    g.circle(1, 5, 78, fill=("#000000", 0.3))
    g.circle(0, 0, 78, fill="#FFFFFF")
    g.icon("cloud_off", 0, 0, 46, fill=app.ACCENT)


def computer() -> Scene:
    s = Scene(DURATION)
    g = s.layer().group(y=-4)
    app.window(g)
    app.hero(g, 0)
    app.list_header(g)
    _list(g, app.LIST_X, app.LIST_Y + 24, app.LIST_W, 32)
    _no_internet(s, -132, -128)
    return s


def phone() -> Scene:
    s = Scene(DURATION)
    w, h = 184, 346
    g = s.layer()
    app.phone(g, w, h)
    app.phone_header(g, w, -h / 2 + 38)
    _list(g, -w / 2 + 4, -h / 2 + 62, w - 8, 41)
    app.mini_player(g, w, h, 70, 0)
    app.phone_status(g, w, h)
    _no_internet(s, 94, -112)
    return s
