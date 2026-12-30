#!/usr/bin/env python3
"""Build CloudMus highlight slides and intro Lottie assets."""

from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import os
import re
import shutil
import sys
import tempfile
from pathlib import Path
from types import ModuleType
from typing import Any

HIGHLIGHTS_DIR = Path(__file__).resolve().parent
REPO_ROOT = HIGHLIGHTS_DIR.parent
DEFAULT_LANGUAGES_CPP = REPO_ROOT / "core" / "src" / "I18n" / "Languages.cpp"
DEFAULT_PREVIEW_TEMPLATE = HIGHLIGHTS_DIR / "preview.html"

if str(HIGHLIGHTS_DIR) not in sys.path:
    sys.path.insert(0, str(HIGHLIGHTS_DIR))

from lib.lottie import Scene, SceneError  # noqa: E402

MAX_LOTTIE_BYTES = 512 * 1024
MAX_TITLE_LEN = 60
MAX_TEXT_LEN = 240

_VERSION_RE = re.compile(r"^(\d+)\.(\d+)\.(\d+)$")
_LANG_RE = re.compile(r'\{\s*QStringLiteral\("([a-zA-Z0-9_-]+)"\)\s*,\s*QStringLiteral\("([^"]+)"\)\s*\}')
_GENERATED_SLIDE_RE = re.compile(r"^.+-(?:(?:computer|phone)-)?[0-9a-f]{8}\.json$")


def _version_key(version: str) -> tuple[int, int, int]:
    m = _VERSION_RE.match(version)
    if not m:
        raise ValueError(f"Invalid version {version!r}")
    return (int(m.group(1)), int(m.group(2)), int(m.group(3)))


def read_supported_languages(languages_cpp: Path = DEFAULT_LANGUAGES_CPP) -> list[str]:
    """Read supported i18n language codes from ``core/src/I18n/Languages.cpp``."""
    text = Path(languages_cpp).read_text(encoding="utf-8")
    codes = _LANG_RE.findall(text)
    if not codes:
        raise ValueError(f"No language codes found in {languages_cpp}")
    return [code for code, _ in codes]


def _load_scene_module(py_path: Path, highlights_dir: Path) -> ModuleType:
    h_str = str(highlights_dir.resolve())
    if h_str not in sys.path:
        sys.path.insert(0, h_str)
    # Also ensure the toolkit's own parent is available if highlights_dir is a temp folder.
    toolkit_str = str(HIGHLIGHTS_DIR)
    if toolkit_str not in sys.path:
        sys.path.insert(1, toolkit_str)

    mod_name = f"_cloudmus_slide_{py_path.parent.name}_{py_path.stem}_{hashlib.md5(str(py_path).encode()).hexdigest()[:8]}"
    spec = importlib.util.spec_from_file_location(mod_name, py_path)
    if spec is None or spec.loader is None:
        raise ImportError(f"Cannot load module {py_path}")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def _export_scene_bytes(fn: Any, label: str, errors: list[str]) -> bytes | None:
    try:
        scene = fn()
        if not isinstance(scene, Scene):
            errors.append(f"{label}: expected Scene instance, got {type(scene).__name__}")
            return None
        raw = scene.to_json().encode("utf-8")
    except SceneError as exc:
        errors.append(f"{label}: SceneError: {exc}")
        return None
    except Exception as exc:  # noqa: BLE001
        errors.append(f"{label}: {type(exc).__name__}: {exc}")
        return None

    if len(raw) > MAX_LOTTIE_BYTES:
        errors.append(f"{label}: output is {len(raw)} bytes, exceeds {MAX_LOTTIE_BYTES} bytes (512 KB)")
        return None
    return raw


def _validate_text_field(
    value: Any,
    label: str,
    max_len: int,
    errors: list[str],
) -> str | None:
    if not isinstance(value, str):
        errors.append(f"{label}: must be a string")
        return None
    if not value.strip():
        errors.append(f"{label}: cannot be empty")
        return None
    if len(value) > max_len:
        errors.append(f"{label}: length {len(value)} exceeds {max_len} characters")
    if "<" in value or ">" in value:
        errors.append(f"{label}: markup characters '<' or '>' are forbidden")
    return value


