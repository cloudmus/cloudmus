"""Tests for highlights/lib/lottie.py."""

import json
import math

import pytest

from lib import app
from lib.lottie import EASINGS, Linear, Radial, Scene, SceneError, keys, loop
from lib.parts import (
    ACCENT,
    WHITE,
    badge,
    floating,
    glass_panel,
    pointer,
    tap_ripple,
)

ALLOWED_SHAPE_TYPES = {"gr", "sh", "rc", "el", "fl", "st", "gf", "tm", "tr"}


def _assert_contract(data: dict) -> None:
    assert data["w"] == 360
    assert data["h"] == 360
    assert data["fr"] == 60
    assert data["ip"] == 0
    assert data["op"] > 0
    assert "assets" not in data
    assert "markers" not in data
    assert "chars" not in data

    def _walk(node: object) -> None:
        if isinstance(node, dict):
            assert "ef" not in node
            assert "bm" not in node
            assert "tt" not in node
            assert "td" not in node
            if "ty" in node and isinstance(node["ty"], str):
                assert node["ty"] in ALLOWED_SHAPE_TYPES
            for k, v in node.items():
                if k == "x" and isinstance(v, str):
                    pytest.fail("Expressions are forbidden in Lottie output")
                _walk(v)
        elif isinstance(node, list):
            for item in node:
                _walk(item)

    for layer in data["layers"]:
        assert layer["ty"] == 4
        for mask in layer.get("masksProperties", []):
            assert mask["mode"] == "a"
        _walk(layer)


def test_painters_order_layers_groups_shapes() -> None:
    s = Scene(1000)
    bottom_layer = s.layer()
    bottom_layer.circle(0, 0, 10, fill="#111111")

    top_layer = s.layer()
    top_layer.rect(-10, -10, 20, 20, fill="#222222")
    top_layer.circle(0, 0, 10, fill="#333333")
    g = top_layer.group()
    g.rect(0, 0, 5, 5, fill="#444444")
    g.circle(0, 0, 5, fill="#555555")

    d = s.to_dict()
    _assert_contract(d)

    # Topmost layer comes first in Lottie.
    assert len(d["layers"]) == 2
    assert d["layers"][0]["nm"] == "layer_1"
    assert d["layers"][1]["nm"] == "layer_0"

    # Inside top_layer.shapes: g (added last) -> circle -> rect (added first).
    shapes = d["layers"][0]["shapes"]
    assert len(shapes) == 3
    # Last item in g.it must be tr; shapes before tr are reversed (circle then rect).
    g_it = shapes[0]["it"]
    assert g_it[-1]["ty"] == "tr"
    assert g_it[0]["it"][0]["ty"] == "el"
    assert g_it[1]["it"][0]["ty"] == "rc"

    assert shapes[1]["it"][0]["ty"] == "el"
    assert shapes[2]["it"][0]["ty"] == "rc"


def test_clip_rounded_rect_mask() -> None:
    s = Scene(1000)
    layer = s.layer(clip=(-50, -40, 100, 80, 12))
    layer.rect(-60, -50, 120, 100, fill="#FFFFFF")

    d = s.to_dict()
    _assert_contract(d)
    l0 = d["layers"][0]
    assert l0["hasMask"] is True
    masks = l0["masksProperties"]
    assert len(masks) == 1
    assert masks[0]["mode"] == "a"
    # lottie-web draws nothing at all when a mask lacks its expansion.
    assert masks[0]["x"] == {"a": 0, "k": 0}
    pt = masks[0]["pt"]["k"]
    assert pt["c"] is True
    assert len(pt["v"]) == 8


def test_easing_export_and_out_back_overshoot() -> None:
    s = Scene(1000)
    layer = s.layer()
    for idx, name in enumerate(EASINGS):
        layer.circle(
            0,
            idx * 10,
            10,
            fill=("#FFFFFF", keys((0, 0), (500, 1, name), (1000, 0, "linear"))),
        )

    d = s.to_dict()
    _assert_contract(d)

    # Reverse order because painter's order puts last added first.
    shapes = list(reversed(d["layers"][0]["shapes"]))
    for idx, name in enumerate(EASINGS):
        fl = next(item for item in shapes[idx]["it"] if item.get("ty") == "fl")
        kfs = fl["o"]["k"]
        kf0 = kfs[0]
        if name == "hold":
            assert kf0["h"] == 1
        else:
            assert "o" in kf0 and "i" in kf0
            if name == "out_back":
                assert kf0["o"]["y"][0] > 1.0


