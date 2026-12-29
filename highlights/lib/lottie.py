"""Lottie JSON builder for CloudMus highlight and intro animations.

Canvas is 360x360 at 60 fps, with origin at the canvas centre and y pointing
downwards. All API times are in milliseconds and converted to frames on export.
"""

from __future__ import annotations

import json
import math
import re
from dataclasses import dataclass
from typing import Any, Callable

WIDTH = 360
HEIGHT = 360
# Percent; the same limit as in core/src/Lottie/Animation.cpp.
MAX_SCALE = 200
FPS = 60
LOTTIE_VERSION = "5.7.4"

# Cubic-bezier circle approximation factor: 4 * (sqrt(2) - 1) / 3.
_KAPPA = 0.5522847498307936
_COLOR_RE = re.compile(r"^#[0-9a-fA-F]{6}$")
_TOL = 1e-6

# Mapping from easing name to (out_x, out_y, in_x, in_y), or None for hold.
# Easing on keyframe k describes the transition INTO keyframe k (from k-1 to k).
EASINGS: dict[str, tuple[float, float, float, float] | None] = {
    "linear": (0.0, 0.0, 1.0, 1.0),
    "in_out_sine": (0.37, 0.0, 0.63, 1.0),
    "in_out_quad": (0.45, 0.0, 0.55, 1.0),
    "in_out_cubic": (0.65, 0.0, 0.35, 1.0),
    "out_cubic": (1.0 / 3.0, 1.0, 2.0 / 3.0, 1.0),
    "in_cubic": (1.0 / 3.0, 0.0, 2.0 / 3.0, 0.0),
    "out_back": (0.34, 1.56, 0.64, 1.0),
    "hold": None,
}


class SceneError(ValueError):
    """Raised when a scene fails validation (loop jump, bad times, NaN, etc.)."""


def _check_num(value: Any, name: str) -> float:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise SceneError(f"{name}: expected number, got {value!r}")
    f = float(value)
    if not math.isfinite(f):
        raise SceneError(f"{name}: number is not finite ({value!r})")
    return f


def _clean_num(value: float | int) -> int | float:
    r = round(float(value), 3)
    if r == 0.0:
        return 0
    if r.is_integer():
        return int(r)
    return r


def _clean_tree(obj: Any) -> Any:
    if isinstance(obj, bool):
        return obj
    if isinstance(obj, (int, float)):
        return _clean_num(obj)
    if isinstance(obj, list):
        return [_clean_tree(item) for item in obj]
    if isinstance(obj, dict):
        return {k: _clean_tree(v) for k, v in obj.items()}
    return obj


def _parse_hex_rgb(colour: Any, name: str) -> list[float]:
    if not isinstance(colour, str) or not _COLOR_RE.match(colour):
        raise SceneError(f"{name}: malformed colour {colour!r} (expected #RRGGBB)")
    r = int(colour[1:3], 16) / 255.0
    g = int(colour[3:5], 16) / 255.0
    b = int(colour[5:7], 16) / 255.0
    return [r, g, b]


@dataclass(frozen=True)
class Keyframe:
    time_ms: float
    value: Any
    easing: str = "linear"


class AnimValue:
    """Base marker for animated values (`Keys` and `Loop`)."""


class Keys(AnimValue):
    """Explicit keyframe track: `keys((t_ms, value[, easing]), ..., jump=False)`."""

    def __init__(self, *items: tuple[Any, ...], jump: bool = False) -> None:
        if not items:
            raise SceneError("keys(): at least one keyframe is required")
        parsed: list[Keyframe] = []
        for idx, item in enumerate(items):
            if not isinstance(item, tuple) or len(item) not in (2, 3):
                raise SceneError(f"keys()[{idx}]: expected (time_ms, value[, easing]), got {item!r}")
            t_ms = item[0]
            val = item[1]
            easing = item[2] if len(item) == 3 else "linear"
            if easing not in EASINGS:
                raise SceneError(f"keys()[{idx}]: unknown easing {easing!r}")
            parsed.append(Keyframe(t_ms, val, easing))
        self.keyframes = tuple(parsed)
        self.jump = bool(jump)


class Loop(AnimValue):
    """Periodic keyframe track sampled from `fn(phase)` where phase is in 0..1."""

    def __init__(self, fn: Callable[[float], Any], period_ms: float, steps: int = 16) -> None:
        if not callable(fn):
            raise SceneError(f"loop(): fn must be callable, got {fn!r}")
        if isinstance(period_ms, bool) or not isinstance(period_ms, (int, float)) or not math.isfinite(period_ms) or period_ms <= 0:
            raise SceneError(f"loop(): period_ms must be > 0, got {period_ms!r}")
        if isinstance(steps, bool) or not isinstance(steps, int) or steps < 1:
            raise SceneError(f"loop(): steps must be an int >= 1, got {steps!r}")
        self.fn = fn
        self.period_ms = float(period_ms)
        self.steps = steps


def keys(*items: tuple[Any, ...], jump: bool = False) -> Keys:
    """Create a keyframed animated value.

    Each item is ``(time_ms, value)`` or ``(time_ms, value, easing)``, where
    ``easing`` applies to the segment leading INTO that keyframe.
    """
    return Keys(*items, jump=jump)


def loop(fn: Callable[[float], Any], period_ms: float, steps: int = 16) -> Loop:
    """Sample a periodic animation from ``fn(phase)`` with ``phase`` in ``0..1``."""
    return Loop(fn, period_ms, steps)


class Linear:
    """Linear gradient fill."""

    def __init__(self, *args: Any) -> None:
        # Support Linear(x1, y1, x2, y2, stops) or Linear((x1, y1), (x2, y2), stops).
        if len(args) == 5:
            x1, y1, x2, y2, stops = args
            self.start = (x1, y1)
            self.end = (x2, y2)
        elif len(args) == 3:
            start, end, stops = args
            self.start = start
            self.end = end
        else:
            raise SceneError("Linear(): expected (x1, y1, x2, y2, stops) or (start, end, stops)")
        self.stops = list(stops)


class Radial:
    """Radial gradient fill."""

    def __init__(self, *args: Any) -> None:
        # Support Radial(cx, cy, r, stops) or Radial((cx, cy), r, stops).
        if len(args) == 4:
            cx, cy, r, stops = args
            self.center = (cx, cy)
            self.radius = r
        elif len(args) == 3:
            center, r, stops = args
            self.center = center
            self.radius = r
        else:
            raise SceneError("Radial(): expected (cx, cy, r, stops) or (center, r, stops)")
        self.stops = list(stops)


