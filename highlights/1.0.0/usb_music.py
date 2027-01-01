"""A USB drive goes into a car's dashboard: it comes up on the head unit's screen, opens and plays."""

from lib import app
from lib.lottie import Group, Linear, Scene, keys
from lib.parts import tap_ripple

SEED = "CloudMus · USB"

DURATION = 8000
PLUGGED, SHOWN, TAP, OPEN = 1200, 1500, 3000, 3200
PICK, PLAYS = 4600, 4800
OUT, RESET = 6900, 7300
# The head unit's screen: the player at its left, the list at its right.
X, Y, W, H = -150, -160, 300, 172
HERO = 116
LIST_X, LIST_Y, LIST_W = X + HERO, Y + 24, W - HERO
ROW = 29.6
# The socket, under the vents.
SOCKET = 103
METAL, EDGE = "#8B8682", "#B9B3AD"


def _between(start: int, end: int, fade: int = 260):
    return keys((0, 0), (start, 0), (start + fade, 1), (end, 1), (end + fade, 0), (DURATION, 0))


def _dashboard(g: Group) -> None:
    g.rect(-174, -130, 348, 302, radius=26, fill=app.SURFACE2, stroke=app.BORDER, width=1.2)
    # The console the screen stands on, silver at its sides.
    g.path("M-104 0H104L88 138A12 12 0 0 1 76 149H-76A12 12 0 0 1 -88 138Z", fill=Linear(-104, 0, 104, 0, [
        (0, METAL), (0.08, EDGE), (0.5, METAL), (0.92, EDGE), (1, METAL)]))
    g.path("M-93 0H93L79 132A8 8 0 0 1 71 139H-71A8 8 0 0 1 -79 132Z", fill=app.SURFACE0)
    for side in (-1, 1):
        cx = side * 42
        g.rect(cx - 38, 24, 76, 36, radius=9, fill="#0A0807", stroke=METAL, width=1.8)
        for i in range(3):
            g.rect(cx - 31, 32 + i * 8.5, 62, 3, radius=1.5, fill=app.SURFACE4)
        g.rect(cx - 2, 29, 4, 26, radius=2, fill=METAL)
    for i in range(8):
        g.rect(-67.5 + i * 17.5, 70, 12.5, 5, radius=2, fill=app.ACCENT if i == 0 else app.SURFACE4)
    g.rect(-70, 85, 140, 42, radius=9, fill=app.SURFACE1)
    g.rect(-17, SOCKET - 8, 34, 15, radius=4, fill=app.SURFACE4)
    g.rect(-11, SOCKET - 4, 22, 7, radius=1.5, fill="#000000", stroke=METAL, width=1)
    g.icon("usb_drive", 37, SOCKET, 13, fill=app.INK3)


def _wheel(g: Group) -> None:
    """Its rim, and a spoke: the rest is off the picture."""
    g.polyline([(-200, 128), (-98, 120)], stroke="#0E0B09", width=27)
    g.polyline([(-200, 128), (-98, 120)], stroke=app.SURFACE3, width=20)
    g.circle(-196, 132, 204, stroke="#0E0B09", width=21)
    g.circle(-196, 132, 204, stroke=app.SURFACE4, width=14)


def _screen(g: Group) -> None:
    g.rect(X - 7 + 2, Y - 7 + 6, W + 14, H + 14, radius=13, fill=("#000000", 0.35))
    g.rect(X - 7, Y - 7, W + 14, H + 14, radius=13, fill="#060504", stroke="#6B5B50", width=1.4)
    g.rect(X, Y, W, H, fill=app.SURFACE0)


def _player(g: Group, track: int) -> None:
    app.aura(g, X, Y, HERO, H, track)
    cx, side = X + HERO / 2, 74
    app.cover(g, cx - side / 2, Y + 15, side, track, 8)
    g.rect(cx - 35, Y + 101, 70, 6.5, radius=3.25, fill="#FFFFFF")
    g.rect(cx - 22, Y + 113, 44, 5, radius=2.5, fill=("#FFFFFF", 0.6))
    app.seek(g, cx - 42, Y + 130, 84, 0.3)
    app.controls(g, cx, Y + 151, 25, 29)


def _entry(g: Group, y: float, icon: str, colour: str, title: float, more: float, lit: bool = False) -> None:
    """A playlist or a folder."""
    if lit:
        g.rect(LIST_X, y, LIST_W, ROW, fill=app.SURFACE3)
    g.rect(LIST_X + 8, y + 4, 21.6, 21.6, radius=5, fill=colour)
    g.icon(icon, LIST_X + 18.8, y + ROW / 2, 15, fill="#FFFFFF")
    g.rect(LIST_X + 39, y + 8, title, 5.5, radius=2.75, fill=app.INK)
    g.rect(LIST_X + 39, y + 18, more, 4.5, radius=2.25, fill=app.INK3)


