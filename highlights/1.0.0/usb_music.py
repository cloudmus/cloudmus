"""A USB drive goes into a car's dashboard: it comes up in the Library, opens and plays."""

from lib import app
from lib.lottie import Group, Linear, Scene, keys
from lib.parts import tap_ripple

SEED = "CloudMus · USB"

DURATION = 8000
PLUGGED, SHOWN, TAP, OPEN = 1200, 1500, 3000, 3200
PICK, PLAYS, OUT = 4700, 4900, 6900
# The Library goes back to having no drive while the player covers it.
RESET = 6200
# The head unit's screen.
X, Y, W, H = -150, -160, 300, 172
# The Library: the sources at its left, then the picked one's playlists.
SOURCES_W = 54
LIST_X, LIST_W = X + SOURCES_W, W - SOURCES_W
LIST_Y, ENTRY = Y + 42, 26
# The drive's place, after the music folder.
DRIVE = 1
# The drive's page: its header, its folders, its tracks.
BAR, LINE = 38, 26.8
# The main screen: the player at its left, the queue at its right.
HERO, ROW = 116, 29.6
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


def _tile(g: Group, x: float, y: float, side: float, icon: str, colours: tuple[str, str]) -> None:
    """A cover made up for what has none: its icon on a gradient."""
    g.rect(x, y, side, side, radius=side * 0.2, fill=Linear(x, y, x + side, y + side, [(0, colours[0]), (1, colours[1])]))
    g.icon(icon, x + side / 2, y + side / 2, side * 0.66, fill="#FFFFFF")


DRIVE_COLOURS = ("#FF8A5C", "#C23A3A")


def _entry(g: Group, x: float, y: float, w: float, h: float, icon: str, colours: tuple[str, str], title: float, more: float,
           mark: str) -> None:
    """A playlist or a folder, ``mark`` at its end."""
    side = h - 7
    _tile(g, x + 9, y + 3.5, side, icon, colours)
    left, cy = x + 9 + side + 9, y + h / 2
    g.rect(left, cy - 7.5, title, 5.5, radius=2.75, fill=app.INK)
    g.rect(left, cy + 2.5, more, 4.5, radius=2.25, fill=app.INK3)
    g.icon(mark, x + w - 15, cy, 11, fill=app.INK2)


def _library(s: Scene) -> None:
    g = s.layer()
    g.rect(X, Y, W, H, fill=app.SURFACE0)
    g.rect(X, Y, SOURCES_W, H, fill=app.SURFACE1)
    g.icon("arrow_back", X + 14, Y + 14, 12, fill=app.INK)
    for i, (name, _) in enumerate(app.SOURCES):
        y, picked = Y + 28 + i * 24, name == "local-folder"
        if picked:
            g.rect(X, y, SOURCES_W, 24, fill=app.SURFACE3)
            g.rect(X + SOURCES_W - 2, y, 2, 24, fill=app.ACCENT)
        colour = app.ACCENT if picked else app.INK
        g.icon(name, X + 14, y + 12, 12, fill=colour)
        g.rect(X + 25, y + 9.5, (20, 22, 16)[i], 5, radius=2.5, fill=app.INK)
    for i, name in enumerate(("search", "history", "tune")):
        g.icon(name, X + 12 + i * 15, Y + H - 13, 10, fill=app.INK2)
    g.icon("local-folder", LIST_X + 17, Y + 15, 14, fill=app.ACCENT)
    g.rect(LIST_X + 30, Y + 11.5, 46, 7, radius=3.5, fill=app.INK)
    g.icon("more_vert", X + W - 15, Y + 15, 12, fill=app.INK2)
    g.rect(LIST_X + 10, Y + 31, 74, 4, radius=2, fill=app.INK3)

    # The drive's row comes in after the first, and the rest make way.
    room = s.layer(clip=(LIST_X, LIST_Y - 2, LIST_W, H - 40, 0))
    down = room.group(y=keys((0, 0), (SHOWN, 0), (SHOWN + 400, ENTRY, "in_out_cubic"), (RESET, ENTRY), (RESET + 1, 0), (DURATION, 0)))
    for i, (icon, colours, title, more) in enumerate((
            ("folder", ("#D9952F", "#8A4B1E"), 62, 40), ("file_download", ("#3E63D8", "#1B2350"), 84, 50),
            ("playlist_play", ("#25A08D", "#0F3B3D"), 54, 36), ("playlist_play", ("#8F86E8", "#4A2F8A"), 72, 44),
            ("playlist_play", ("#6FB04A", "#1D3A1E"), 60, 38))):
        _entry(room if i < DRIVE else down, LIST_X, LIST_Y + i * ENTRY, LIST_W, ENTRY, icon,
               colours, title, more, "star_border")
    fresh = room.group(
        x=keys((0, -40), (SHOWN + 150, -40), (SHOWN + 550, 0, "out_cubic"), (RESET, 0), (RESET + 1, -40), (DURATION, -40)),
        opacity=keys((0, 0), (SHOWN + 150, 0), (SHOWN + 450, 1), (RESET, 1), (RESET + 1, 0), (DURATION, 0)))
    y = LIST_Y + DRIVE * ENTRY
    # Lit as it comes, for the eye to find it.
    fresh.rect(LIST_X + 4, y, LIST_W - 8, ENTRY, radius=6, fill=(app.ACCENT, keys(
        (0, 0.35), (SHOWN + 900, 0.35), (SHOWN + 1400, 0), (RESET + 1, 0), (RESET + 2, 0.35), (DURATION, 0.35))))
    _entry(fresh, LIST_X, y, LIST_W, ENTRY, "usb_drive", DRIVE_COLOURS, 76, 52, "star_border")


