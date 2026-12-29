"""Tests for highlights/build.py."""

import json
from pathlib import Path

from build import HIGHLIGHTS_DIR, build_intro, build_releases, main, read_supported_languages

REPO_ROOT = Path(__file__).resolve().parents[2]
LANGUAGES_CPP = REPO_ROOT / "core" / "src" / "I18n" / "Languages.cpp"


def _make_texts(langs: list[str], *, title_prefix: str = "Title", text_prefix: str = "Text") -> dict[str, dict[str, str]]:
    return {
        lang: {"title": f"{title_prefix} ({lang})", "text": f"{text_prefix} ({lang})"}
        for lang in langs
    }


def _write_scene_py(path: Path, body: str) -> None:
    path.write_text(body, encoding="utf-8")


def test_build_fake_releases_devices_ordering_and_preview(tmp_path: Path) -> None:
    langs = read_supported_languages(LANGUAGES_CPP)
    assert "en" in langs and "ru" in langs

    hl = tmp_path / "highlights"
    out = tmp_path / "out"

    # Release 0.9.0 with 2 slides: shared scene() and computer()+phone().
    r09 = hl / "0.9.0"
    r09.mkdir(parents=True)
    (r09 / "texts.json").write_text(
        json.dumps(
            {
                "order": ["second-slide", "first-slide"],
                "slides": {
                    "first-slide": {
                        **{l: {"title": "Первый", "text": "Описание", "textPhone": "На телефоне"} for l in langs},
                    },
                    "second-slide": _make_texts(langs, title_prefix="Second"),
                },
            },
            ensure_ascii=False,
        ),
        encoding="utf-8",
    )
    _write_scene_py(
        r09 / "first_slide.py",
        """
from lib.lottie import Scene
SEED = "CloudMus · First"
def computer():
    s = Scene(1000)
    s.layer().circle(0, 0, 20, fill="#FFFFFF")
    return s
def phone():
    s = Scene(1000)
    s.layer().rect(-10, -10, 20, 20, fill="#FF6A45")
    return s
""",
    )
    _write_scene_py(
        r09 / "second_slide.py",
        """
from lib.lottie import Scene
SEED = "CloudMus · Second"
def scene():
    s = Scene(1000)
    s.layer().circle(0, 0, 30, fill="#FFFFFF")
    return s
""",
    )

    # Release 0.10.0 with computer-only and phone-only slides (0.10.0 must sort before 0.9.0).
    r010 = hl / "0.10.0"
    r010.mkdir(parents=True)
    (r010 / "texts.json").write_text(
        json.dumps(
            {
                "order": ["only-pc", "only-phone"],
                "slides": {
                    "only-pc": _make_texts(langs, title_prefix="PC"),
                    "only-phone": _make_texts(langs, title_prefix="Phone"),
                },
            },
            ensure_ascii=False,
        ),
        encoding="utf-8",
    )
    _write_scene_py(
        r010 / "only_pc.py",
        """
from lib.lottie import Scene
SEED = "CloudMus · PC"
def computer():
    s = Scene(1000)
    s.layer().circle(0, 0, 20, fill="#FFFFFF")
    return s
""",
    )
    _write_scene_py(
        r010 / "only_phone.py",
        """
from lib.lottie import Scene
SEED = "CloudMus · Phone"
def phone():
    s = Scene(1000)
    s.layer().circle(0, 0, 20, fill="#FF6A45")
    return s
""",
    )

    rc = main(["--out", str(out), "--preview"], highlights_dir=hl, languages_cpp=LANGUAGES_CPP)
    assert rc == 0

    index_text = (out / "index.json").read_text(encoding="utf-8")
    # Real UTF-8 characters, not \uXXXX escapes.
    assert "Первый" in index_text
    assert "\\u041f" not in index_text

    idx = json.loads(index_text)
    assert [r["version"] for r in idx["releases"]] == ["0.10.0", "0.9.0"]

    s_pc, s_ph = idx["releases"][0]["slides"]
    assert s_pc["devices"] == ["computer"]
    assert list(s_pc["art"].keys()) == ["computer"]
    assert s_ph["devices"] == ["phone"]
    assert list(s_ph["art"].keys()) == ["phone"]

    # 0.9.0 slides keep `order` ("second-slide" first, then "first-slide").
    s_second, s_first = idx["releases"][1]["slides"]
    assert s_second["id"] == "second-slide"
    assert isinstance(s_second["art"], str)
    assert "devices" not in s_second
    assert s_first["id"] == "first-slide"
    assert set(s_first["art"].keys()) == {"computer", "phone"}
    assert "devices" not in s_first
    assert s_first["texts"]["ru"]["textPhone"] == "На телефоне"

    # Referenced files exist on disk.
    assert (out / s_second["art"]).is_file()
    assert (out / s_first["art"]["computer"]).is_file()
    assert (out / s_first["art"]["phone"]).is_file()

    # preview.html checks.
    preview_html = (out / "preview.html").read_text(encoding="utf-8")
    assert "lottie-web@5.12.2" in preview_html
    assert "sha384-" in preview_html
    assert "Первый" in preview_html