def _is_anim(value: Any) -> bool:
    return isinstance(value, AnimValue)


def _resolve_anim(
    value: AnimValue,
    duration_ms: float,
    name: str,
    val_checker: Callable[[Any, str], Any],
    *,
    is_rotation: bool = False,
) -> Keys:
    if isinstance(value, Loop):
        ratio = duration_ms / value.period_ms
        n_periods = round(ratio)
        if n_periods < 1 or abs(ratio - n_periods) > 1e-6:
            raise SceneError(
                f"{name}: loop period {value.period_ms:g} ms does not divide scene duration {duration_ms:g} ms"
            )
        samples: list[tuple[float, Any, str]] = []
        total_steps = n_periods * value.steps
        for idx in range(total_steps + 1):
            t_ms = duration_ms * idx / total_steps
            if idx == total_steps:
                phase = 1.0
            else:
                phase = (idx % value.steps) / value.steps
            samples.append((t_ms, value.fn(phase), "linear"))
        if n_periods > 1:
            # Verify periodic continuity at period seams too, not only at duration_ms.
            v0 = val_checker(samples[0][1], f"{name}[0]")
            v_end_period = val_checker(value.fn(1.0), f"{name}[period_end]")
            if not _values_match(v0, v_end_period, is_rotation=is_rotation):
                raise SceneError(f"{name}: loop function does not match at phase 0 and 1 ({v0!r} != {v_end_period!r})")
        resolved = Keys(*samples, jump=False)
    elif isinstance(value, Keys):
        resolved = value
    else:
        raise TypeError(f"Unexpected AnimValue: {value!r}")

    prev_t: float | None = None
    checked_kfs: list[Keyframe] = []
    for idx, kf in enumerate(resolved.keyframes):
        t = _check_num(kf.time_ms, f"{name}.key[{idx}].time")
        if t < 0 or t > duration_ms + _TOL:
            raise SceneError(f"{name}.key[{idx}]: time {t:g} ms is outside 0..{duration_ms:g} ms")
        t = min(t, duration_ms)
        if prev_t is not None:
            if t < prev_t - _TOL:
                raise SceneError(f"{name}.key[{idx}]: key times go backwards ({t:g} < {prev_t:g})")
            if t <= prev_t + _TOL:
                raise SceneError(f"{name}.key[{idx}]: duplicate key time {t:g} ms")
        prev_t = t
        val = val_checker(kf.value, f"{name}.key[{idx}].value")
        checked_kfs.append(Keyframe(t, val, kf.easing))

    if not resolved.jump and len(checked_kfs) >= 2:
        v_start = checked_kfs[0].value
        v_end = checked_kfs[-1].value
        if not _values_match(v_start, v_end, is_rotation=is_rotation):
            raise SceneError(
                f"{name}: animated value at 0 ms ({v_start!r}) differs from value at {duration_ms:g} ms ({v_end!r})"
            )

    return Keys(*(
        (kf.time_ms, kf.value, kf.easing) for kf in checked_kfs
    ), jump=resolved.jump)


def _values_match(a: Any, b: Any, *, is_rotation: bool = False) -> bool:
    if isinstance(a, (list, tuple)) and isinstance(b, (list, tuple)):
        if len(a) != len(b):
            return False
        return all(_values_match(x, y, is_rotation=False) for x, y in zip(a, b))
    if isinstance(a, (int, float)) and isinstance(b, (int, float)):
        if is_rotation:
            rem = (float(b) - float(a)) % 360.0
            return min(rem, 360.0 - rem) <= _TOL
        return abs(float(a) - float(b)) <= _TOL
    return a == b


def _check_scalar(val: Any, name: str) -> float:
    return _check_num(val, name)


def _check_pair(val: Any, name: str) -> tuple[float, float]:
    if not isinstance(val, (tuple, list)) or len(val) != 2:
        raise SceneError(f"{name}: expected (x, y) pair, got {val!r}")
    return (_check_num(val[0], f"{name}[0]"), _check_num(val[1], f"{name}[1]"))


def _check_alpha(val: Any, name: str) -> float:
    f = _check_num(val, name)
    if f < -_TOL or f > 1.0 + _TOL:
        raise SceneError(f"{name}: alpha {f:g} is outside 0..1")
    return min(1.0, max(0.0, f))


def _check_size(name: str, *props: Any) -> None:
    """The app's player refuses a file with anything scaled past ``MAX_SCALE``."""
    for prop in props:
        for value in [kf.value for kf in prop.keyframes] if isinstance(prop, Keys) else [prop]:
            for v in value if isinstance(value, (list, tuple)) else [value]:
                if abs(v) > MAX_SCALE + _TOL:
                    raise SceneError(f"{name}: scale {v:g}% is over {MAX_SCALE}%, the most the app plays")


def _scale_keys(
    val: Any,
    duration_ms: float,
    name: str,
    checker: Callable[[Any, str], float],
    factor: float,
    offset: float = 0.0,
    *,
    is_rotation: bool = False,
) -> float | Keys:
    if _is_anim(val):
        resolved = _resolve_anim(val, duration_ms, name, checker, is_rotation=is_rotation)
        return Keys(
            *((kf.time_ms, kf.value * factor + offset, kf.easing) for kf in resolved.keyframes),
            jump=resolved.jump,
        )
    return checker(val, name) * factor + offset


def _ms_to_frame(ms: float) -> float:
    return ms * FPS / 1000.0


def _export_scalar_prop(val: float | Keys) -> dict[str, Any]:
    if isinstance(val, Keys):
        kfs = val.keyframes
        if len(kfs) == 1:
            return {"a": 0, "k": kfs[0].value}
        return {"a": 1, "k": _build_lottie_keyframes(kfs, dims=1)}
    return {"a": 0, "k": val}


def _export_vec_prop(val: list[float] | Keys) -> dict[str, Any]:
    if isinstance(val, Keys):
        kfs = val.keyframes
        if len(kfs) == 1:
            return {"a": 0, "k": list(kfs[0].value)}
        dims = len(kfs[0].value)
        return {"a": 1, "k": _build_lottie_keyframes(kfs, dims=dims)}
    return {"a": 0, "k": list(val)}


