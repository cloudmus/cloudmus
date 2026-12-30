"""SVG path grammar parser and minimal SVG loader for CloudMus highlights."""

from __future__ import annotations

import math
import re
import xml.etree.ElementTree as ET
from dataclasses import dataclass
from pathlib import Path
from typing import Any

from .lottie import Group, Linear, Radial, _check_num

REPO_ROOT = Path(__file__).resolve().parents[2]
SYMBOLS_DIR = REPO_ROOT / "core" / "resources" / "icons" / "symbols"

ICON_ALIASES: dict[str, Path] = {
    "logo": REPO_ROOT / "core" / "resources" / "icons" / "logo.svg",
    "cloud": REPO_ROOT / "core" / "resources" / "icons" / "cloud.svg",
    "yandex-music": REPO_ROOT / "backends" / "yandex-music" / "icon.svg",
    "youtube-music": REPO_ROOT / "backends" / "youtube-music" / "icon.svg",
    "local-folder": REPO_ROOT / "backends" / "local-folder" / "icon.svg",
    "yandex-music/logo": REPO_ROOT / "backends" / "yandex-music" / "logo.svg",
    "youtube-music/logo": REPO_ROOT / "backends" / "youtube-music" / "logo.svg",
}

_KAPPA = 0.5522847498307936
_EPS = 1e-7

_NUM_RE = re.compile(r"[+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?")
_WS_COMMA_RE = re.compile(r"[\s,]*")
_CMD_CHARS = set("MLHVCSQTAZmlhvcsqtaz")
_TRANSFORM_CALL_RE = re.compile(r"([a-zA-Z]+)\s*\(([^)]*)\)")
_HEX3_RE = re.compile(r"^#([0-9a-fA-F])([0-9a-fA-F])([0-9a-fA-F])$")
_HEX6_RE = re.compile(r"^#[0-9a-fA-F]{6}$")
_RGB_RE = re.compile(r"^rgb\(\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*\)$", re.IGNORECASE)
_URL_RE = re.compile(r"^url\(\s*#([^)\s]+)\s*\)$")

_NAMED_COLORS: dict[str, str] = {
    "black": "#000000",
    "white": "#ffffff",
    "red": "#ff0000",
    "green": "#008000",
    "blue": "#0000ff",
    "yellow": "#ffff00",
    "cyan": "#00ffff",
    "magenta": "#ff00ff",
    "gray": "#808080",
    "grey": "#808080",
}

_SKIPPED_ELEMENTS = {"metadata", "title", "desc"}
_ALLOWED_SVG_ROOT_ATTRS = {"width", "height", "viewBox", "id", "version", "fill", "stroke", "fill-rule", "space"}


class SvgError(ValueError):
    """Raised on malformed SVG data or unsupported features that affect rendering."""


# ---------------------------------------------------------------------------
# Path data parser (M L H V C S Q T A Z -> cubic beziers)
# ---------------------------------------------------------------------------


class _PathReader:
    def __init__(self, d: str) -> None:
        self.d = d
        self.pos = 0
        self.n = len(d)

    def skip_sep(self) -> None:
        m = _WS_COMMA_RE.match(self.d, self.pos)
        if m:
            self.pos = m.end()

    def eof(self) -> bool:
        self.skip_sep()
        return self.pos >= self.n

    def peek_is_command(self) -> bool:
        self.skip_sep()
        return self.pos < self.n and self.d[self.pos] in _CMD_CHARS

    def read_command(self) -> str:
        self.skip_sep()
        if self.pos >= self.n or self.d[self.pos] not in _CMD_CHARS:
            raise SvgError(f"Expected SVG path command at index {self.pos}: {self.d[self.pos:self.pos + 16]!r}")
        ch = self.d[self.pos]
        self.pos += 1
        return ch

    def read_number(self) -> float:
        self.skip_sep()
        m = _NUM_RE.match(self.d, self.pos)
        if not m:
            raise SvgError(f"Expected number in SVG path at index {self.pos}: {self.d[self.pos:self.pos + 16]!r}")
        self.pos = m.end()
        return float(m.group(0))

    def read_flag(self) -> int:
        self.skip_sep()
        if self.pos >= self.n or self.d[self.pos] not in ("0", "1"):
            raise SvgError(f"Expected arc flag '0' or '1' at index {self.pos}: {self.d[self.pos:self.pos + 16]!r}")
        val = int(self.d[self.pos])
        self.pos += 1
        return val

    def has_more_numbers(self) -> bool:
        self.skip_sep()
        return self.pos < self.n and bool(_NUM_RE.match(self.d, self.pos))