def test_build_collects_all_errors_and_writes_nothing(tmp_path: Path, capsys) -> None:
    langs = read_supported_languages(LANGUAGES_CPP)
    hl = tmp_path / "highlights"
    out = tmp_path / "out"
    r = hl / "0.1.0"
    r.mkdir(parents=True)

    bad_texts = _make_texts(langs)
    missing_lang = langs[-1]
    del bad_texts[missing_lang]  # missing app language
    bad_texts["zz"] = {"title": "Unknown", "text": "Lang"}  # unknown language
    bad_texts[langs[0]]["title"] = ""  # empty title
    bad_texts[langs[1]]["title"] = "x" * 61  # > 60 chars
    bad_texts[langs[1]]["text"] = "y" * 241  # > 240 chars
    bad_texts[langs[2]]["text"] = "<b>markup</b>"  # < and >

    (r / "texts.json").write_text(
        json.dumps(
            {
                "order": ["bad-slide", "missing-module"],
                "slides": {
                    "bad-slide": bad_texts,
                    "missing-module": _make_texts(langs),
                },
            },
            ensure_ascii=False,
        ),
        encoding="utf-8",
    )

    _write_scene_py(
        r / "bad_slide.py",
        """
from lib.lottie import Scene, keys
SEED = "CloudMus · Bad"
def scene():
    s = Scene(1000)
    s.layer().group(opacity=keys((0, 0), (1000, 1)))  # SceneError
    return s
""",
    )
    _write_scene_py(
        r / "orphan_slide.py",
        """
from lib.lottie import Scene
SEED = "CloudMus · Orphan"
def scene():
    return Scene(1000)
""",
    )
    # Also test > 512 KB slide.
    (r / "texts.json").write_text(
        json.dumps(
            {
                "order": ["bad-slide", "missing-module", "huge-slide"],
                "slides": {
                    "bad-slide": bad_texts,
                    "missing-module": _make_texts(langs),
                    "huge-slide": _make_texts(langs),
                },
            },
            ensure_ascii=False,
        ),
        encoding="utf-8",
    )
    _write_scene_py(
        r / "huge_slide.py",
        """
from lib.lottie import Scene
SEED = "CloudMus · Huge"
def scene():
    s = Scene(1000)
    g = s.layer()
    for i in range(4000):
        g.circle(i * 0.01, 0, 5, fill="#FFFFFF")
    return s
""",
    )

    rc = main(["--out", str(out)], highlights_dir=hl, languages_cpp=LANGUAGES_CPP)
    assert rc == 1
    assert not out.exists()

    stderr = capsys.readouterr().err
    assert f"missing language {langs[-1]!r}" in stderr
    assert "unknown language 'zz'" in stderr
    assert "cannot be empty" in stderr
    assert "exceeds 60" in stderr
    assert "exceeds 240" in stderr
    assert "markup" in stderr
    assert "missing missing_module.py" in stderr
    assert "orphan_slide.py" in stderr
    assert "SceneError" in stderr
    assert "512 KB" in stderr