def _build_lottie_keyframes(kfs: tuple[Keyframe, ...], dims: int) -> list[dict[str, Any]]:
    out: list[dict[str, Any]] = []
    for idx in range(len(kfs) - 1):
        curr = kfs[idx]
        nxt = kfs[idx + 1]
        s_val = [curr.value] if dims == 1 else list(curr.value)
        e_val = [nxt.value] if dims == 1 else list(nxt.value)
        entry: dict[str, Any] = {
            "t": _ms_to_frame(curr.time_ms),
            "s": s_val,
            "e": e_val,
        }
        bezier = EASINGS[nxt.easing]
        if bezier is None:
            entry["h"] = 1
        else:
            ox, oy, ix, iy = bezier
            entry["o"] = {"x": [ox] * dims, "y": [oy] * dims}
            entry["i"] = {"x": [ix] * dims, "y": [iy] * dims}
        out.append(entry)
    last = kfs[-1]
    last_val = [last.value] if dims == 1 else list(last.value)
    out.append({"t": _ms_to_frame(last.time_ms), "s": last_val})
    return out


def _can_merge_pairs(a: Keys, b: Keys) -> bool:
    if len(a.keyframes) != len(b.keyframes):
        return False
    for ka, kb in zip(a.keyframes, b.keyframes):
        if abs(ka.time_ms - kb.time_ms) > _TOL or ka.easing != kb.easing:
            return False
    return True


def _resolve_pair_or_split(
    x: Any,
    y: Any,
    duration_ms: float,
    name_x: str,
    name_y: str,
    factor: float = 1.0,
) -> tuple[list[float] | Keys, tuple[Keys, Keys] | None]:
    """Return either a single 2D prop (static or merged) or ``(x_keys, y_keys)`` to split."""
    rx = _scale_keys(x, duration_ms, name_x, _check_scalar, factor)
    ry = _scale_keys(y, duration_ms, name_y, _check_scalar, factor)

    if not isinstance(rx, Keys) and not isinstance(ry, Keys):
        return ([rx, ry], None)
    if isinstance(rx, Keys) and not isinstance(ry, Keys):
        merged = Keys(
            *((kf.time_ms, [kf.value, ry], kf.easing) for kf in rx.keyframes),
            jump=rx.jump,
        )
        return (merged, None)
    if isinstance(ry, Keys) and not isinstance(rx, Keys):
        merged = Keys(
            *((kf.time_ms, [rx, kf.value], kf.easing) for kf in ry.keyframes),
            jump=ry.jump,
        )
        return (merged, None)
    assert isinstance(rx, Keys) and isinstance(ry, Keys)
    if _can_merge_pairs(rx, ry):
        merged = Keys(
            *((ka.time_ms, [ka.value, kb.value], ka.easing) for ka, kb in zip(rx.keyframes, ry.keyframes)),
            jump=rx.jump or ry.jump,
        )
        return (merged, None)
    return ([0.0, 0.0], (rx, ry))


def _make_tr(
    *,
    anchor: list[float] | Keys | None = None,
    pos: list[float] | Keys | None = None,
    scale: list[float] | Keys | None = None,
    rot: float | Keys = 0.0,
    opacity: float | Keys = 100.0,
) -> dict[str, Any]:
    return {
        "ty": "tr",
        "a": _export_vec_prop(anchor if anchor is not None else [0.0, 0.0]),
        "p": _export_vec_prop(pos if pos is not None else [0.0, 0.0]),
        "s": _export_vec_prop(scale if scale is not None else [100.0, 100.0]),
        "r": _export_scalar_prop(rot),
        "o": _export_scalar_prop(opacity),
    }


def _wrap_split_groups(
    inner_items: list[dict[str, Any]],
    *,
    pos_split: tuple[Keys, Keys] | None = None,
    scale_split: tuple[Keys, Keys] | None = None,
    base_pos: list[float] | Keys = (0.0, 0.0),
    base_scale: list[float] | Keys = (100.0, 100.0),
    anchor: list[float] | Keys = (0.0, 0.0),
    rot: float | Keys = 0.0,
    opacity: float | Keys = 100.0,
) -> dict[str, Any]:
    """Emit a ``gr`` item, nesting axis wrappers when x/y have distinct schedules.

    When x and y are animated independently with different key times or easings,
    splitting them into nested standard ``gr`` transforms guarantees identical
    playback in both ThorVG and lottie-web without relying on split-dimension ``s:true``.
    """
    items = list(inner_items)
    if scale_split is not None:
        sx_keys, sy_keys = scale_split
        sy_prop = Keys(*((kf.time_ms, [100.0, kf.value], kf.easing) for kf in sy_keys.keyframes), jump=sy_keys.jump)
        sx_prop = Keys(*((kf.time_ms, [kf.value, 100.0], kf.easing) for kf in sx_keys.keyframes), jump=sx_keys.jump)
        # Apply anchor inside the innermost scale if needed.
        items = [{"ty": "gr", "it": [*items, _make_tr(anchor=list(anchor) if isinstance(anchor, tuple) else anchor, scale=sy_prop)]}]
        anchor_outer: list[float] | Keys = [0.0, 0.0]
        scale_outer: list[float] | Keys = sx_prop
    else:
        anchor_outer = list(anchor) if isinstance(anchor, tuple) else anchor
        scale_outer = list(base_scale) if isinstance(base_scale, tuple) else base_scale

    if pos_split is not None:
        px_keys, py_keys = pos_split
        py_prop = Keys(*((kf.time_ms, [0.0, kf.value], kf.easing) for kf in py_keys.keyframes), jump=py_keys.jump)
        px_prop = Keys(*((kf.time_ms, [kf.value, 0.0], kf.easing) for kf in px_keys.keyframes), jump=px_keys.jump)
        inner_tr = _make_tr(anchor=anchor_outer, scale=scale_outer, rot=rot, opacity=opacity)
        mid_gr = {"ty": "gr", "it": [*items, inner_tr]}
        top_gr = {"ty": "gr", "it": [mid_gr, _make_tr(pos=py_prop)]}
        return {"ty": "gr", "it": [top_gr, _make_tr(pos=px_prop)]}

    pos_outer = list(base_pos) if isinstance(base_pos, tuple) else base_pos
    return {"ty": "gr", "it": [*items, _make_tr(anchor=anchor_outer, pos=pos_outer, scale=scale_outer, rot=rot, opacity=opacity)]}