def _validate_slide_texts(
    slide_id: str,
    version: str,
    slide_texts: Any,
    supported_langs: list[str],
    errors: list[str],
) -> dict[str, dict[str, str]] | None:
    prefix = f"{version}/{slide_id} texts"
    if not isinstance(slide_texts, dict):
        errors.append(f"{prefix}: expected language object")
        return None

    supported_set = set(supported_langs)
    present_set = set(slide_texts.keys())

    for missing in sorted(supported_set - present_set):
        errors.append(f"{prefix}: missing language {missing!r}")
    for unknown in sorted(present_set - supported_set):
        errors.append(f"{prefix}: unknown language {unknown!r}")

    out: dict[str, dict[str, str]] = {}
    for lang in supported_langs:
        if lang not in slide_texts:
            continue
        entry = slide_texts[lang]
        if not isinstance(entry, dict):
            errors.append(f"{prefix}.{lang}: expected object with title/text")
            continue
        title = _validate_text_field(entry.get("title"), f"{prefix}.{lang}.title", MAX_TITLE_LEN, errors)
        text = _validate_text_field(entry.get("text"), f"{prefix}.{lang}.text", MAX_TEXT_LEN, errors)
        lang_out: dict[str, str] = {}
        if title is not None:
            lang_out["title"] = title
        if text is not None:
            lang_out["text"] = text
        if "textPhone" in entry and entry["textPhone"] is not None:
            tp = _validate_text_field(entry["textPhone"], f"{prefix}.{lang}.textPhone", MAX_TEXT_LEN, errors)
            if tp is not None:
                lang_out["textPhone"] = tp
        out[lang] = lang_out
    return out