def test_stale_file_cleanup_and_only_flag(tmp_path: Path) -> None:
    langs = read_supported_languages(LANGUAGES_CPP)
    hl = tmp_path / "highlights"
    out = tmp_path / "out"

    for ver, title in [("0.9.0", "Old"), ("0.10.0", "New")]:
        d = hl / ver
        d.mkdir(parents=True)
        (d / "texts.json").write_text(
            json.dumps({"order": ["item"], "slides": {"item": _make_texts(langs, title_prefix=title)}}),
            encoding="utf-8",
        )
        _write_scene_py(
            d / "item.py",
            f"""
from lib.lottie import Scene
SEED = "CloudMus · {ver}"
def scene():
    s = Scene(1000)
    s.layer().circle(0, 0, 10, fill="#FFFFFF")
    return s
""",
        )

    assert build_releases(hl, out, languages_cpp=LANGUAGES_CPP) == []

    # Plant stale generated file and unrelated files.
    stale_09 = out / "0.9.0" / "item-deadbeef.json"
    stale_09.write_text("{}", encoding="utf-8")
    unrelated_09 = out / "0.9.0" / "notes.txt"
    unrelated_09.write_text("keep me", encoding="utf-8")
    unrelated_top = out / "robots.txt"
    unrelated_top.write_text("keep me too", encoding="utf-8")

    # Modify 0.9.0 slide and rebuild ONLY 0.9.0.
    _write_scene_py(
        hl / "0.9.0" / "item.py",
        """
from lib.lottie import Scene
SEED = "CloudMus · 0.9.0 updated"
def scene():
    s = Scene(1000)
    s.layer().circle(0, 0, 42, fill="#FF6A45")
    return s
""",
    )
    old_010_art = json.loads((out / "index.json").read_text())["releases"][0]["slides"][0]["art"]

    assert build_releases(hl, out, only="0.9.0", languages_cpp=LANGUAGES_CPP) == []

    assert not stale_09.exists()
    assert unrelated_09.read_text() == "keep me"
    assert unrelated_top.read_text() == "keep me too"
    assert (out / old_010_art).is_file()

    idx = json.loads((out / "index.json").read_text())
    assert [r["version"] for r in idx["releases"]] == ["0.10.0", "0.9.0"]
    assert idx["releases"][1]["slides"][0]["seed"] == "CloudMus · 0.9.0 updated"


def test_intro_out_build(tmp_path: Path) -> None:
    hl = tmp_path / "highlights"
    intro_src = hl / "intro"
    intro_src.mkdir(parents=True)
    intro_out = tmp_path / "intro-out"

    _write_scene_py(
        intro_src / "logo.py",
        """
from lib.lottie import Scene
def scene():
    s = Scene(1000)
    s.layer().circle(0, 0, 50, fill="#FF6A45")
    return s
""",
    )
    _write_scene_py(
        intro_src / "start_page.py",
        """
from lib.lottie import Scene
def computer():
    return Scene(1000)
def phone():
    return Scene(1000)
""",
    )

    assert build_intro(hl, intro_out) == []
    assert (intro_out / "logo.json").is_file()
    assert (intro_out / "start-page-computer.json").is_file()
    assert (intro_out / "start-page-phone.json").is_file()
    assert not (intro_out / "index.json").exists()


def test_the_slides_of_this_checkout_build(tmp_path: Path) -> None:
    assert build_releases(HIGHLIGHTS_DIR, tmp_path / "out") == []
    assert build_intro(HIGHLIGHTS_DIR, tmp_path / "intro") == []


def test_committed_intro_matches_build(tmp_path: Path) -> None:
    built_dir = tmp_path / "intro"
    assert build_intro(HIGHLIGHTS_DIR, built_dir) == []

    committed_dir = REPO_ROOT / "core" / "resources" / "intro"
    regen_cmd = "python highlights/build.py --intro-out core/resources/intro"
    assert committed_dir.is_dir(), f"Missing {committed_dir}; run: {regen_cmd}"

    built_files = sorted(p.name for p in built_dir.iterdir() if p.is_file())
    committed_files = sorted(p.name for p in committed_dir.iterdir() if p.is_file())
    assert committed_files == built_files, (
        f"core/resources/intro file list mismatch (expected {built_files}, got {committed_files}); "
        f"run: {regen_cmd}"
    )
    for name in built_files:
        assert (committed_dir / name).read_bytes() == (built_dir / name).read_bytes(), (
            f"core/resources/intro/{name} is out of date; run: {regen_cmd}"
        )