def _vec_angle(ux: float, uy: float, vx: float, vy: float) -> float:
    dot = ux * vx + uy * vy
    norm = math.hypot(ux, uy) * math.hypot(vx, vy)
    if norm == 0.0:
        return 0.0
    cos_a = max(-1.0, min(1.0, dot / norm))
    ang = math.acos(cos_a)
    if ux * vy - uy * vx < 0:
        ang = -ang
    return ang


def _arc_to_cubics(
    x1: float,
    y1: float,
    rx: float,
    ry: float,
    x_rot_deg: float,
    large_arc: int,
    sweep: int,
    x2: float,
    y2: float,
) -> list[tuple[tuple[float, float], tuple[float, float], tuple[float, float]]]:
    """Convert an SVG elliptical arc into cubic bezier segments ``(c1, c2, end)``."""
    if abs(x1 - x2) <= _EPS and abs(y1 - y2) <= _EPS:
        return []
    rx = abs(rx)
    ry = abs(ry)
    if rx <= _EPS or ry <= _EPS:
        return [((x1, y1), (x2, y2), (x2, y2))]

    phi = math.radians(x_rot_deg % 360.0)
    cos_phi = math.cos(phi)
    sin_phi = math.sin(phi)

    dx2 = (x1 - x2) * 0.5
    dy2 = (y1 - y2) * 0.5
    x1p = cos_phi * dx2 + sin_phi * dy2
    y1p = -sin_phi * dx2 + cos_phi * dy2

    rx2 = rx * rx
    ry2 = ry * ry
    x1p2 = x1p * x1p
    y1p2 = y1p * y1p

    lam = x1p2 / rx2 + y1p2 / ry2
    if lam > 1.0:
        scale = math.sqrt(lam)
        rx *= scale
        ry *= scale
        rx2 = rx * rx
        ry2 = ry * ry

    num = max(0.0, rx2 * ry2 - rx2 * y1p2 - ry2 * x1p2)
    den = rx2 * y1p2 + ry2 * x1p2
    if den <= 0.0:
        return [((x1, y1), (x2, y2), (x2, y2))]
    factor = math.sqrt(num / den)
    if large_arc == sweep:
        factor = -factor

    cxp = factor * (rx * y1p / ry)
    cyp = factor * (-ry * x1p / rx)

    cx = cos_phi * cxp - sin_phi * cyp + (x1 + x2) * 0.5
    cy = sin_phi * cxp + cos_phi * cyp + (y1 + y2) * 0.5

    ux = (x1p - cxp) / rx
    uy = (y1p - cyp) / ry
    vx = (-x1p - cxp) / rx
    vy = (-y1p - cyp) / ry

    theta1 = _vec_angle(1.0, 0.0, ux, uy)
    dtheta = _vec_angle(ux, uy, vx, vy)
    if not sweep and dtheta > 0:
        dtheta -= 2.0 * math.pi
    elif sweep and dtheta < 0:
        dtheta += 2.0 * math.pi

    # Split into segments <= 60 degrees for sub-0.004% radial accuracy.
    n_segs = max(1, math.ceil(abs(dtheta) / (math.pi / 3.0)))
    delta = dtheta / n_segs
    alpha = (4.0 / 3.0) * math.tan(delta * 0.25)

    def _map_pt(px: float, py: float) -> tuple[float, float]:
        return (
            cx + cos_phi * (rx * px) - sin_phi * (ry * py),
            cy + sin_phi * (rx * px) + cos_phi * (ry * py),
        )

    segments: list[tuple[tuple[float, float], tuple[float, float], tuple[float, float]]] = []
    for k in range(n_segs):
        t1 = theta1 + k * delta
        t2 = theta1 + (k + 1) * delta
        cos1, sin1 = math.cos(t1), math.sin(t1)
        cos2, sin2 = math.cos(t2), math.sin(t2)
        c1 = _map_pt(cos1 - alpha * sin1, sin1 + alpha * cos1)
        c2 = _map_pt(cos2 + alpha * sin2, sin2 - alpha * cos2)
        end = (x2, y2) if k == n_segs - 1 else _map_pt(cos2, sin2)
        segments.append((c1, c2, end))
    return segments