def test_independent_x_and_y_animation() -> None:
    s = Scene(2000)
    layer = s.layer()
    g = layer.group(
        x=keys((0, -50), (1000, 50, "out_cubic"), (2000, -50, "in_cubic")),
        y=keys((0, 0), (500, -30, "out_back"), (1500, 30, "in_out_sine"), (2000, 0)),
    )
    g.circle(0, 0, 20, fill="#FFFFFF")

    d = s.to_dict()
    _assert_contract(d)
    # Split into nested groups using standard 2D `p` rather than `s: true` for ThorVG + lottie-web parity.
    outer = d["layers"][0]["shapes"][0]
    assert outer["ty"] == "gr"
    outer_tr = outer["it"][-1]
    assert outer_tr["p"]["a"] == 1
    assert "s" not in outer_tr["p"]
    # x moves from -50 to 50 and back, y stays 0 on outer group.
    assert outer_tr["p"]["k"][0]["s"] == [-50, 0]
    assert outer_tr["p"]["k"][1]["s"] == [50, 0]

    mid = outer["it"][0]
    mid_tr = mid["it"][-1]
    assert mid_tr["p"]["a"] == 1
    assert mid_tr["p"]["k"][0]["s"] == [0, 0]
    assert mid_tr["p"]["k"][0]["o"]["y"][0] == pytest.approx(1.56, abs=0.01)
    assert mid_tr["p"]["k"][1]["s"] == [0, -30]
    assert mid_tr["p"]["k"][1]["o"]["y"][0] == 0


def test_animated_rect_circle_arc_and_error_cases() -> None:
    s = Scene(2000)
    layer = s.layer()
    layer.rect(
        keys((0, -20), (1000, 20), (2000, -20)),
        keys((0, -10), (500, 10), (2000, -10)),
        keys((0, 40), (1000, 60), (2000, 40)),
        keys((0, 20), (1000, 30), (2000, 20)),
        fill=Linear(-20, -10, 20, 10, [(0, "#FFFFFF", 0.5), (1, "#FF6A45", 1.0)]),
    )
    layer.arc(0, 0, 50, start=-90, end=keys((0, 0), (1000, 90), (2000, 0)), stroke="#FFFFFF", width=2)
    d = s.to_dict()
    _assert_contract(d)
    # Check trim path kept s/e within 0..100 via offset o = -90.
    arc_gr = d["layers"][0]["shapes"][0]
    tm = next(item for item in arc_gr["it"] if item.get("ty") == "tm")
    assert tm["o"]["k"] == -90
    assert tm["s"]["k"] == 0

    # Gradient as stroke is forbidden.
    s_bad = Scene(1000)
    s_bad.layer().circle(0, 0, 10, stroke=Linear(0, 0, 10, 10, [(0, "#FFFFFF"), (1, "#FF6A45")]))
    with pytest.raises(SceneError, match="stroke"):
        s_bad.check()

    # Unknown easing raises SceneError.
    with pytest.raises(SceneError, match="easing"):
        keys((0, 0), (1000, 0, "bogus"))

    # Alpha outside 0..1 raises SceneError.
    s_alpha = Scene(1000)
    s_alpha.layer().circle(0, 0, 10, fill=("#FFFFFF", 1.5))
    with pytest.raises(SceneError, match="alpha"):
        s_alpha.check()


def test_loop_divisibility_and_sampling() -> None:
    s = Scene(6400)
    layer = s.layer()
    layer.group(y=loop(lambda p: 10 * math.sin(2 * math.pi * p), 3200, 8)).circle(0, 0, 10, fill="#FFFFFF")
    d = s.to_dict()
    _assert_contract(d)
    tr = d["layers"][0]["shapes"][0]["it"][-1]
    # 2 periods * 8 steps + final point = 17 keyframes.
    assert len(tr["p"]["k"]) == 17

    bad = Scene(5000)
    bad.layer().group(y=loop(lambda p: 10 * math.sin(2 * math.pi * p), 3200, 8)).circle(0, 0, 10, fill="#FFFFFF")
    with pytest.raises(SceneError, match="3200.*5000|divide"):
        bad.check()


def test_scene_checks_and_error_culprits() -> None:
    # Loop jump detected and culprit named.
    s = Scene(1000)
    s.layer().group(opacity=keys((0, 0), (1000, 1)))
    with pytest.raises(SceneError, match="opacity"):
        s.check()

    # jump=True opts out.
    s_jump = Scene(1000)
    s_jump.layer().group(opacity=keys((0, 0), (1000, 1), jump=True))
    s_jump.check()

    # Rotation multiple of 360 passes; non-multiple fails.
    s_rot_ok = Scene(1000)
    s_rot_ok.layer().group(rotation=keys((0, 45), (1000, 405)))
    s_rot_ok.check()

    s_rot_bad = Scene(1000)
    s_rot_bad.layer().group(rotation=keys((0, 0), (1000, 180)))
    with pytest.raises(SceneError, match="rotation"):
        s_rot_bad.check()

    # Backwards / beyond duration key times.
    s_back = Scene(1000)
    s_back.layer().group(x=keys((0, 0), (600, 10), (400, 0)))
    with pytest.raises(SceneError, match="backwards"):
        s_back.check()

    s_over = Scene(1000)
    s_over.layer().group(x=keys((0, 0), (1200, 0)))
    with pytest.raises(SceneError, match="outside"):
        s_over.check()

    # Malformed colour.
    s_col = Scene(1000)
    s_col.layer().circle(0, 0, 10, fill="orange")
    with pytest.raises(SceneError, match="colour"):
        s_col.check()

    # NaN / inf.
    s_nan = Scene(1000)
    s_nan.layer().circle(float("nan"), 0, 10, fill="#FFFFFF")
    with pytest.raises(SceneError, match="finite"):
        s_nan.check()