def _resolve_paint(spec: Any, duration_ms: float, name: str, *, allow_gradient: bool) -> tuple[str, dict[str, Any]]:
    if isinstance(spec, (Linear, Radial)):
        if not allow_gradient:
            raise SceneError(f"{name}: gradients are only supported for fills, not strokes")
        return ("gradient", _export_gradient(spec, duration_ms, name))

    if isinstance(spec, tuple):
        if len(spec) != 2:
            raise SceneError(f"{name}: expected (colour, alpha), got {spec!r}")
        colour, alpha = spec
        rgb = _parse_hex_rgb(colour, f"{name}.colour")
        opacity = _scale_keys(alpha, duration_ms, f"{name}.alpha", _check_alpha, 100.0)
        return ("solid", {"rgb": rgb, "opacity": opacity})

    if isinstance(spec, str):
        rgb = _parse_hex_rgb(spec, name)
        return ("solid", {"rgb": rgb, "opacity": 100.0})

    raise SceneError(f"{name}: invalid paint specification {spec!r}")


def _parse_stop(stop: Any, name: str) -> tuple[float, list[float], float]:
    if not isinstance(stop, (tuple, list)) or len(stop) not in (2, 3):
        raise SceneError(f"{name}: expected (offset, colour[, alpha]), got {stop!r}")
    offset = _check_num(stop[0], f"{name}.offset")
    if offset < -_TOL or offset > 1.0 + _TOL:
        raise SceneError(f"{name}.offset: {offset:g} is outside 0..1")
    offset = min(1.0, max(0.0, offset))
    if len(stop) == 2:
        paint = stop[1]
        if isinstance(paint, tuple):
            if len(paint) != 2:
                raise SceneError(f"{name}: expected (colour, alpha), got {paint!r}")
            rgb = _parse_hex_rgb(paint[0], f"{name}.colour")
            alpha = _check_alpha(paint[1], f"{name}.alpha")
        else:
            rgb = _parse_hex_rgb(paint, f"{name}.colour")
            alpha = 1.0
    else:
        rgb = _parse_hex_rgb(stop[1], f"{name}.colour")
        alpha = _check_alpha(stop[2], f"{name}.alpha")
    return (offset, rgb, alpha)


def _export_gradient(grad: Linear | Radial, duration_ms: float, name: str) -> dict[str, Any]:
    if len(grad.stops) < 2:
        raise SceneError(f"{name}: gradient requires at least 2 stops")
    parsed_stops = [_parse_stop(s, f"{name}.stop[{i}]") for i, s in enumerate(grad.stops)]
    parsed_stops.sort(key=lambda s: s[0])

    flat: list[float] = []
    has_alpha = any(s[2] < 1.0 - _TOL for s in parsed_stops)
    for offset, rgb, _ in parsed_stops:
        flat.extend([offset, rgb[0], rgb[1], rgb[2]])
    if has_alpha:
        for offset, _, alpha in parsed_stops:
            flat.extend([offset, alpha])

    if isinstance(grad, Linear):
        s_pair, s_split = _resolve_pair_or_split(grad.start[0], grad.start[1], duration_ms, f"{name}.x1", f"{name}.y1")
        e_pair, e_split = _resolve_pair_or_split(grad.end[0], grad.end[1], duration_ms, f"{name}.x2", f"{name}.y2")
        if s_split is not None or e_split is not None:
            raise SceneError(f"{name}: linear gradient endpoints cannot have mismatched x/y key schedules")
        return {
            "t": 1,
            "s": _export_vec_prop(s_pair),
            "e": _export_vec_prop(e_pair),
            "p": len(parsed_stops),
            "k": flat,
        }

    # Radial gradient: end point sits at (cx + r, cy).
    c_pair, c_split = _resolve_pair_or_split(grad.center[0], grad.center[1], duration_ms, f"{name}.cx", f"{name}.cy")
    r_val = _scale_keys(grad.radius, duration_ms, f"{name}.r", _check_scalar, 1.0)
    if isinstance(r_val, float) and r_val < 0:
        raise SceneError(f"{name}.r: radius must be >= 0, got {r_val}")
    if c_split is not None:
        raise SceneError(f"{name}: radial gradient center cannot have mismatched x/y key schedules")
    if isinstance(c_pair, Keys) or isinstance(r_val, Keys):
        if isinstance(c_pair, Keys) and isinstance(r_val, Keys) and not _can_merge_pairs(c_pair, r_val):
            raise SceneError(f"{name}: radial gradient center and radius key schedules do not match")
        if isinstance(c_pair, Keys) and not isinstance(r_val, Keys):
            e_pair: list[float] | Keys = Keys(
                *((kf.time_ms, [kf.value[0] + r_val, kf.value[1]], kf.easing) for kf in c_pair.keyframes),
                jump=c_pair.jump,
            )
        elif isinstance(r_val, Keys) and not isinstance(c_pair, Keys):
            e_pair = Keys(
                *((kf.time_ms, [c_pair[0] + kf.value, c_pair[1]], kf.easing) for kf in r_val.keyframes),
                jump=r_val.jump,
            )
        else:
            assert isinstance(c_pair, Keys) and isinstance(r_val, Keys)
            e_pair = Keys(
                *((ka.time_ms, [ka.value[0] + kb.value, ka.value[1]], ka.easing) for ka, kb in zip(c_pair.keyframes, r_val.keyframes)),
                jump=c_pair.jump or r_val.jump,
            )
    else:
        e_pair = [c_pair[0] + r_val, c_pair[1]]
    return {
        "t": 2,
        "s": _export_vec_prop(c_pair),
        "e": _export_vec_prop(e_pair),
        "p": len(parsed_stops),
        "k": flat,
    }