class _SubpathBuilder:
    def __init__(self, start: tuple[float, float]) -> None:
        self.v: list[list[float]] = [[start[0], start[1]]]
        self.i: list[list[float]] = [[0.0, 0.0]]
        self.o: list[list[float]] = [[0.0, 0.0]]
        self.closed = False

    def line_to(self, pt: tuple[float, float]) -> None:
        self.o[-1] = [0.0, 0.0]
        self.v.append([pt[0], pt[1]])
        self.i.append([0.0, 0.0])
        self.o.append([0.0, 0.0])

    def cubic_to(self, c1: tuple[float, float], c2: tuple[float, float], pt: tuple[float, float]) -> None:
        vx, vy = self.v[-1]
        self.o[-1] = [c1[0] - vx, c1[1] - vy]
        self.v.append([pt[0], pt[1]])
        self.i.append([c2[0] - pt[0], c2[1] - pt[1]])
        self.o.append([0.0, 0.0])

    def close(self) -> None:
        self.closed = True
        if len(self.v) > 1 and abs(self.v[-1][0] - self.v[0][0]) <= _EPS and abs(self.v[-1][1] - self.v[0][1]) <= _EPS:
            # Collapse duplicate closing vertex back onto v[0] while keeping its incoming handle.
            self.i[0] = self.i[-1]
            self.v.pop()
            self.i.pop()
            self.o.pop()

    def build(self) -> dict[str, Any]:
        return {"c": self.closed, "v": self.v, "i": self.i, "o": self.o}


def parse_svg_path(d: str) -> list[dict[str, Any]]:
    """Parse SVG path data into a list of Lottie ``sh`` path dictionaries."""
    if not isinstance(d, str):
        raise SvgError(f"Expected SVG path string, got {d!r}")
    reader = _PathReader(d)
    subpaths: list[_SubpathBuilder] = []
    current: _SubpathBuilder | None = None

    cx, cy = 0.0, 0.0
    sx, sy = 0.0, 0.0
    last_cmd = ""
    last_c2: tuple[float, float] = (0.0, 0.0)
    last_q1: tuple[float, float] = (0.0, 0.0)

    def _ensure_subpath() -> _SubpathBuilder:
        nonlocal current
        if current is None:
            current = _SubpathBuilder((cx, cy))
            subpaths.append(current)
        return current

    while not reader.eof():
        cmd = reader.read_command()
        if cmd in ("M", "m"):
            first = True
            while reader.has_more_numbers():
                nx = reader.read_number()
                ny = reader.read_number()
                if cmd == "m":
                    nx += cx
                    ny += cy
                if first:
                    cx, cy = nx, ny
                    sx, sy = nx, ny
                    current = _SubpathBuilder((cx, cy))
                    subpaths.append(current)
                    first = False
                else:
                    _ensure_subpath().line_to((nx, ny))
                    cx, cy = nx, ny
                last_cmd = cmd
            if first:
                raise SvgError(f"SVG '{cmd}' command missing coordinates")
        elif cmd in ("L", "l"):
            while reader.has_more_numbers():
                nx = reader.read_number()
                ny = reader.read_number()
                if cmd == "l":
                    nx += cx
                    ny += cy
                _ensure_subpath().line_to((nx, ny))
                cx, cy = nx, ny
                last_cmd = cmd
        elif cmd in ("H", "h"):
            while reader.has_more_numbers():
                nx = reader.read_number()
                if cmd == "h":
                    nx += cx
                _ensure_subpath().line_to((nx, cy))
                cx = nx
                last_cmd = cmd
        elif cmd in ("V", "v"):
            while reader.has_more_numbers():
                ny = reader.read_number()
                if cmd == "v":
                    ny += cy
                _ensure_subpath().line_to((cx, ny))
                cy = ny
                last_cmd = cmd
        elif cmd in ("C", "c"):
            while reader.has_more_numbers():
                x1 = reader.read_number()
                y1 = reader.read_number()
                x2 = reader.read_number()
                y2 = reader.read_number()
                nx = reader.read_number()
                ny = reader.read_number()
                if cmd == "c":
                    x1 += cx
                    y1 += cy
                    x2 += cx
                    y2 += cy
                    nx += cx
                    ny += cy
                _ensure_subpath().cubic_to((x1, y1), (x2, y2), (nx, ny))
                last_c2 = (x2, y2)
                cx, cy = nx, ny
                last_cmd = cmd
        elif cmd in ("S", "s"):
            while reader.has_more_numbers():
                if last_cmd in ("C", "c", "S", "s"):
                    x1 = 2.0 * cx - last_c2[0]
                    y1 = 2.0 * cy - last_c2[1]
                else:
                    x1, y1 = cx, cy
                x2 = reader.read_number()
                y2 = reader.read_number()
                nx = reader.read_number()
                ny = reader.read_number()
                if cmd == "s":
                    x2 += cx
                    y2 += cy
                    nx += cx
                    ny += cy
                _ensure_subpath().cubic_to((x1, y1), (x2, y2), (nx, ny))
                last_c2 = (x2, y2)
                cx, cy = nx, ny
                last_cmd = cmd
        elif cmd in ("Q", "q"):
            while reader.has_more_numbers():
                qx = reader.read_number()
                qy = reader.read_number()
                nx = reader.read_number()
                ny = reader.read_number()
                if cmd == "q":
                    qx += cx
                    qy += cy
                    nx += cx
                    ny += cy
                c1 = (cx + (2.0 / 3.0) * (qx - cx), cy + (2.0 / 3.0) * (qy - cy))
                c2 = (nx + (2.0 / 3.0) * (qx - nx), ny + (2.0 / 3.0) * (qy - ny))
                _ensure_subpath().cubic_to(c1, c2, (nx, ny))
                last_q1 = (qx, qy)
                cx, cy = nx, ny
                last_cmd = cmd
        elif cmd in ("T", "t"):
            while reader.has_more_numbers():
                if last_cmd in ("Q", "q", "T", "t"):
                    qx = 2.0 * cx - last_q1[0]
                    qy = 2.0 * cy - last_q1[1]
                else:
                    qx, qy = cx, cy
                nx = reader.read_number()
                ny = reader.read_number()
                if cmd == "t":
                    nx += cx
                    ny += cy
                c1 = (cx + (2.0 / 3.0) * (qx - cx), cy + (2.0 / 3.0) * (qy - cy))
                c2 = (nx + (2.0 / 3.0) * (qx - nx), ny + (2.0 / 3.0) * (qy - ny))
                _ensure_subpath().cubic_to(c1, c2, (nx, ny))
                last_q1 = (qx, qy)
                cx, cy = nx, ny
                last_cmd = cmd
        elif cmd in ("A", "a"):
            while reader.has_more_numbers():
                rx = reader.read_number()
                ry = reader.read_number()
                x_rot = reader.read_number()
                large_arc = reader.read_flag()
                sweep = reader.read_flag()
                nx = reader.read_number()
                ny = reader.read_number()
                if cmd == "a":
                    nx += cx
                    ny += cy
                sp = _ensure_subpath()
                for c1, c2, end in _arc_to_cubics(cx, cy, rx, ry, x_rot, large_arc, sweep, nx, ny):
                    sp.cubic_to(c1, c2, end)
                cx, cy = nx, ny
                last_cmd = cmd
        elif cmd in ("Z", "z"):
            if current is not None:
                current.close()
                current = None
            cx, cy = sx, sy
            last_cmd = cmd

    return [sp.build() for sp in subpaths]