def test_deterministic_json_and_rounding() -> None:
    def _make() -> Scene:
        s = Scene(1000)
        g = s.layer().group(x=-0.0001, y=12.3456, scale=1.500)
        g.circle(1.0004, 2.5, 10.0, fill="#FF6A45")
        return s

    j1 = _make().to_json()
    j2 = _make().to_json()
    assert j1 == j2
    assert " " not in j1
    assert "-0.0" not in j1
    assert "12.346" in j1
    assert "1.500" not in j1
    # Verify valid JSON round-trip.
    parsed = json.loads(j1)
    _assert_contract(parsed)


def test_full_sample_scene_all_features() -> None:
    """Sample scene exercising every shape, clip, icon, arc, loop, all easings, and parts."""
    s = Scene(4000)

    # Background clipped layer with glass window, gradient panel, and track rows.
    bg = s.layer(clip=(-168, -168, 336, 336, 20))
    bg.rect(
        -168,
        -168,
        336,
        336,
        radius=20,
        fill=Linear(-168, -168, 168, 168, [(0, "#FFFFFF", 0.08), (1, "#FF6A45", 0.14)]),
    )
    win = bg.group(y=floating(4, 4000))
    app.window(win)
    glass_panel(win, -140, -90, 110, 120, radius=10)
    app.row(win, -134, -80, 160, 34, 0, current=True)
    app.row(win, -134, -40, 160, 34, 1, held=True)

    # Middle layer with path, polyline, circle, arc, radial gradient, and all easings.
    fg = s.layer()
    fg.circle(
        70,
        -40,
        54,
        fill=Radial(70, -40, 27, [(0, "#FFFFFF", 0.9), (1, ACCENT, 0.2)]),
    )
    fg.arc(
        70,
        -40,
        66,
        start=0,
        end=keys((0, 0), (1500, 360, "in_out_cubic"), (3000, 360, "hold"), (4000, 0, "out_cubic")),
        stroke=WHITE,
        width=3,
        cap="round",
    )
    fg.path("M-20 80 Q0 60 20 80 T60 80", stroke=ACCENT, width=3)
    fg.polyline([(-60, 110), (-20, 125), (20, 110)], closed=False, stroke=WHITE, width=2)

    # Icon and animated pointer/badge exercising remaining easings.
    badge_g = fg.group(
        x=keys((0, -80), (1000, -60, "in_out_sine"), (2500, -60, "in_out_quad"), (4000, -80, "in_cubic")),
        scale=keys((0, 1), (800, 1.15, "out_back"), (2000, 1.0, "linear"), (4000, 1.0)),
    )
    badge(badge_g, "yandex-music", 0, 100, 40)
    fg.icon("logo", 95, 100, 36, fill=None)

    pointer(
        fg,
        keys((0, 40), (1000, -80, "in_out_cubic"), (3000, -80), (4000, 40, "in_out_cubic")),
        keys((0, 80), (1200, -60, "out_cubic"), (2800, -60), (4000, 80, "in_cubic")),
    )
    app.hand(fg, 0, 0, keys((0, 1), (500, 0.9), (1000, 1)))
    tap_ripple(fg, -80, -60, at_ms=1000, d=60)
    app.phone(s.layer(), 120, 190)

    raw = s.to_json()
    data = json.loads(raw)
    _assert_contract(data)
    assert len(raw.encode("utf-8")) <= 512 * 1024


def test_layer_opacity_is_the_whole_layers():
    scene = Scene(1000)
    layer = scene.layer(opacity=keys((0, 0), (500, 1), (1000, 0)))
    layer.rect(0, 0, 10, 10, fill="#FFFFFF")
    built = scene.to_dict()["layers"][0]
    assert [frame["s"] for frame in built["ks"]["o"]["k"]] == [[0], [100], [0]]
    # Not a second time in its shapes.
    assert all(item["o"] == {"a": 0, "k": 100} for item in built["shapes"][0]["it"] if item["ty"] == "tr")


@pytest.mark.parametrize("scale", [2.01, (1, -2.01), keys((0, 1), (500, 2.5), (1000, 1))])
def test_scale_the_app_refuses(scale):
    s = Scene(1000)
    s.layer().group(scale=scale).circle(0, 0, 10, fill="#FFFFFF")
    with pytest.raises(SceneError, match="scale"):
        s.to_json()