def _build_style_items(
    fill: Any,
    stroke: Any,
    width: Any,
    cap: str,
    join: str,
    fill_rule: str,
    duration_ms: float,
    name: str,
) -> list[dict[str, Any]]:
    if fill_rule not in ("nonzero", "evenodd"):
        raise SceneError(f"{name}: unknown fill_rule {fill_rule!r}")
    r_code = 2 if fill_rule == "evenodd" else 1
    items: list[dict[str, Any]] = []

    # In Lottie, earlier items in a group draw on top of later items, so stroke goes before fill.
    if stroke is not None:
        kind, s_data = _resolve_paint(stroke, duration_ms, f"{name}.stroke", allow_gradient=False)
        assert kind == "solid"
        w_val = _scale_keys(width, duration_ms, f"{name}.width", _check_scalar, 1.0)
        if isinstance(w_val, float) and w_val < 0:
            raise SceneError(f"{name}.width: stroke width must be >= 0, got {w_val}")
        cap_map = {"butt": 1, "round": 2}
        join_map = {"miter": 1, "round": 2, "bevel": 3}
        if cap not in cap_map:
            raise SceneError(f"{name}.cap: expected 'round' or 'butt', got {cap!r}")
        if join not in join_map:
            raise SceneError(f"{name}.join: expected 'miter', 'round', or 'bevel', got {join!r}")
        items.append({
            "ty": "st",
            "c": {"a": 0, "k": s_data["rgb"]},
            "o": _export_scalar_prop(s_data["opacity"]),
            "w": _export_scalar_prop(w_val),
            "lc": cap_map[cap],
            "lj": join_map[join],
            "ml": 4,
        })

    if fill is not None:
        kind, f_data = _resolve_paint(fill, duration_ms, f"{name}.fill", allow_gradient=True)
        if kind == "solid":
            items.append({
                "ty": "fl",
                "c": {"a": 0, "k": f_data["rgb"]},
                "o": _export_scalar_prop(f_data["opacity"]),
                "r": r_code,
            })
        else:
            items.append({
                "ty": "gf",
                "t": f_data["t"],
                "s": f_data["s"],
                "e": f_data["e"],
                "g": {"p": f_data["p"], "k": {"a": 0, "k": f_data["k"]}},
                "o": {"a": 0, "k": 100},
                "r": r_code,
            })
    return items


def _rounded_rect_vertices(x: float, y: float, w: float, h: float, r: float) -> dict[str, Any]:
    if w < 0 or h < 0:
        raise SceneError(f"clip: width and height must be >= 0, got {w}x{h}")
    if r < 0:
        raise SceneError(f"clip: radius must be >= 0, got {r}")
    r = min(r, w / 2.0, h / 2.0)
    if r <= _TOL:
        return {
            "c": True,
            "v": [[x, y], [x + w, y], [x + w, y + h], [x, y + h]],
            "i": [[0, 0], [0, 0], [0, 0], [0, 0]],
            "o": [[0, 0], [0, 0], [0, 0], [0, 0]],
        }
    k = r * _KAPPA
    # Emit the 8 corner tangency points clockwise, omitting zero-length straight spans.
    candidates = [
        ([x + r, y], [-k, 0], [0, 0]),
        ([x + w - r, y], [0, 0], [k, 0]),
        ([x + w, y + r], [0, -k], [0, 0]),
        ([x + w, y + h - r], [0, 0], [0, k]),
        ([x + w - r, y + h], [k, 0], [0, 0]),
        ([x + r, y + h], [0, 0], [-k, 0]),
        ([x, y + h - r], [0, k], [0, 0]),
        ([x, y + r], [0, 0], [0, -k]),
    ]
    v: list[list[float]] = []
    i_pts: list[list[float]] = []
    o_pts: list[list[float]] = []
    for pt, ih, oh in candidates:
        if v and abs(pt[0] - v[-1][0]) <= _TOL and abs(pt[1] - v[-1][1]) <= _TOL:
            o_pts[-1] = oh
        else:
            v.append(pt)
            i_pts.append(ih)
            o_pts.append(oh)
    if len(v) > 1 and abs(v[-1][0] - v[0][0]) <= _TOL and abs(v[-1][1] - v[0][1]) <= _TOL:
        i_pts[0] = i_pts[-1]
        v.pop()
        i_pts.pop()
        o_pts.pop()
    return {"c": True, "v": v, "i": i_pts, "o": o_pts}


@dataclass
class _RectShape:
    x: Any
    y: Any
    w: Any
    h: Any
    radius: Any
    fill: Any
    stroke: Any
    width: Any
    cap: str
    name: str

    def to_lottie(self, duration_ms: float) -> dict[str, Any]:
        w_val = _scale_keys(self.w, duration_ms, f"{self.name}.w", _check_scalar, 1.0)
        h_val = _scale_keys(self.h, duration_ms, f"{self.name}.h", _check_scalar, 1.0)
        r_val = _scale_keys(self.radius, duration_ms, f"{self.name}.radius", _check_scalar, 1.0)
        x_val = _scale_keys(self.x, duration_ms, f"{self.name}.x", _check_scalar, 1.0)
        y_val = _scale_keys(self.y, duration_ms, f"{self.name}.y", _check_scalar, 1.0)

        if isinstance(w_val, float) and w_val < 0:
            raise SceneError(f"{self.name}.w: width must be >= 0, got {w_val}")
        if isinstance(h_val, float) and h_val < 0:
            raise SceneError(f"{self.name}.h: height must be >= 0, got {h_val}")
        if isinstance(r_val, float) and r_val < 0:
            raise SceneError(f"{self.name}.radius: radius must be >= 0, got {r_val}")

        styles = _build_style_items(
            self.fill, self.stroke, self.width, self.cap, "round", "nonzero", duration_ms, self.name
        )

        # Fast path when size is static: fold w/2, h/2 into rect center.
        if not isinstance(w_val, Keys) and not isinstance(h_val, Keys):
            cx_arg: Any = x_val + w_val / 2.0 if isinstance(x_val, float) else Keys(
                *((kf.time_ms, kf.value + w_val / 2.0, kf.easing) for kf in x_val.keyframes), jump=x_val.jump
            )
            cy_arg: Any = y_val + h_val / 2.0 if isinstance(y_val, float) else Keys(
                *((kf.time_ms, kf.value + h_val / 2.0, kf.easing) for kf in y_val.keyframes), jump=y_val.jump
            )
            p_prop, p_split = _resolve_pair_or_split(cx_arg, cy_arg, duration_ms, f"{self.name}.x", f"{self.name}.y")
            rc = {
                "ty": "rc",
                "d": 1,
                "p": _export_vec_prop([0.0, 0.0] if p_split else p_prop),
                "s": _export_vec_prop([w_val, h_val]),
                "r": _export_scalar_prop(r_val),
            }
            return _wrap_split_groups([rc, *styles], pos_split=p_split)

        # Animated size: keep top-left (x, y) in outer transform and (w/2, h/2) as rect center.
        s_prop, s_split = _resolve_pair_or_split(w_val, h_val, duration_ms, f"{self.name}.w", f"{self.name}.h")
        if s_split is not None:
            raise SceneError(f"{self.name}: animated w and h must share keyframe times and easings")
        half_w = w_val / 2.0 if isinstance(w_val, float) else Keys(
            *((kf.time_ms, kf.value / 2.0, kf.easing) for kf in w_val.keyframes), jump=w_val.jump
        )
        half_h = h_val / 2.0 if isinstance(h_val, float) else Keys(
            *((kf.time_ms, kf.value / 2.0, kf.easing) for kf in h_val.keyframes), jump=h_val.jump
        )
        c_prop, _ = _resolve_pair_or_split(half_w, half_h, duration_ms, f"{self.name}.w", f"{self.name}.h")
        rc = {
            "ty": "rc",
            "d": 1,
            "p": _export_vec_prop(c_prop),
            "s": _export_vec_prop(s_prop),
            "r": _export_scalar_prop(r_val),
        }
        p_prop, p_split = _resolve_pair_or_split(x_val, y_val, duration_ms, f"{self.name}.x", f"{self.name}.y")
        return _wrap_split_groups([rc, *styles], pos_split=p_split, base_pos=p_prop)