def _drive(g: Group) -> None:
    """Its plug up, at the origin."""
    g.rect(-9, 0, 18, 18, radius=1.5, fill="#C9CED6", stroke="#8A919C", width=1.2)
    for x in (-4.5, 4.5):
        g.rect(x - 1.75, 5, 3.5, 4, radius=0.8, fill="#6A707A")
    g.rect(-13, 20, 30, 50, radius=7, fill=("#000000", 0.35))
    g.rect(-15, 16, 30, 50, radius=7, fill=app.ACCENT, stroke="#FFB59E", width=1.2)
    g.icon("music_note", 0, 39, 20, fill=app.ON_ACCENT)


def phone() -> Scene:
    s = Scene(DURATION)
    _dashboard(s.layer())
    # Within the dashboard.
    _wheel(s.layer(clip=(-173, -129, 346, 300, 25)))
    g = s.layer()
    _screen(g)
    _player(g, 0)

    # What's past the socket's edge is inside it.
    drive = s.layer(clip=(-40, SOCKET, 80, 180 - SOCKET, 0), opacity=keys(
        (0, 0), (150, 0), (400, 1), (RESET, 1), (RESET + 350, 0), (DURATION, 0)))
    _drive(drive.group(y=keys(
        (0, SOCKET + 40), (450, SOCKET + 40), (PLUGGED, SOCKET - 14, "in_out_cubic"), (OUT + 50, SOCKET - 14),
        (RESET + 350, SOCKET + 40, "in_cubic"), (DURATION, SOCKET + 40))))

    head = s.layer()
    head.rect(LIST_X + 10, Y + 9, 56, 6, radius=3, fill=app.INK)
    head.icon("search", X + W - 32, Y + 12, 12, fill=app.INK2)
    head.icon("more_vert", X + W - 14, Y + 12, 12, fill=app.INK2)

    room = (LIST_X, LIST_Y, LIST_W, H - 24, 0)
    # The playlists: the drive's comes in on top and pushes the rest down.
    lists = s.layer(clip=room, opacity=keys((0, 1), (OPEN, 1), (OPEN + 250, 0), (RESET, 0), (RESET + 300, 1), (DURATION, 1)))
    down = lists.group(y=keys((0, 0), (SHOWN, 0), (SHOWN + 400, ROW, "in_out_cubic"), (RESET - 50, ROW), (RESET - 49, 0), (DURATION, 0)))
    for i, (icon, colour, title, more) in enumerate((
            ("favorite", "#C23A8F", 62, 40), ("radio", "#3E63D8", 84, 50), ("playlist_play", "#25A08D", 54, 36),
            ("playlist_play", "#8F86E8", 72, 44), ("playlist_play", "#6FB04A", 60, 38))):
        _entry(down, LIST_Y + i * ROW, icon, colour, title, more)
    fresh = lists.group(
        x=keys((0, -40), (SHOWN + 150, -40), (SHOWN + 550, 0, "out_cubic"), (RESET - 50, 0), (RESET - 49, -40), (DURATION, -40)),
        opacity=keys((0, 0), (SHOWN + 150, 0), (SHOWN + 450, 1), (RESET - 50, 1), (RESET - 49, 0), (DURATION, 0)))
    _entry(fresh, LIST_Y, "usb_drive", app.ACCENT, 76, 48, lit=True)

    # What's on it: its folders, then tracks.
    inside = s.layer(clip=room, opacity=_between(OPEN + 100, OUT))
    for i, (title, more) in enumerate(((70, 30), (52, 30))):
        _entry(inside, LIST_Y + i * ROW, "folder", "#D9952F", title, more)
    for i, track in enumerate((3, 4, 2)):
        app.row(inside, LIST_X, LIST_Y + (2 + i) * ROW, LIST_W, ROW, track)
    playing = s.layer(opacity=_between(PLAYS, OUT))
    _player(playing, 4)
    y = LIST_Y + 3 * ROW
    playing.rect(LIST_X, y, LIST_W, ROW, fill=app.SURFACE0)
    app.row(playing, LIST_X, y, LIST_W, ROW, 4, current=True)

    over = s.layer()
    tx, ty1, ty2 = LIST_X + 112, LIST_Y + ROW / 2, LIST_Y + 3.5 * ROW
    tap_ripple(over, tx, ty1, TAP, 50)
    tap_ripple(over, tx, ty2, PICK, 50)
    hand = s.layer(opacity=keys((0, 0), (TAP - 900, 0), (TAP - 650, 1), (PICK + 500, 1), (PICK + 800, 0), (DURATION, 0)))
    app.hand(hand,
             keys((0, tx + 40), (TAP - 900, tx + 40), (TAP - 100, tx, "in_out_cubic"), (PICK + 250, tx), (PICK + 850, tx + 40, "in_out_cubic"),
                  (DURATION, tx + 40)),
             keys((0, ty1 + 60), (TAP - 900, ty1 + 60), (TAP - 100, ty1, "in_out_cubic"), (TAP + 350, ty1), (PICK - 150, ty2, "in_out_cubic"),
                  (PICK + 250, ty2), (PICK + 850, ty2 + 30, "in_out_cubic"), (PICK + 851, ty1 + 60), (DURATION, ty1 + 60)),
             0.85)
    return s