# ---------------------------------------------------------------------------
# 2D affine transforms and SVG element parsing
# ---------------------------------------------------------------------------

# Matrix stored as (a, b, c, d, e, f): x' = a*x + c*y + e, y' = b*x + d*y + f.
Matrix = tuple[float, float, float, float, float, float]
_IDENTITY: Matrix = (1.0, 0.0, 0.0, 1.0, 0.0, 0.0)


def _mul_matrix(m1: Matrix, m2: Matrix) -> Matrix:
    a1, b1, c1, d1, e1, f1 = m1
    a2, b2, c2, d2, e2, f2 = m2
    return (
        a1 * a2 + c1 * b2,
        b1 * a2 + d1 * b2,
        a1 * c2 + c1 * d2,
        b1 * c2 + d1 * d2,
        a1 * e2 + c1 * f2 + e1,
        b1 * e2 + d1 * f2 + f1,
    )


def _apply_pt(m: Matrix, x: float, y: float) -> list[float]:
    a, b, c, d, e, f = m
    return [a * x + c * y + e, b * x + d * y + f]


def _apply_vec(m: Matrix, x: float, y: float) -> list[float]:
    a, b, c, d, _, _ = m
    return [a * x + c * y, b * x + d * y]


def _parse_transform(expr: str) -> Matrix:
    text = expr.strip()
    if not text:
        return _IDENTITY
    mat = _IDENTITY
    pos = 0
    for m in _TRANSFORM_CALL_RE.finditer(text):
        if text[pos:m.start()].strip():
            raise SvgError(f"Invalid SVG transform syntax: {expr!r}")
        pos = m.end()
        fn = m.group(1)
        args = [float(x) for x in _NUM_RE.findall(m.group(2))]
        if fn == "matrix" and len(args) == 6:
            step: Matrix = (args[0], args[1], args[2], args[3], args[4], args[5])
        elif fn == "translate" and len(args) in (1, 2):
            tx = args[0]
            ty = args[1] if len(args) == 2 else 0.0
            step = (1.0, 0.0, 0.0, 1.0, tx, ty)
        elif fn == "scale" and len(args) in (1, 2):
            sx = args[0]
            sy = args[1] if len(args) == 2 else sx
            step = (sx, 0.0, 0.0, sy, 0.0, 0.0)
        elif fn == "rotate" and len(args) in (1, 3):
            ang = math.radians(args[0])
            ca, sa = math.cos(ang), math.sin(ang)
            if len(args) == 3:
                rcx, rcy = args[1], args[2]
                step = _mul_matrix(
                    (1.0, 0.0, 0.0, 1.0, rcx, rcy),
                    _mul_matrix((ca, sa, -sa, ca, 0.0, 0.0), (1.0, 0.0, 0.0, 1.0, -rcx, -rcy)),
                )
            else:
                step = (ca, sa, -sa, ca, 0.0, 0.0)
        else:
            raise SvgError(f"Unsupported SVG transform {fn!r} in {expr!r}")
        mat = _mul_matrix(mat, step)
    if text[pos:].strip():
        raise SvgError(f"Invalid trailing SVG transform syntax: {expr!r}")
    return mat