@dataclass
class _CircleShape:
    cx: Any
    cy: Any
    d: Any
    fill: Any
    stroke: Any
    width: Any
    name: str

    def to_lottie(self, duration_ms: float) -> dict[str, Any]:
        d_val = _scale_keys(self.d, duration_ms, f"{self.name}.d", _check_scalar, 1.0)
        if isinstance(d_val, float) and d_val < 0:
            raise SceneError(f"{self.name}.d: diameter must be >= 0, got {d_val}")
        s_prop, _ = _resolve_pair_or_split(d_val, d_val, duration_ms, f"{self.name}.d", f"{self.name}.d")
        p_prop, p_split = _resolve_pair_or_split(self.cx, self.cy, duration_ms, f"{self.name}.cx", f"{self.name}.cy")
        styles = _build_style_items(
            self.fill, self.stroke, self.width, "round", "round", "nonzero", duration_ms, self.name
        )
        el = {
            "ty": "el",
            "d": 1,
            "p": _export_vec_prop([0.0, 0.0] if p_split else p_prop),
            "s": _export_vec_prop(s_prop),
        }
        return _wrap_split_groups([el, *styles], pos_split=p_split)


@dataclass
class _ArcShape:
    cx: Any
    cy: Any
    d: Any
    start: Any
    end: Any
    fill: Any
    stroke: Any
    width: Any
    cap: str
    name: str

    def to_lottie(self, duration_ms: float) -> dict[str, Any]:
        d_val = _scale_keys(self.d, duration_ms, f"{self.name}.d", _check_scalar, 1.0)
        if isinstance(d_val, float) and d_val < 0:
            raise SceneError(f"{self.name}.d: diameter must be >= 0, got {d_val}")
        s_prop, _ = _resolve_pair_or_split(d_val, d_val, duration_ms, f"{self.name}.d", f"{self.name}.d")
        p_prop, p_split = _resolve_pair_or_split(self.cx, self.cy, duration_ms, f"{self.name}.cx", f"{self.name}.cy")

        start_raw = _scale_keys(self.start, duration_ms, f"{self.name}.start", _check_scalar, 1.0)
        end_raw = _scale_keys(self.end, duration_ms, f"{self.name}.end", _check_scalar, 1.0)

        # Keep trim percentages within 0..100 by shifting static start into offset `o`
        # whenever start < 0 or end > 360.
        if not isinstance(start_raw, Keys) and (
            start_raw < 0 or (isinstance(end_raw, float) and end_raw > 360) or (
                isinstance(end_raw, Keys) and any(kf.value > 360 for kf in end_raw.keyframes)
            )
        ):
            o_deg: float = start_raw
            tm_s: float | Keys = 0.0
            if isinstance(end_raw, Keys):
                tm_e: float | Keys = Keys(
                    *((kf.time_ms, (kf.value - start_raw) * 100.0 / 360.0, kf.easing) for kf in end_raw.keyframes),
                    jump=end_raw.jump,
                )
            else:
                tm_e = (end_raw - start_raw) * 100.0 / 360.0
        else:
            o_deg = 0.0
            tm_s = start_raw * 100.0 / 360.0 if isinstance(start_raw, float) else Keys(
                *((kf.time_ms, kf.value * 100.0 / 360.0, kf.easing) for kf in start_raw.keyframes),
                jump=start_raw.jump,
            )
            tm_e = end_raw * 100.0 / 360.0 if isinstance(end_raw, float) else Keys(
                *((kf.time_ms, kf.value * 100.0 / 360.0, kf.easing) for kf in end_raw.keyframes),
                jump=end_raw.jump,
            )

        el = {
            "ty": "el",
            "d": 1,
            "p": _export_vec_prop([0.0, 0.0] if p_split else p_prop),
            "s": _export_vec_prop(s_prop),
        }
        tm = {
            "ty": "tm",
            "s": _export_scalar_prop(tm_s),
            "e": _export_scalar_prop(tm_e),
            "o": _export_scalar_prop(o_deg),
            "m": 1,
        }
        styles = _build_style_items(
            self.fill, self.stroke, self.width, self.cap, "round", "nonzero", duration_ms, self.name
        )
        return _wrap_split_groups([el, tm, *styles], pos_split=p_split)


@dataclass
class _PathShape:
    subpaths: list[dict[str, Any]]
    fill: Any
    stroke: Any
    width: Any
    cap: str
    join: str
    fill_rule: str
    name: str

    def to_lottie(self, duration_ms: float) -> dict[str, Any]:
        sh_items: list[dict[str, Any]] = []
        for idx, sp in enumerate(self.subpaths):
            v_pts = [[_check_num(p[0], f"{self.name}.v[{idx}][0]"), _check_num(p[1], f"{self.name}.v[{idx}][1]")] for p in sp["v"]]
            i_pts = [[_check_num(p[0], f"{self.name}.i[{idx}][0]"), _check_num(p[1], f"{self.name}.i[{idx}][1]")] for p in sp["i"]]
            o_pts = [[_check_num(p[0], f"{self.name}.o[{idx}][0]"), _check_num(p[1], f"{self.name}.o[{idx}][1]")] for p in sp["o"]]
            sh_items.append({
                "ty": "sh",
                "d": 1,
                "ks": {"a": 0, "k": {"c": bool(sp["c"]), "v": v_pts, "i": i_pts, "o": o_pts}},
            })
        styles = _build_style_items(
            self.fill, self.stroke, self.width, self.cap, self.join, self.fill_rule, duration_ms, self.name
        )
        return {"ty": "gr", "it": [*sh_items, *styles, _make_tr()]}


