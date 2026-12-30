"""Tests for highlights/lib/svgpath.py."""

import math
from pathlib import Path

import pytest

from lib.lottie import Scene
from lib.svgpath import SvgError, load_svg, parse_svg_path

REPO_ROOT = Path(__file__).resolve().parents[2]


def _eval_cubic(p0: list[float], o0: list[float], i1: list[float], p1: list[float], t: float) -> tuple[float, float]:
    c1x, c1y = p0[0] + o0[0], p0[1] + o0[1]
    c2x, c2y = p1[0] + i1[0], p1[1] + i1[1]
    mt = 1.0 - t
    x = mt**3 * p0[0] + 3 * mt**2 * t * c1x + 3 * mt * t**2 * c2x + t**3 * p1[0]
    y = mt**3 * p0[1] + 3 * mt**2 * t * c1y + 3 * mt * t**2 * c2y + t**3 * p1[1]
    return x, y


def test_path_grammar_commands_and_compact_numbers() -> None:
    # Run-together numbers, implicit L after M, H/V/C/S/Q/T/Z.
    subs = parse_svg_path("M1.1.9 2.2-1.1h3v-2C6 0 8 0 9 2s3 2 4 0Q14 4 16 2t4 0Z m1 2 l3 4")
    assert len(subs) == 2
    assert subs[0]["c"] is True
    assert subs[0]["v"][0] == pytest.approx([1.1, 0.9])
    assert subs[0]["v"][1] == pytest.approx([2.2, -1.1])
    assert subs[1]["c"] is False
    # After Z, current point returned to (1.1, 0.9), so m1 2 -> (2.1, 2.9).
    assert subs[1]["v"][0] == pytest.approx([2.1, 2.9])
    assert subs[1]["v"][1] == pytest.approx([5.1, 6.9])


def test_arc_run_together_flags_and_circle_accuracy() -> None:
    # "a10 10 0 1 0 0 20" -> circle of radius 10 centered at (0, 10) from (0, 0) to (0, 20).
    subs = parse_svg_path("M0 0a10 10 0 1 0 0 20")
    assert len(subs) == 1
    sp = subs[0]
    assert sp["v"][0] == pytest.approx([0.0, 0.0])
    assert sp["v"][-1] == pytest.approx([0.0, 20.0])

    # Every point on every cubic segment must lie on circle center=(0, 10), r=10.
    for k in range(len(sp["v"]) - 1):
        for step in range(11):
            x, y = _eval_cubic(sp["v"][k], sp["o"][k], sp["i"][k + 1], sp["v"][k + 1], step / 10.0)
            dist = math.hypot(x - 0.0, y - 10.0)
            assert dist == pytest.approx(10.0, abs=0.01)

    # Run-together flags with no spaces before fractional coordinate: "a1 1 0 01.5.5".
    subs2 = parse_svg_path("M0 0a1 1 0 01.5.5")
    assert subs2[0]["v"][-1] == pytest.approx([0.5, 0.5])


def test_quadratic_and_smooth_curves_exact() -> None:
    # Quadratic bezier M0 0 Q10 20 20 0 T40 0 -> midpoint at x=10, y=10 and x=30, y=-10.
    subs = parse_svg_path("M0 0Q10 20 20 0T40 0")
    sp = subs[0]
    assert len(sp["v"]) == 3
    mid1 = _eval_cubic(sp["v"][0], sp["o"][0], sp["i"][1], sp["v"][1], 0.5)
    mid2 = _eval_cubic(sp["v"][1], sp["o"][1], sp["i"][2], sp["v"][2], 0.5)
    assert mid1 == pytest.approx((10.0, 10.0), abs=1e-6)
    assert mid2 == pytest.approx((30.0, -10.0), abs=1e-6)


def test_load_svg_transforms_gradients_and_skipped_sections(tmp_path: Path) -> None:
    svg_file = tmp_path / "sample.svg"
    svg_file.write_text(
        """<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 100 100">
          <metadata><info>ignored</info></metadata>
          <defs>
            <linearGradient id="lg" x1="0%" y1="0%" x2="100%" y2="0%">
              <stop offset="0" stop-color="#ffffff" stop-opacity="0.5"/>
              <stop offset="1" stop-color="#ff6a45"/>
            </linearGradient>
            <clipPath id="unused"><rect x="0" y="0" width="10" height="10"/></clipPath>
          </defs>
          <g transform="translate(10, 20) scale(2)">
            <rect x="0" y="0" width="10" height="10" rx="2" fill="url(#lg)"/>
          </g>
        </svg>""",
        encoding="utf-8",
    )
    doc = load_svg(svg_file)
    assert len(doc.shapes) == 1
    rect_shape = doc.shapes[0]
    assert rect_shape.fill.start == pytest.approx((10.0, 20.0))
    assert rect_shape.fill.end == pytest.approx((30.0, 20.0))


def test_all_repo_icons_load_and_heart_off_refused() -> None:
    symbol_files = sorted((REPO_ROOT / "core" / "resources" / "icons" / "symbols").glob("*.svg"))
    backend_files = sorted(
        list((REPO_ROOT / "backends").glob("*/icon.svg")) + list((REPO_ROOT / "backends").glob("*/logo.svg"))
    )
    extra_files = [
        REPO_ROOT / "core" / "resources" / "icons" / "logo.svg",
        REPO_ROOT / "core" / "resources" / "icons" / "cloud.svg",
    ]
    all_files = symbol_files + backend_files + extra_files
    assert len(all_files) > 0

    clip_refused = {"heart_off.svg", "heart_off_outline.svg"}
    for svg_file in all_files:
        if svg_file.name in clip_refused:
            with pytest.raises(SvgError, match="clip-path"):
                load_svg(svg_file)
        else:
            doc = load_svg(svg_file)
            assert doc.view_box[2] > 0 and doc.view_box[3] > 0
            assert len(doc.shapes) >= 1


def test_unsupported_svg_elements_and_attributes_raise(tmp_path: Path) -> None:
    bad_el = tmp_path / "text.svg"
    bad_el.write_text('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><text>hi</text></svg>')
    with pytest.raises(SvgError, match="text"):
        load_svg(bad_el)

    bad_attr = tmp_path / "filter.svg"
    bad_attr.write_text('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><path d="M0 0h10v10z" filter="url(#f)"/></svg>')
    with pytest.raises(SvgError, match="filter"):
        load_svg(bad_attr)


def test_icon_aliases_and_fill_behavior() -> None:
    s = Scene(1000)
    layer = s.layer()
    for name in ("logo", "cloud", "yandex-music", "youtube-music", "local-folder", "play_arrow"):
        layer.icon(name, 0, 0, 24, fill=None)
    layer.icon("yandex-music", 40, 0, 24, fill="#FF6A45")
    d = s.to_dict()
    assert len(d["layers"][0]["shapes"]) == 7

    # Logo keeps its radial gradient when fill=None.
    logo_group = d["layers"][0]["shapes"][6]
    circle_shape = logo_group["it"][1]  # reversed: path on top, circle below -> index 1
    assert any(item.get("ty") == "gf" and item.get("t") == 2 for item in circle_shape["it"])

    # Tinted backend icon receives solid fill #FF6A45.
    tinted_group = d["layers"][0]["shapes"][0]
    fl = next(item for item in tinted_group["it"][0]["it"] if item.get("ty") == "fl")
    assert fl["c"]["k"][0] == pytest.approx(1.0, abs=0.01)
    assert fl["c"]["k"][1] == pytest.approx(0x6A / 255.0, abs=0.01)
    assert fl["c"]["k"][2] == pytest.approx(0x45 / 255.0, abs=0.01)
