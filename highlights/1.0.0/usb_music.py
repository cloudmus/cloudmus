"""A USB drive is plugged into the phone: it comes up in the list, opens and plays."""

from lib import app
from lib.lottie import Group, Scene, keys
from lib.parts import tap_ripple

SEED = "CloudMus · USB"

DURATION = 8000
PLUGGED, SHOWN, TAP, OPEN = 1200, 1500, 3000, 3200
PICK, PLAYS = 4600, 4750
OUT, RESET = 6900, 7300
W, H = 184, 286
# The phone, above the drive.
PX, PY = -18, -30
ROW = 38
TOP = -H / 2 + 50


def _between(start: int, end: int, fade: int = 260):
    return keys((0, 0), (start, 0), (start + fade, 1), (end, 1), (end + fade, 0), (DURATION, 0))


def _entry(g: Group, y: float, icon: str, colour: str, title: float, more: float, lit: bool = False) -> None:
    """A playlist or a folder."""
    x, w = -W / 2 + 4, W - 8
    if lit:
        g.rect(x, y, w, ROW, fill=app.SURFACE3)
    g.rect(x + 9, y + 5, 28, 28, radius=7, fill=colour)
    g.icon(icon, x + 23, y + 19, 19, fill="#FFFFFF")
    g.rect(x + 47, y + 11, title, 5.5, radius=2.75, fill=app.INK)
    g.rect(x + 47, y + 22, more, 4.5, radius=2.25, fill=app.INK3)


def _drive(g: Group) -> None:
    """Its plug up, at the origin."""
    g.rect(-9, 0, 18, 20, radius=2, fill="#C9CED6", stroke="#8A919C", width=1.2)
    for x in (-4.5, 4.5):
        g.rect(x - 1.75, 6, 3.5, 4, radius=0.8, fill="#6A707A")
    g.rect(-15 + 2, 18 + 4, 30, 56, radius=7, fill=("#000000", 0.3))
    g.rect(-15, 18, 30, 56, radius=7, fill=app.ACCENT, stroke="#FFB59E", width=1.2)
    g.icon("music_note", 0, 42, 20, fill=app.ON_ACCENT)


def phone() -> Scene:
    s = Scene(DURATION)
    # Plugged in at the bottom edge, behind the phone.
    home = PY + H / 2 - 12
    drive = s.layer(opacity=keys((0, 0), (150, 0), (400, 1), (RESET, 1), (RESET + 350, 0), (DURATION, 0)))
    _drive(drive.group(x=PX, y=keys(
        (0, home + 52), (450, home + 52), (PLUGGED, home, "in_out_cubic"), (OUT + 50, home), (RESET + 350, home + 52, "in_cubic"),
        (DURATION, home + 52))))

    g = s.layer().group(x=PX, y=PY)
    app.phone(g, W, H)
    app.phone_header(g, W, -H / 2 + 33)

    screen = (PX - W / 2 + 4, PY + TOP, W - 8, H - 50 - 22, 0)
    # The playlists: the drive's comes in on top and pushes the rest down.
    lists = s.layer(clip=screen, opacity=keys((0, 1), (OPEN, 1), (OPEN + 250, 0), (RESET, 0), (RESET + 300, 1), (DURATION, 1))).group(x=PX, y=PY)
    down = lists.group(y=keys((0, 0), (SHOWN, 0), (SHOWN + 400, ROW, "in_out_cubic"), (RESET - 50, ROW), (RESET - 49, 0), (DURATION, 0)))
    for i, (icon, colour, title, more) in enumerate((
            ("favorite", "#C23A8F", 62, 40), ("radio", "#3E63D8", 84, 50), ("playlist_play", "#25A08D", 54, 36),
            ("playlist_play", "#8F86E8", 72, 44), ("playlist_play", "#6FB04A", 60, 38))):
        _entry(down, TOP + i * ROW, icon, colour, title, more)
    fresh = lists.group(
        x=keys((0, -40), (SHOWN + 150, -40), (SHOWN + 550, 0, "out_cubic"), (RESET - 50, 0), (RESET - 49, -40), (DURATION, -40)),
        opacity=keys((0, 0), (SHOWN + 150, 0), (SHOWN + 450, 1), (RESET - 50, 1), (RESET - 49, 0), (DURATION, 0)))
    _entry(fresh, TOP, "usb_drive", app.ACCENT, 76, 48, lit=True)

    # What's on it: its folders, then tracks.
    inside = s.layer(clip=screen, opacity=_between(OPEN + 100, OUT)).group(x=PX, y=PY)
    for i, (title, more) in enumerate(((70, 30), (52, 30))):
        _entry(inside, TOP + i * ROW, "folder", "#D9952F", title, more)
    x, w = -W / 2 + 4, W - 8
    for i, track in enumerate((3, 4, 2)):
        app.row(inside, x, TOP + (2 + i) * ROW, w, ROW, track)
    playing = s.layer(opacity=_between(PLAYS, OUT)).group(x=PX, y=PY)
    y = TOP + 3 * ROW
    playing.rect(x, y, w, ROW, fill=app.SURFACE0)
    app.row(playing, x, y, w, ROW, 4, current=True)
    app.mini_player(playing, W, H, 62, 4)
    app.phone_status(s.layer().group(x=PX, y=PY), W, H)

    over = s.layer()
    tx, ty1, ty2 = PX + 34, PY + TOP + ROW / 2, PY + TOP + 3.5 * ROW
    tap_ripple(over, tx, ty1, TAP, 54)
    tap_ripple(over, tx, ty2, PICK, 54)
    hand = s.layer(opacity=keys((0, 0), (TAP - 900, 0), (TAP - 650, 1), (PICK + 500, 1), (PICK + 800, 0), (DURATION, 0)))
    app.hand(hand,
             keys((0, tx + 50), (TAP - 900, tx + 50), (TAP - 100, tx, "in_out_cubic"), (PICK + 250, tx), (PICK + 850, tx + 50, "in_out_cubic"),
                  (DURATION, tx + 50)),
             keys((0, ty1 + 50), (TAP - 900, ty1 + 50), (TAP - 100, ty1, "in_out_cubic"), (TAP + 350, ty1), (PICK - 150, ty2, "in_out_cubic"),
                  (PICK + 250, ty2), (PICK + 850, ty2 + 30, "in_out_cubic"), (PICK + 851, ty1 + 50), (DURATION, ty1 + 50)),
             0.85)
    return s