class Group:
    """A container of shapes and child groups with a shared transform."""

    def __init__(
        self,
        *,
        x: Any = 0,
        y: Any = 0,
        rotation: Any = 0,
        scale: Any = 1,
        opacity: Any = 1,
        anchor: Any = (0, 0),
        _name: str = "layer",
    ) -> None:
        self.x = x
        self.y = y
        self.rotation = rotation
        self.scale = scale
        self.opacity = opacity
        self.anchor = anchor
        self._name = _name
        # Stored in painter's order (bottom first, top last); reversed on export.
        self._children: list[Any] = []

    def group(
        self,
        x: Any = 0,
        y: Any = 0,
        rotation: Any = 0,
        scale: Any = 1,
        opacity: Any = 1,
        anchor: Any = (0, 0),
    ) -> Group:
        child = Group(
            x=x,
            y=y,
            rotation=rotation,
            scale=scale,
            opacity=opacity,
            anchor=anchor,
            _name=f"{self._name}.group[{len(self._children)}]",
        )
        self._children.append(child)
        return child

    def rect(
        self,
        x: Any,
        y: Any,
        w: Any,
        h: Any,
        radius: Any = 0,
        fill: Any = None,
        stroke: Any = None,
        width: Any = 1,
        cap: str = "round",
    ) -> None:
        self._children.append(
            _RectShape(
                x=x,
                y=y,
                w=w,
                h=h,
                radius=radius,
                fill=fill,
                stroke=stroke,
                width=width,
                cap=cap,
                name=f"{self._name}.rect[{len(self._children)}]",
            )
        )

    def circle(
        self,
        cx: Any,
        cy: Any,
        d: Any,
        fill: Any = None,
        stroke: Any = None,
        width: Any = 1,
    ) -> None:
        self._children.append(
            _CircleShape(
                cx=cx,
                cy=cy,
                d=d,
                fill=fill,
                stroke=stroke,
                width=width,
                name=f"{self._name}.circle[{len(self._children)}]",
            )
        )

    def arc(
        self,
        cx: Any,
        cy: Any,
        d: Any,
        start: Any,
        end: Any,
        fill: Any = None,
        stroke: Any = None,
        width: Any = 1,
        cap: str = "round",
    ) -> None:
        self._children.append(
            _ArcShape(
                cx=cx,
                cy=cy,
                d=d,
                start=start,
                end=end,
                fill=fill,
                stroke=stroke,
                width=width,
                cap=cap,
                name=f"{self._name}.arc[{len(self._children)}]",
            )
        )

    def path(
        self,
        d: str,
        fill: Any = None,
        stroke: Any = None,
        width: Any = 1,
        cap: str = "round",
        join: str = "round",
        fill_rule: str = "nonzero",
    ) -> None:
        from .svgpath import parse_svg_path

        subpaths = parse_svg_path(d)
        self._children.append(
            _PathShape(
                subpaths=subpaths,
                fill=fill,
                stroke=stroke,
                width=width,
                cap=cap,
                join=join,
                fill_rule=fill_rule,
                name=f"{self._name}.path[{len(self._children)}]",
            )
        )

    def polyline(
        self,
        points: list[tuple[Any, Any]] | tuple[tuple[Any, Any], ...],
        closed: bool = False,
        fill: Any = None,
        stroke: Any = None,
        width: Any = 1,
        cap: str = "round",
        join: str = "round",
    ) -> None:
        name = f"{self._name}.polyline[{len(self._children)}]"
        pts = list(points)
        if not pts:
            raise SceneError(f"{name}: polyline requires at least one point")
        v = []
        for idx, pt in enumerate(pts):
            px, py = _check_pair(pt, f"{name}.points[{idx}]")
            v.append([px, py])
        zeros = [[0.0, 0.0] for _ in v]
        self._children.append(
            _PathShape(
                subpaths=[{"c": bool(closed), "v": v, "i": zeros, "o": list(zeros)}],
                fill=fill,
                stroke=stroke,
                width=width,
                cap=cap,
                join=join,
                fill_rule="nonzero",
                name=name,
            )
        )

    def icon(self, name: str, cx: Any, cy: Any, size: Any, fill: Any = None) -> Group:
        from .svgpath import add_icon

        return add_icon(self, name, cx, cy, size, fill=fill)

    def _add_raw_subpaths(
        self,
        subpaths: list[dict[str, Any]],
        *,
        fill: Any = None,
        stroke: Any = None,
        width: Any = 1,
        cap: str = "round",
        join: str = "round",
        fill_rule: str = "nonzero",
    ) -> None:
        self._children.append(
            _PathShape(
                subpaths=subpaths,
                fill=fill,
                stroke=stroke,
                width=width,
                cap=cap,
                join=join,
                fill_rule=fill_rule,
                name=f"{self._name}.svg[{len(self._children)}]",
            )
        )

    def to_lottie(self, duration_ms: float) -> dict[str, Any]:
        # Lottie lists topmost items first; reverse painter's order on output.
        exported_children = [child.to_lottie(duration_ms) for child in reversed(self._children)]

        pos_prop, pos_split = _resolve_pair_or_split(
            self.x, self.y, duration_ms, f"{self._name}.x", f"{self._name}.y"
        )

        if isinstance(self.scale, AnimValue):
            # Support both scalar scale keys and (sx, sy) pair scale keys.
            def _check_scalar_or_pair(v: Any, n: str) -> tuple[float, float]:
                if isinstance(v, (tuple, list)):
                    px, py = _check_pair(v, n)
                    return (px * 100.0, py * 100.0)
                sv = _check_scalar(v, n) * 100.0
                return (sv, sv)

            s_resolved = _resolve_anim(self.scale, duration_ms, f"{self._name}.scale", _check_scalar_or_pair)
            scale_prop: list[float] | Keys = Keys(
                *((kf.time_ms, [kf.value[0], kf.value[1]], kf.easing) for kf in s_resolved.keyframes),
                jump=s_resolved.jump,
            )
            scale_split: tuple[Keys, Keys] | None = None
        elif isinstance(self.scale, tuple):
            if len(self.scale) != 2:
                raise SceneError(f"{self._name}.scale: expected scalar or (sx, sy), got {self.scale!r}")
            scale_prop, scale_split = _resolve_pair_or_split(
                self.scale[0], self.scale[1], duration_ms, f"{self._name}.scale[0]", f"{self._name}.scale[1]", factor=100.0
            )
        else:
            sv = _check_scalar(self.scale, f"{self._name}.scale") * 100.0
            scale_prop = [sv, sv]
            scale_split = None
        _check_size(f"{self._name}.scale", *(scale_split or (scale_prop,)))

        if isinstance(self.anchor, AnimValue):
            anc_resolved = _resolve_anim(self.anchor, duration_ms, f"{self._name}.anchor", _check_pair)
            anc_prop: list[float] | Keys = Keys(
                *((kf.time_ms, [kf.value[0], kf.value[1]], kf.easing) for kf in anc_resolved.keyframes),
                jump=anc_resolved.jump,
            )
        else:
            ax, ay = _check_pair(self.anchor, f"{self._name}.anchor")
            anc_prop = [ax, ay]

        rot_prop = _scale_keys(self.rotation, duration_ms, f"{self._name}.rotation", _check_scalar, 1.0, is_rotation=True)
        op_prop = _scale_keys(self.opacity, duration_ms, f"{self._name}.opacity", _check_alpha, 100.0)

        return _wrap_split_groups(
            exported_children,
            pos_split=pos_split,
            scale_split=scale_split,
            base_pos=pos_prop,
            base_scale=scale_prop,
            anchor=anc_prop,
            rot=rot_prop,
            opacity=op_prop,
        )


