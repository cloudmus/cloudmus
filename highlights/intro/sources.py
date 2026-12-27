"""Songs come from every source into one list."""

from lib import app
from lib.lottie import Scene, keys

DURATION = 8000
OUT = 7000
FLIGHT = 700
# What comes from which source, and when.
SONGS = ((0, 600), (1, 1350), (2, 2100), (1, 2850), (0, 3600), (2, 4350))
SOURCE_X, SOURCE_Y, SOURCE_D = -132, (-92, 0, 92), 68
LIST = (-62, -138, 238, 276)
ROW = 40


def scene() -> Scene:
    s = Scene(DURATION)
    g = s.layer()
    x, y, w, h = LIST
    # The ways the songs go, under all else.
    for sy in SOURCE_Y:
        g.path(f"M{SOURCE_X} {sy}C{SOURCE_X + 60} {sy} {x - 50} {sy * 0.55} {x + 6} {sy * 0.55}",
               stroke=("#FFFFFF", 0.4), width=2.5)
    g.rect(x + 2, y + 7, w, h, radius=16, fill=("#000000", 0.3))
    g.rect(x, y, w, h, radius=16, fill=app.SURFACE1, stroke=app.BORDER, width=1.2)
    g.rect(x + 14, y + 14, 74, 7, radius=3.5, fill=app.INK)
    g.icon("search", x + w - 20, y + 18, 14, fill=app.INK2)

    top = y + 32
    for i in range(len(SONGS)):
        # A place for each, empty yet.
        ry = top + i * ROW
        g.rect(x + 8, ry + 4.5, ROW - 9, ROW - 9, radius=7, fill=app.SURFACE2)
        g.rect(x + 48, ry + 13, 96, 5.5, radius=2.75, fill=app.SURFACE2)
    for i, (_, at) in enumerate(SONGS):
        there = at + FLIGHT
        row = g.group(x=keys((0, 8), (there, 8), (there + 300, 0, "out_cubic"), (DURATION - 1, 0), (DURATION, 8)),
                      opacity=keys((0, 0), (there - 60, 0), (there + 120, 1), (OUT, 1), (OUT + 400, 0), (DURATION, 0)))
        # Over the empty place.
        row.rect(x + 8, top + i * ROW + 4, 150, ROW - 8, fill=app.SURFACE1)
        app.row(row, x, top + i * ROW, w, ROW, i, current=i == 0)

    fly = s.layer()
    side = ROW - 9
    for i, (source, at) in enumerate(SONGS):
        there = at + FLIGHT
        end_x, end_y = x + 8 + side / 2, top + i * ROW + ROW / 2
        cover = fly.group(
            x=keys((0, SOURCE_X), (at, SOURCE_X), (there, end_x, "in_out_cubic"), (DURATION - 1, end_x), (DURATION, SOURCE_X)),
            y=keys((0, SOURCE_Y[source]), (at, SOURCE_Y[source]), (there, end_y, "in_out_cubic"), (DURATION - 1, end_y), (DURATION, SOURCE_Y[source])),
            opacity=keys((0, 0), (at, 0), (at + 120, 1), (there + 60, 1), (there + 180, 0), (DURATION, 0)))
        app.cover(cover, -side / 2, -side / 2, side, i)
    front = s.layer()
    for index, sy in enumerate(SOURCE_Y):
        beats = [(0, 1)]
        for source, at in SONGS:
            if source == index:
                beats += [(at - 150, 1), (at, 1.1, "out_cubic"), (at + 350, 1, "in_out_sine")]
        disc = front.group(x=SOURCE_X, y=sy, scale=keys(*beats, (DURATION, 1)))
        disc.circle(1, 5, SOURCE_D, fill=("#000000", 0.28))
        app.source(disc, 0, 0, SOURCE_D, index)
    return s