def _local_tag(el: ET.Element) -> str:
    return el.tag.split("}")[-1]


def _parse_svg_length(val: str) -> float:
    s = val.strip()
    if s.endswith("px"):
        s = s[:-2].strip()
    try:
        return float(s)
    except ValueError as exc:
        raise SvgError(f"Unsupported SVG length {val!r}") from exc


def _parse_svg_color(val: str) -> str | None:
    s = val.strip()
    if s.lower() == "none":
        return None
    if _HEX6_RE.match(s):
        return s.lower()
    m3 = _HEX3_RE.match(s)
    if m3:
        return f"#{m3.group(1)*2}{m3.group(2)*2}{m3.group(3)*2}".lower()
    mrgb = _RGB_RE.match(s)
    if mrgb:
        r, g, b = (max(0, min(255, int(mrgb.group(i)))) for i in (1, 2, 3))
        return f"#{r:02x}{g:02x}{b:02x}"
    if s.lower() in _NAMED_COLORS:
        return _NAMED_COLORS[s.lower()]
    raise SvgError(f"Unsupported SVG colour {val!r}")


def _parse_grad_coord(val: str, default: float) -> float:
    s = val.strip() if val is not None else ""
    if not s:
        return default
    if s.endswith("%"):
        return float(s[:-1]) / 100.0
    return float(s)


@dataclass
class _SvgGradient:
    kind: str  # "linear" or "radial"
    units: str  # "objectBoundingBox" or "userSpaceOnUse"
    coords: tuple[float, ...]
    stops: list[tuple[float, str, float]]


@dataclass
class SvgShape:
    subpaths: list[dict[str, Any]]
    fill: Any
    stroke: Any
    stroke_width: float
    fill_rule: str


@dataclass
class SvgDocument:
    view_box: tuple[float, float, float, float]
    shapes: list[SvgShape]

    def draw_into(self, group: Group, *, fill: Any = None) -> None:
        for shape in self.shapes:
            if fill is not None:
                use_fill = fill if shape.fill is not None else None
                use_stroke = fill if shape.stroke is not None else None
            else:
                use_fill = shape.fill
                use_stroke = shape.stroke
            if use_fill is None and use_stroke is None:
                continue
            group._add_raw_subpaths(
                shape.subpaths,
                fill=use_fill,
                stroke=use_stroke,
                width=shape.stroke_width,
                fill_rule=shape.fill_rule,
            )


def _subpaths_bbox(subpaths: list[dict[str, Any]]) -> tuple[float, float, float, float]:
    xs: list[float] = []
    ys: list[float] = []
    for sp in subpaths:
        v = sp["v"]
        i_pts = sp["i"]
        o_pts = sp["o"]
        for idx, pt in enumerate(v):
            xs.append(pt[0])
            ys.append(pt[1])
            xs.append(pt[0] + i_pts[idx][0])
            ys.append(pt[1] + i_pts[idx][1])
            xs.append(pt[0] + o_pts[idx][0])
            ys.append(pt[1] + o_pts[idx][1])
    if not xs:
        return (0.0, 0.0, 0.0, 0.0)
    return (min(xs), min(ys), max(xs), max(ys))


def _circle_subpath(cx: float, cy: float, r: float) -> dict[str, Any]:
    k = r * _KAPPA
    return {
        "c": True,
        "v": [[cx, cy - r], [cx + r, cy], [cx, cy + r], [cx - r, cy]],
        "i": [[-k, 0.0], [0.0, -k], [k, 0.0], [0.0, k]],
        "o": [[k, 0.0], [0.0, k], [-k, 0.0], [0.0, -k]],
    }