def _collect_release(
    version: str,
    version_dir: Path,
    highlights_dir: Path,
    supported_langs: list[str],
    errors: list[str],
) -> tuple[dict[str, Any] | None, dict[str, bytes]]:
    files_to_write: dict[str, bytes] = {}
    texts_path = version_dir / "texts.json"
    if not texts_path.is_file():
        errors.append(f"{version}: missing texts.json")
        return None, files_to_write

    try:
        texts_doc = json.loads(texts_path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        errors.append(f"{version}/texts.json: {exc}")
        return None, files_to_write

    if not isinstance(texts_doc, dict) or not isinstance(texts_doc.get("order"), list) or not isinstance(texts_doc.get("slides"), dict):
        errors.append(f"{version}/texts.json: must contain 'order' list and 'slides' object")
        return None, files_to_write

    order: list[Any] = texts_doc["order"]
    slides_texts: dict[str, Any] = texts_doc["slides"]

    seen_ids: set[str] = set()
    valid_order: list[str] = []
    for item in order:
        if not isinstance(item, str) or not item:
            errors.append(f"{version}/texts.json: invalid slide id {item!r} in order")
            continue
        if item in seen_ids:
            errors.append(f"{version}/texts.json: duplicate slide id {item!r} in order")
            continue
        seen_ids.add(item)
        valid_order.append(item)

    # Check module files vs `order` and `texts.json["slides"]`.
    module_files = {
        p.stem.replace("_", "-"): p
        for p in sorted(version_dir.glob("*.py"))
        if p.name != "__init__.py"
    }
    for sid in valid_order:
        if sid not in module_files:
            expected_name = sid.replace("-", "_") + ".py"
            errors.append(f"{version}/{sid}: listed in order but missing {expected_name}")
        if sid not in slides_texts:
            errors.append(f"{version}/{sid}: listed in order but missing from texts.json['slides']")

    for sid in sorted(module_files.keys()):
        if sid not in seen_ids:
            errors.append(f"{version}/{module_files[sid].name}: module exists but slide id {sid!r} is not in order")

    for sid in sorted(slides_texts.keys()):
        if sid not in seen_ids:
            errors.append(f"{version}/texts.json: slide {sid!r} in 'slides' is not in 'order'")

    slides_out: list[dict[str, Any]] = []
    for sid in valid_order:
        texts_clean = None
        if sid in slides_texts:
            texts_clean = _validate_slide_texts(sid, version, slides_texts[sid], supported_langs, errors)

        if sid not in module_files:
            continue

        py_path = module_files[sid]
        try:
            mod = _load_scene_module(py_path, highlights_dir)
        except Exception as exc:  # noqa: BLE001
            errors.append(f"{version}/{py_path.name}: failed to import: {type(exc).__name__}: {exc}")
            continue

        seed = getattr(mod, "SEED", None)
        if not isinstance(seed, str) or not seed.strip():
            errors.append(f"{version}/{py_path.name}: missing or empty SEED")

        has_scene = callable(getattr(mod, "scene", None))
        has_computer = callable(getattr(mod, "computer", None))
        has_phone = callable(getattr(mod, "phone", None))

        if has_scene and (has_computer or has_phone):
            errors.append(f"{version}/{py_path.name}: define either scene() or computer()/phone(), not both")
            continue
        if not has_scene and not has_computer and not has_phone:
            errors.append(f"{version}/{py_path.name}: must define scene() or computer()/phone()")
            continue

        art: str | dict[str, str]
        devices: list[str] | None = None

        if has_scene:
            raw = _export_scene_bytes(mod.scene, f"{version}/{sid}", errors)
            if raw is None:
                continue
            h8 = hashlib.sha256(raw).hexdigest()[:8]
            rel_path = f"{version}/{sid}-{h8}.json"
            files_to_write[rel_path] = raw
            art = rel_path
        else:
            art_dict: dict[str, str] = {}
            built_devices: list[str] = []
            if has_computer:
                raw_c = _export_scene_bytes(mod.computer, f"{version}/{sid} (computer)", errors)
                if raw_c is not None:
                    h8 = hashlib.sha256(raw_c).hexdigest()[:8]
                    rel_c = f"{version}/{sid}-computer-{h8}.json"
                    files_to_write[rel_c] = raw_c
                    art_dict["computer"] = rel_c
                    built_devices.append("computer")
            if has_phone:
                raw_p = _export_scene_bytes(mod.phone, f"{version}/{sid} (phone)", errors)
                if raw_p is not None:
                    h8 = hashlib.sha256(raw_p).hexdigest()[:8]
                    rel_p = f"{version}/{sid}-phone-{h8}.json"
                    files_to_write[rel_p] = raw_p
                    art_dict["phone"] = rel_p
                    built_devices.append("phone")
            art = art_dict
            if len(built_devices) == 1:
                devices = built_devices

        slide_entry: dict[str, Any] = {
            "id": sid,
            "seed": seed if isinstance(seed, str) else "",
            "art": art,
        }
        if devices is not None:
            slide_entry["devices"] = devices
        slide_entry["texts"] = texts_clean if texts_clean is not None else {}
        slides_out.append(slide_entry)

    return {"version": version, "slides": slides_out}, files_to_write


def _referenced_art_paths(index_data: dict[str, Any]) -> set[str]:
    refs: set[str] = set()
    for rel in index_data.get("releases", []):
        for slide in rel.get("slides", []):
            art = slide.get("art")
            if isinstance(art, str):
                refs.add(art)
            elif isinstance(art, dict):
                for path in art.values():
                    if isinstance(path, str):
                        refs.add(path)
    return refs


def _render_preview_html(
    index_data: dict[str, Any],
    out_dir: Path,
    staged_files: dict[str, bytes],
    supported_langs: list[str],
    preview_template: Path,
) -> str:
    animations: dict[str, Any] = {}
    for rel_path in sorted(_referenced_art_paths(index_data)):
        if rel_path in staged_files:
            animations[rel_path] = json.loads(staged_files[rel_path].decode("utf-8"))
        else:
            existing = out_dir / rel_path
            if existing.is_file():
                animations[rel_path] = json.loads(existing.read_text(encoding="utf-8"))

    payload = {
        "languages": supported_langs,
        "releases": index_data.get("releases", []),
        "animations": animations,
    }
    encoded = json.dumps(payload, ensure_ascii=False, separators=(",", ":")).replace("</", "<\\/")
    template = preview_template.read_text(encoding="utf-8")
    return template.replace("__PREVIEW_DATA__", encoded)


def _prepare_releases(
    highlights_dir: Path,
    out_dir: Path,
    *,
    only: str | None = None,
    preview: bool = False,
    languages_cpp: Path = DEFAULT_LANGUAGES_CPP,
    preview_template: Path = DEFAULT_PREVIEW_TEMPLATE,
) -> tuple[list[str], dict[str, Any] | None, dict[str, bytes], bytes | None]:
    highlights_dir = Path(highlights_dir)
    out_dir = Path(out_dir)
    errors: list[str] = []

    try:
        supported_langs = read_supported_languages(languages_cpp)
    except Exception as exc:  # noqa: BLE001
        return [f"Failed to read languages from {languages_cpp}: {exc}"], None, {}, None

    if only is not None:
        if not _VERSION_RE.match(only):
            return [f"Invalid version format for --only: {only!r}"], None, {}, None
        target_dir = highlights_dir / only
        if not target_dir.is_dir():
            return [f"Release directory not found for --only {only}: {target_dir}"], None, {}, None
        versions = [only]
    else:
        versions = sorted(
            [p.name for p in highlights_dir.iterdir() if p.is_dir() and _VERSION_RE.match(p.name)],
            key=_version_key,
            reverse=True,
        )

    built_releases: dict[str, dict[str, Any]] = {}
    staged_files: dict[str, bytes] = {}

    for ver in versions:
        rel_obj, rel_files = _collect_release(ver, highlights_dir / ver, highlights_dir, supported_langs, errors)
        if rel_obj is not None:
            built_releases[ver] = rel_obj
        staged_files.update(rel_files)

    if errors:
        return errors, None, {}, None

    merged_releases: dict[str, dict[str, Any]] = {}
    index_path = out_dir / "index.json"
    if only is not None and index_path.is_file():
        try:
            existing_index = json.loads(index_path.read_text(encoding="utf-8"))
            for rel in existing_index.get("releases", []):
                ver = rel.get("version")
                if isinstance(ver, str) and _VERSION_RE.match(ver) and ver != only:
                    merged_releases[ver] = rel
        except (OSError, json.JSONDecodeError) as exc:
            return [f"Failed to read existing {index_path}: {exc}"], None, {}, None

    merged_releases.update(built_releases)
    ordered_versions = sorted(merged_releases.keys(), key=_version_key, reverse=True)
    index_data = {"releases": [merged_releases[v] for v in ordered_versions]}

    preview_bytes: bytes | None = None
    if preview:
        preview_bytes = _render_preview_html(index_data, out_dir, staged_files, supported_langs, preview_template).encode("utf-8")

    return [], index_data, staged_files, preview_bytes


def _commit_releases(
    out_dir: Path,
    index_data: dict[str, Any],
    staged_files: dict[str, bytes],
    preview_bytes: bytes | None,
) -> None:
    out_dir = Path(out_dir)
    index_path = out_dir / "index.json"
    index_bytes = (json.dumps(index_data, ensure_ascii=False, indent=2) + "\n").encode("utf-8")

    # Stage all output in a temporary directory first, then install files and write index.json last.
    with tempfile.TemporaryDirectory(prefix="cloudmus-highlights-") as tmp_str:
        tmp_dir = Path(tmp_str)
        for rel_path, content in staged_files.items():
            dest = tmp_dir / rel_path
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(content)
        if preview_bytes is not None:
            (tmp_dir / "preview.html").write_bytes(preview_bytes)
        (tmp_dir / "index.json").write_bytes(index_bytes)

        out_dir.mkdir(parents=True, exist_ok=True)
        for rel_path in staged_files:
            src = tmp_dir / rel_path
            dst = out_dir / rel_path
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(src, dst)

        if preview_bytes is not None:
            tmp_preview = out_dir / ".preview.html.tmp"
            shutil.copyfile(tmp_dir / "preview.html", tmp_preview)
            os.replace(tmp_preview, out_dir / "preview.html")

        referenced = _referenced_art_paths(index_data)
        for entry in out_dir.iterdir():
            if entry.is_dir() and _VERSION_RE.match(entry.name):
                for file_entry in entry.iterdir():
                    if file_entry.is_file() and _GENERATED_SLIDE_RE.match(file_entry.name):
                        rel_str = f"{entry.name}/{file_entry.name}"
                        if rel_str not in referenced:
                            file_entry.unlink()

        tmp_index = out_dir / ".index.json.tmp"
        shutil.copyfile(tmp_dir / "index.json", tmp_index)
        os.replace(tmp_index, index_path)


def build_releases(
    highlights_dir: Path,
    out_dir: Path,
    *,
    only: str | None = None,
    preview: bool = False,
    languages_cpp: Path = DEFAULT_LANGUAGES_CPP,
    preview_template: Path = DEFAULT_PREVIEW_TEMPLATE,
) -> list[str]:
    """Validate and build release highlight slides into ``out_dir``.

    Returns a list of error strings. If non-empty, nothing in ``out_dir`` is modified.
    """
    errors, index_data, staged_files, preview_bytes = _prepare_releases(
        highlights_dir,
        out_dir,
        only=only,
        preview=preview,
        languages_cpp=languages_cpp,
        preview_template=preview_template,
    )
    if errors:
        return errors
    assert index_data is not None
    _commit_releases(out_dir, index_data, staged_files, preview_bytes)
    return []


def _prepare_intro(highlights_dir: Path) -> tuple[list[str], dict[str, bytes]]:
    highlights_dir = Path(highlights_dir)
    intro_dir = highlights_dir / "intro"
    errors: list[str] = []

    if not intro_dir.is_dir():
        return [], {}

    staged: dict[str, bytes] = {}
    for py_path in sorted(intro_dir.glob("*.py")):
        if py_path.name == "__init__.py":
            continue
        slide_id = py_path.stem.replace("_", "-")
        try:
            mod = _load_scene_module(py_path, highlights_dir)
        except Exception as exc:  # noqa: BLE001
            errors.append(f"intro/{py_path.name}: failed to import: {type(exc).__name__}: {exc}")
            continue

        has_scene = callable(getattr(mod, "scene", None))
        has_computer = callable(getattr(mod, "computer", None))
        has_phone = callable(getattr(mod, "phone", None))
        if has_scene and (has_computer or has_phone):
            errors.append(f"intro/{py_path.name}: define either scene() or computer()/phone(), not both")
            continue
        if not has_scene and not has_computer and not has_phone:
            errors.append(f"intro/{py_path.name}: must define scene() or computer()/phone()")
            continue

        if has_scene:
            raw = _export_scene_bytes(mod.scene, f"intro/{slide_id}", errors)
            if raw is not None:
                staged[f"{slide_id}.json"] = raw
        else:
            if has_computer:
                raw_c = _export_scene_bytes(mod.computer, f"intro/{slide_id} (computer)", errors)
                if raw_c is not None:
                    staged[f"{slide_id}-computer.json"] = raw_c
            if has_phone:
                raw_p = _export_scene_bytes(mod.phone, f"intro/{slide_id} (phone)", errors)
                if raw_p is not None:
                    staged[f"{slide_id}-phone.json"] = raw_p

    return errors, staged


def _commit_intro(intro_out_dir: Path, staged: dict[str, bytes]) -> None:
    if not staged:
        return
    intro_out_dir = Path(intro_out_dir)
    with tempfile.TemporaryDirectory(prefix="cloudmus-intro-") as tmp_str:
        tmp_dir = Path(tmp_str)
        for name, content in staged.items():
            (tmp_dir / name).write_bytes(content)

        intro_out_dir.mkdir(parents=True, exist_ok=True)
        for name in staged:
            tmp_file = intro_out_dir / f".{name}.tmp"
            shutil.copyfile(tmp_dir / name, tmp_file)
            os.replace(tmp_file, intro_out_dir / name)


def build_intro(highlights_dir: Path, intro_out_dir: Path) -> list[str]:
    """Build ``highlights/intro/*.py`` into ``intro_out_dir/<id>[-computer|-phone].json``."""
    errors, staged = _prepare_intro(highlights_dir)
    if errors:
        return errors
    _commit_intro(intro_out_dir, staged)
    return []


def main(
    argv: list[str] | None = None,
    *,
    highlights_dir: Path = HIGHLIGHTS_DIR,
    languages_cpp: Path = DEFAULT_LANGUAGES_CPP,
    preview_template: Path = DEFAULT_PREVIEW_TEMPLATE,
) -> int:
    parser = argparse.ArgumentParser(description="Build CloudMus highlight slides and intro Lottie JSON.")
    parser.add_argument("--out", type=Path, help="Output directory for release slides and index.json")
    parser.add_argument("--only", help="Rebuild only the specified x.y.z release version")
    parser.add_argument("--preview", action="store_true", help="Also write preview.html into --out")
    parser.add_argument("--intro-out", type=Path, help="Output directory for intro/*.py Lottie JSON")
    args = parser.parse_args(argv)

    if args.out is None and args.intro_out is None:
        parser.error("at least one of --out or --intro-out is required")
    if args.preview and args.out is None:
        parser.error("--preview requires --out")
    if args.only is not None and args.out is None:
        parser.error("--only requires --out")

    all_errors: list[str] = []
    rel_state: tuple[dict[str, Any] | None, dict[str, bytes], bytes | None] | None = None
    intro_staged: dict[str, bytes] | None = None

    if args.out is not None:
        errs, index_data, staged_files, preview_bytes = _prepare_releases(
            highlights_dir,
            args.out,
            only=args.only,
            preview=args.preview,
            languages_cpp=languages_cpp,
            preview_template=preview_template,
        )
        all_errors.extend(errs)
        if not errs:
            rel_state = (index_data, staged_files, preview_bytes)

    if args.intro_out is not None:
        errs, staged = _prepare_intro(highlights_dir)
        all_errors.extend(errs)
        if not errs:
            intro_staged = staged

    if all_errors:
        for err in all_errors:
            print(f"error: {err}", file=sys.stderr)
        return 1

    if args.out is not None and rel_state is not None:
        index_data, staged_files, preview_bytes = rel_state
        assert index_data is not None
        _commit_releases(args.out, index_data, staged_files, preview_bytes)
    if args.intro_out is not None and intro_staged is not None:
        _commit_intro(args.intro_out, intro_staged)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