def _drive_page(g: Group) -> None:
    g.rect(X, Y, W, H, fill=app.SURFACE0)
    g.rect(X, Y, W, BAR, fill=Linear(X, Y, X + W, Y + BAR, [(0, "#B5432F"), (0.5, "#4A1A16"), (1, "#8A3A2A")]))
    g.icon("arrow_back", X + 13, Y + BAR / 2, 12, fill="#FFFFFF")
    _tile(g, X + 26, Y + 5, 28, "usb_drive", DRIVE_COLOURS)
    g.rect(X + 62, Y + 9, 72, 7, radius=3.5, fill="#FFFFFF")
    g.rect(X + 62, Y + 21, 44, 5, radius=2.5, fill=("#FFFFFF", 0.6))
    g.circle(X + W - 22, Y + BAR / 2, 27, fill=app.ACCENT)
    g.icon("play_arrow", X + W - 22, Y + BAR / 2, 18, fill=app.ON_ACCENT)
    for i, (title, more) in enumerate(((70, 34), (52, 30))):
        _entry(g, X, Y + BAR + i * LINE, W, LINE, "folder", ("#D9952F", "#8A4B1E"), title, more, "chevron_right")
    for i, track in enumerate((3, 4, 2)):
        app.row(g, X, Y + BAR + (2 + i) * LINE, W, LINE, track)


def _main(g: Group) -> None:
    g.rect(X, Y, W, H, fill=app.SURFACE0)
    app.aura(g, X, Y, HERO, H, 3)
    cx, side = X + HERO / 2, 74
    app.cover(g, cx - side / 2, Y + 15, side, 3, 8)
    g.rect(cx - 35, Y + 101, 70, 6.5, radius=3.25, fill="#FFFFFF")
    g.rect(cx - 22, Y + 113, 44, 5, radius=2.5, fill=("#FFFFFF", 0.6))
    app.seek(g, cx - 42, Y + 130, 84, 0.06)
    app.controls(g, cx, Y + 151, 25, 29)
    left = X + HERO
    g.rect(left + 10, Y + 9, 62, 6, radius=3, fill=app.INK)
    g.icon("search", X + W - 32, Y + 12, 12, fill=app.INK2)
    g.icon("more_vert", X + W - 14, Y + 12, 12, fill=app.INK2)
    for i, track in enumerate((3, 4, 2, 6, 1)):
        app.row(g, left, Y + 24 + i * ROW, W - HERO, ROW, track, current=i == 0, grip=True)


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
    _screen(s.layer())
    _library(s)
    _drive_page(s.layer(opacity=_between(OPEN, PLAYS + 400)))
    _main(s.layer(opacity=_between(PLAYS, OUT, 350)))

    # What's past the socket's edge is inside it.
    drive = s.layer(clip=(-40, SOCKET, 80, 180 - SOCKET, 0), opacity=keys(
        (0, 0), (150, 0), (400, 1), (OUT + 400, 1), (OUT + 750, 0), (DURATION, 0)))
    _drive(drive.group(y=keys(
        (0, SOCKET + 40), (450, SOCKET + 40), (PLUGGED, SOCKET - 14, "in_out_cubic"), (OUT + 50, SOCKET - 14),
        (OUT + 750, SOCKET + 40, "in_cubic"), (DURATION, SOCKET + 40))))

    over = s.layer()
    x1, y1 = LIST_X + 120, LIST_Y + (DRIVE + 0.5) * ENTRY
    x2, y2 = X + W - 22, Y + BAR / 2
    tap_ripple(over, x1, y1, TAP, 50)
    tap_ripple(over, x2, y2, PICK, 50)
    hand = s.layer(opacity=keys((0, 0), (TAP - 900, 0), (TAP - 650, 1), (PICK + 500, 1), (PICK + 800, 0), (DURATION, 0)))
    app.hand(hand,
             keys((0, x1 + 50), (TAP - 900, x1 + 50), (TAP - 100, x1, "in_out_cubic"), (TAP + 400, x1), (PICK - 150, x2, "in_out_cubic"),
                  (PICK + 250, x2), (PICK + 850, x2 + 16, "in_out_cubic"), (PICK + 851, x1 + 50), (DURATION, x1 + 50)),
             keys((0, y1 + 60), (TAP - 900, y1 + 60), (TAP - 100, y1, "in_out_cubic"), (TAP + 400, y1), (PICK - 150, y2, "in_out_cubic"),
                  (PICK + 250, y2), (PICK + 850, y2 + 40, "in_out_cubic"), (PICK + 851, y1 + 60), (DURATION, y1 + 60)),
             0.85)
    return s