def _rect_subpath(x: float, y: float, w: float, h: float, rx: float, ry: float) -> dict[str, Any]:
    if rx <= _EPS and ry <= _EPS:
        return {
            "c": True,
            "v": [[x, y], [x + w, y], [x + w, y + h], [x, y + h]],
            "i": [[0.0, 0.0]] * 4,
            "o": [[0.0, 0.0]] * 4,
        }
    kx = rx * _KAPPA
    ky = ry * _KAPPA
    return {
        "c": True,
        "v": [
            [x + rx, y], [x + w - rx, y],
            [x + w, y + ry], [x + w, y + h - ry],
            [x + w - rx, y + h], [x + rx, y + h],
            [x, y + h - ry], [x, y + ry],
        ],
        "i": [
            [-kx, 0.0], [0.0, 0.0],
            [0.0, -ky], [0.0, 0.0],
            [kx, 0.0], [0.0, 0.0],
            [0.0, ky], [0.0, 0.0],
        ],
        "o": [
            [0.0, 0.0], [kx, 0.0],
            [0.0, 0.0], [0.0, ky],
            [0.0, 0.0], [-kx, 0.0],
            [0.0, 0.0], [0.0, -ky],
        ],
    }


def _transform_subpaths(subpaths: list[dict[str, Any]], m: Matrix) -> list[dict[str, Any]]:
    out = []
    for sp in subpaths:
        out.append({
            "c": sp["c"],
            "v": [_apply_pt(m, p[0], p[1]) for p in sp["v"]],
            "i": [_apply_vec(m, p[0], p[1]) for p in sp["i"]],
            "o": [_apply_vec(m, p[0], p[1]) for p in sp["o"]],
        })
    return out


def _parse_gradient_el(el: ET.Element, kind: str) -> tuple[str, _SvgGradient]:
    gid = el.attrib.get("id")
    if not gid:
        raise SvgError(f"<{kind}Gradient> missing 'id'")
    allowed = {"id", "gradientUnits", "spreadMethod"}
    if kind == "linear":
        allowed |= {"x1", "y1", "x2", "y2"}
    else:
        allowed |= {"cx", "cy", "r"}
    for k in el.attrib:
        lname = k.split("}")[-1]
        if lname not in allowed:
            raise SvgError(f"Unsupported attribute {lname!r} on <{kind}Gradient>")
    units = el.attrib.get("gradientUnits", "objectBoundingBox")
    if units not in ("objectBoundingBox", "userSpaceOnUse"):
        raise SvgError(f"Unsupported gradientUnits {units!r}")
    spread = el.attrib.get("spreadMethod", "pad")
    if spread != "pad":
        raise SvgError(f"Unsupported spreadMethod {spread!r}")

    if kind == "linear":
        coords = (
            _parse_grad_coord(el.attrib.get("x1", "0%"), 0.0),
            _parse_grad_coord(el.attrib.get("y1", "0%"), 0.0),
            _parse_grad_coord(el.attrib.get("x2", "100%"), 1.0),
            _parse_grad_coord(el.attrib.get("y2", "0%"), 0.0),
        )
    else:
        coords = (
            _parse_grad_coord(el.attrib.get("cx", "50%"), 0.5),
            _parse_grad_coord(el.attrib.get("cy", "50%"), 0.5),
            _parse_grad_coord(el.attrib.get("r", "50%"), 0.5),
        )

    stops: list[tuple[float, str, float]] = []
    for child in el:
        if _local_tag(child) != "stop":
            raise SvgError(f"Unsupported child <{_local_tag(child)}> inside gradient")
        for sk in child.attrib:
            if sk.split("}")[-1] not in ("offset", "stop-color", "stop-opacity"):
                raise SvgError(f"Unsupported attribute {sk!r} on <stop>")
        off = _parse_grad_coord(child.attrib.get("offset", "0"), 0.0)
        sc = _parse_svg_color(child.attrib.get("stop-color", "#000000"))
        if sc is None:
            sc = "#000000"
        so = float(child.attrib.get("stop-opacity", "1"))
        stops.append((off, sc, so))

    return gid, _SvgGradient(kind=kind, units=units, coords=coords, stops=stops)