class _Layer(Group):
    def __init__(self, clip: tuple[Any, Any, Any, Any, Any] | None, opacity: Any, index: int) -> None:
        super().__init__(_name=f"layer[{index}]", opacity=opacity)
        self.clip = clip
        self._index = index

    def to_layer_dict(self, duration_ms: float, lottie_ind: int) -> dict[str, Any]:
        # Lottie lists topmost items first; reverse painter's order on output.
        shapes = [child.to_lottie(duration_ms) for child in reversed(self._children)]
        layer: dict[str, Any] = {
            "ddd": 0,
            "ind": lottie_ind,
            "ty": 4,
            "nm": f"layer_{self._index}",
            "sr": 1,
            "ks": {
                "o": _export_scalar_prop(
                    _scale_keys(self.opacity, duration_ms, f"{self._name}.opacity", _check_alpha, 100.0)),
                "r": {"a": 0, "k": 0},
                # Shift layer origin from Lottie top-left (0, 0) to canvas centre (180, 180).
                "p": {"a": 0, "k": [WIDTH / 2.0, HEIGHT / 2.0]},
                "a": {"a": 0, "k": [0, 0]},
                "s": {"a": 0, "k": [100, 100]},
            },
            "ao": 0,
            "shapes": shapes,
            "ip": 0,
            "op": _ms_to_frame(duration_ms),
            "st": 0,
        }
        if self.clip is not None:
            if not isinstance(self.clip, (tuple, list)) or len(self.clip) != 5:
                raise SceneError(f"{self._name}.clip: expected (x, y, w, h, radius), got {self.clip!r}")
            cx = _check_num(self.clip[0], f"{self._name}.clip.x")
            cy = _check_num(self.clip[1], f"{self._name}.clip.y")
            cw = _check_num(self.clip[2], f"{self._name}.clip.w")
            ch = _check_num(self.clip[3], f"{self._name}.clip.h")
            cr = _check_num(self.clip[4], f"{self._name}.clip.radius")
            layer["hasMask"] = True
            layer["masksProperties"] = [
                {
                    "inv": False,
                    "mode": "a",
                    "pt": {"a": 0, "k": _rounded_rect_vertices(cx, cy, cw, ch, cr)},
                    "o": {"a": 0, "k": 100},
                    # No expansion; lottie-web reads it unasked and fails on a mask without it.
                    "x": {"a": 0, "k": 0},
                }
            ]
        return layer


class Scene:
    """A 360x360, 60 fps endless-loop Lottie scene."""

    def __init__(self, duration_ms: float) -> None:
        self.duration_ms = _check_num(duration_ms, "Scene.duration_ms")
        if self.duration_ms <= 0:
            raise SceneError(f"Scene.duration_ms: must be > 0, got {self.duration_ms}")
        self._layers: list[_Layer] = []

    def layer(self, clip: tuple[Any, Any, Any, Any, Any] | None = None, opacity: Any = 1.0) -> Group:
        """Append a shape layer on top of existing layers and return its root group.

        ``opacity`` is the finished layer's: what's covered in it stays so while
        it fades. A group's goes to each of its shapes by itself, and
        those under others show through.
        """
        layer = _Layer(clip=clip, opacity=opacity, index=len(self._layers))
        self._layers.append(layer)
        return layer

    def check(self) -> None:
        """Validate the whole scene and raise ``SceneError`` on the first problem."""
        self._build_dict()

    def _build_dict(self) -> dict[str, Any]:
        # Reverse layers so topmost (last added) is first in Lottie `layers`.
        layers = [
            layer.to_layer_dict(self.duration_ms, idx + 1)
            for idx, layer in enumerate(reversed(self._layers))
        ]
        raw = {
            "v": LOTTIE_VERSION,
            "fr": FPS,
            "ip": 0,
            "op": _ms_to_frame(self.duration_ms),
            "w": WIDTH,
            "h": HEIGHT,
            "nm": "Scene",
            "ddd": 0,
            "layers": layers,
        }
        return _clean_tree(raw)

    def to_dict(self) -> dict[str, Any]:
        """Validate and export the scene as a Lottie JSON-compatible dictionary."""
        return self._build_dict()

    def to_json(self) -> str:
        """Validate and serialize the scene as deterministic compact JSON."""
        data = self.to_dict()
        return json.dumps(data, sort_keys=True, separators=(",", ":"), ensure_ascii=False)