def _resolve_svg_paint(
    val: str,
    gradients: dict[str, _SvgGradient],
    bbox: tuple[float, float, float, float],
    ctm: Matrix,
) -> Any:
    m_url = _URL_RE.match(val.strip())
    if not m_url:
        return _parse_svg_color(val)
    gid = m_url.group(1)
    if gid not in gradients:
        raise SvgError(f"Referenced gradient url(#{gid}) not found in <defs>")
    grad = gradients[gid]
    xmin, ymin, xmax, ymax = bbox
    bw = xmax - xmin
    bh = ymax - ymin

    if grad.kind == "linear":
        x1, y1, x2, y2 = grad.coords
        if grad.units == "objectBoundingBox":
            x1 = xmin + x1 * bw
            y1 = ymin + y1 * bh
            x2 = xmin + x2 * bw
            y2 = ymin + y2 * bh
        p1 = _apply_pt(ctm, x1, y1)
        p2 = _apply_pt(ctm, x2, y2)
        return Linear(p1[0], p1[1], p2[0], p2[1], grad.stops)

    cx, cy, r = grad.coords
    if grad.units == "objectBoundingBox":
        cx = xmin + cx * bw
        cy = ymin + cy * bh
        r = r * max(bw, bh)
    pc = _apply_pt(ctm, cx, cy)
    pe = _apply_pt(ctm, cx + r, cy)
    r_world = math.hypot(pe[0] - pc[0], pe[1] - pc[1])
    return Radial(pc[0], pc[1], r_world, grad.stops)


def load_svg(path: str | Path) -> SvgDocument:
    """Load an SVG file into transformed cubic-bezier shapes and gradients.

    Raises ``SvgError`` if the SVG uses any element or attribute that would
    alter the rendered picture and is not supported (such as ``clip-path``).
    """
    svg_path = Path(path)
    try:
        tree = ET.parse(svg_path)
    except ET.ParseError as exc:
        raise SvgError(f"{svg_path}: XML parse error: {exc}") from exc

    root = tree.getroot()
    if _local_tag(root) != "svg":
        raise SvgError(f"{svg_path}: root element must be <svg>, got <{_local_tag(root)}>")

    for k in root.attrib:
        lname = k.split("}")[-1]
        if lname not in _ALLOWED_SVG_ROOT_ATTRS:
            raise SvgError(f"{svg_path}: unsupported attribute {lname!r} on <svg>")

    if "viewBox" in root.attrib:
        parts = [float(x) for x in _NUM_RE.findall(root.attrib["viewBox"])]
        if len(parts) != 4:
            raise SvgError(f"{svg_path}: invalid viewBox {root.attrib['viewBox']!r}")
        view_box = (parts[0], parts[1], parts[2], parts[3])
    elif "width" in root.attrib and "height" in root.attrib:
        w = _parse_svg_length(root.attrib["width"])
        h = _parse_svg_length(root.attrib["height"])
        view_box = (0.0, 0.0, w, h)
    else:
        raise SvgError(f"{svg_path}: <svg> missing viewBox and width/height")

    if view_box[2] <= 0 or view_box[3] <= 0:
        raise SvgError(f"{svg_path}: invalid viewBox dimensions {view_box!r}")

    gradients: dict[str, _SvgGradient] = {}
    shapes: list[SvgShape] = []

    def _collect_defs(defs_el: ET.Element) -> None:
        for child in defs_el:
            tag = _local_tag(child)
            if tag == "linearGradient":
                gid, grad = _parse_gradient_el(child, "linear")
                gradients[gid] = grad
            elif tag == "radialGradient":
                gid, grad = _parse_gradient_el(child, "radial")
                gradients[gid] = grad
            # Unreferenced defs contents (including clipPath definitions) are skipped.

    def _walk(
        el: ET.Element,
        ctm: Matrix,
        fill_attr: str,
        stroke_attr: str,
        stroke_width: float,
        fill_rule: str,
    ) -> None:
        for child in el:
            tag = _local_tag(child)
            if tag in _SKIPPED_ELEMENTS:
                continue
            if tag == "defs":
                _collect_defs(child)
                continue
            if tag == "clipPath":
                continue

            attrs = {k.split("}")[-1]: v for k, v in child.attrib.items()}
            # Reject any attribute that alters rendering and isn't handled.
            common_allowed = {"id", "fill", "stroke", "stroke-width", "fill-rule", "transform"}
            if tag == "g":
                allowed = common_allowed
            elif tag == "path":
                allowed = common_allowed | {"d"}
            elif tag == "circle":
                allowed = common_allowed | {"cx", "cy", "r"}
            elif tag == "rect":
                allowed = common_allowed | {"x", "y", "width", "height", "rx", "ry"}
            else:
                raise SvgError(f"{svg_path}: unsupported SVG element <{tag}>")

            for attr_name in attrs:
                if attr_name not in allowed:
                    raise SvgError(f"{svg_path}: unsupported attribute {attr_name!r} on <{tag}>")

            child_ctm = ctm
            if "transform" in attrs:
                child_ctm = _mul_matrix(ctm, _parse_transform(attrs["transform"]))

            c_fill = attrs.get("fill", fill_attr)
            c_stroke = attrs.get("stroke", stroke_attr)
            c_sw = float(attrs["stroke-width"]) if "stroke-width" in attrs else stroke_width
            c_fr = attrs.get("fill-rule", fill_rule)
            if c_fr not in ("nonzero", "evenodd"):
                raise SvgError(f"{svg_path}: unsupported fill-rule {c_fr!r}")

            if tag == "g":
                _walk(child, child_ctm, c_fill, c_stroke, c_sw, c_fr)
                continue

            if tag == "path":
                local_subs = parse_svg_path(attrs.get("d", ""))
                bbox = _subpaths_bbox(local_subs)
            elif tag == "circle":
                ccx = float(attrs.get("cx", "0"))
                ccy = float(attrs.get("cy", "0"))
                cr = float(attrs.get("r", "0"))
                if cr < 0:
                    raise SvgError(f"{svg_path}: negative circle radius {cr}")
                local_subs = [_circle_subpath(ccx, ccy, cr)]
                bbox = (ccx - cr, ccy - cr, ccx + cr, ccy + cr)
            else:
                assert tag == "rect"
                rx_x = float(attrs.get("x", "0"))
                rx_y = float(attrs.get("y", "0"))
                rw = float(attrs.get("width", "0"))
                rh = float(attrs.get("height", "0"))
                rrx = float(attrs.get("rx", attrs.get("ry", "0")))
                rry = float(attrs.get("ry", attrs.get("rx", "0")))
                rrx = min(rrx, rw * 0.5)
                rry = min(rry, rh * 0.5)
                local_subs = [_rect_subpath(rx_x, rx_y, rw, rh, rrx, rry)]
                bbox = (rx_x, rx_y, rx_x + rw, rx_y + rh)

            if not local_subs:
                continue

            resolved_fill = _resolve_svg_paint(c_fill, gradients, bbox, child_ctm)
            resolved_stroke = _resolve_svg_paint(c_stroke, gradients, bbox, child_ctm)
            world_subs = _transform_subpaths(local_subs, child_ctm)
            shapes.append(
                SvgShape(
                    subpaths=world_subs,
                    fill=resolved_fill,
                    stroke=resolved_stroke,
                    stroke_width=c_sw,
                    fill_rule=c_fr,
                )
            )

    root_fill = root.attrib.get("fill", "#000000")
    root_stroke = root.attrib.get("stroke", "none")
    root_fr = root.attrib.get("fill-rule", "nonzero")
    _walk(root, _IDENTITY, root_fill, root_stroke, 1.0, root_fr)
    return SvgDocument(view_box=view_box, shapes=shapes)


def resolve_icon_path(name: str) -> Path:
    """Resolve an icon name to its SVG file path."""
    if name in ICON_ALIASES:
        return ICON_ALIASES[name]
    candidate = SYMBOLS_DIR / f"{name}.svg"
    if candidate.is_file():
        return candidate
    raise SvgError(f"Unknown icon {name!r} (not in aliases or {SYMBOLS_DIR})")


def add_icon(group: Group, name: str, cx: Any, cy: Any, size: Any, fill: Any = None) -> Group:
    """Load an SVG icon by name and place it inside ``group`` centred at ``(cx, cy)``."""
    doc = load_svg(resolve_icon_path(name))
    vx, vy, vw, vh = doc.view_box
    side = max(vw, vh)

    from .lottie import Keys, Loop

    if isinstance(size, Loop):
        # Defer scaling until Scene checks/resolves the Loop.
        scaled_size: Any = Loop(lambda p, fn=size.fn: _check_num(fn(p), "icon.size") / side, size.period_ms, size.steps)
    elif isinstance(size, Keys):
        scaled_size = Keys(
            *((kf.time_ms, _check_num(kf.value, "icon.size") / side, kf.easing) for kf in size.keyframes),
            jump=size.jump,
        )
    else:
        scaled_size = _check_num(size, "icon.size") / side

    icon_group = group.group(
        x=cx,
        y=cy,
        scale=scaled_size,
        anchor=(vx + vw * 0.5, vy + vh * 0.5),
    )
    doc.draw_into(icon_group, fill=fill)
    return icon_group
