#!/usr/bin/env python3
"""Brings core/translations/cloudmus_<code>.ts, the texts of both Qt fronts and
the core, up to date with the sources: adds the new texts, drops those gone,
and names what's left to translate.

A text is in there once, whichever front and place it's shown in: one English
text is one translation (I18n::Translator looks it up without Qt's context).
Where one English word takes two, tell them apart in the code, the same way in
both fronts: tr("Next", "introduction").

    python3 core/tools/update-translations.py [--lupdate PATH] [--check]

--check changes nothing and fails if there's anything to do.
"""
import argparse
import shutil
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
from pathlib import Path
from xml.sax.saxutils import escape

ROOT = Path(__file__).resolve().parents[2]
CATALOGS = ROOT / "core" / "translations"
SOURCES = ["core/src", "fronts/desktop/src", "fronts/mobile/src", "fronts/mobile/qml"]
# I18n::Catalog asks for this one.
CONTEXT = "CloudMus"

# The mobile front's developer tools stay English: what only these show...
ENGLISH_CONTEXTS = {"DeveloperPage", "LogPage", "Ui::Platform"}
# ...the way there, and what reads the same in any language.
ENGLISH_TEXTS = {"Developer tools", "1080"}


def key(message):
    return message.findtext("source"), message.findtext("comment") or "", message.get("numerus") == "yes"


def read_catalog(path):
    """The language, and {key: the translation, or a list of plural forms}."""
    root = ET.parse(path).getroot()
    texts = {}
    for message in root.iter("message"):
        translation = message.find("translation")
        if key(message)[2]:
            value = [form.text or "" for form in translation.findall("numerusform")]
        else:
            value = translation.text or ""
        if translation.get("type") == "unfinished":
            value = ""
        texts[key(message)] = value
    return root.get("language"), texts


def write_catalog(path, language, texts, notes):
    quoted = lambda text: escape(text, {"'": "&apos;", '"': "&quot;"})
    out = ['<?xml version="1.0" encoding="utf-8"?>', "<!DOCTYPE TS>",
           f'<TS version="2.1" language="{language}" sourcelanguage="en">', "<context>", f"    <name>{CONTEXT}</name>"]
    for (source, comment, numerus), value in sorted(texts.items(), key=lambda x: (x[0][0].lower(), x[0])):
        out.append('    <message numerus="yes">' if numerus else "    <message>")
        out.append(f"        <source>{quoted(source)}</source>")
        if comment:
            out.append(f"        <comment>{quoted(comment)}</comment>")
        if note := notes.get((source, comment, numerus)):
            out.append(f"        <extracomment>{quoted(note)}</extracomment>")
        if numerus and value:
            out.append("        <translation>")
            out += [f"            <numerusform>{quoted(form)}</numerusform>" for form in value]
            out.append("        </translation>")
        elif value:
            out.append(f"        <translation>{quoted(value)}</translation>")
        elif numerus:
            out.append('        <translation type="unfinished"><numerusform></numerusform></translation>')
        else:
            out.append('        <translation type="unfinished"></translation>')
        out.append("    </message>")
    out += ["</context>", "</TS>", ""]
    text = "\n".join(out)
    changed = not path.exists() or path.read_text(encoding="utf-8") != text
    return changed, text


def extract(lupdate):
    """{key: the contexts it's in}, {key: the note for translators}."""
    with tempfile.TemporaryDirectory() as folder:
        found = Path(folder) / "found.ts"
        subprocess.run(
            [lupdate, *SOURCES, "-recursive", "-extensions", "cpp,h,mm,qml", "-locations", "none", "-silent",
             "-source-language", "en", "-target-language", "en", "-ts", str(found)],
            cwd=ROOT, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        contexts, notes = {}, {}
        for context in ET.parse(found).getroot().findall("context"):
            for message in context.findall("message"):
                contexts.setdefault(key(message), set()).add(context.findtext("name"))
                if note := message.findtext("extracomment"):
                    notes[key(message)] = note
    return contexts, notes


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--lupdate", default=shutil.which("lupdate") or shutil.which("lupdate6") or "lupdate")
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()

    contexts, notes = extract(args.lupdate)
    outdated, missing = [], {}
    for path in sorted(CATALOGS.glob("cloudmus_*.ts")):
        language, texts = read_catalog(path)
        wanted = {}
        for text, places in contexts.items():
            value = texts.get(text, "")
            if not value and (places <= ENGLISH_CONTEXTS or text[0] in ENGLISH_TEXTS):
                continue
            wanted[text] = value
            if not value:
                missing.setdefault(text[0], []).append(path.stem.split("_", 1)[1])
        changed, content = write_catalog(path, language, wanted, notes)
        if changed:
            outdated.append(path.name)
            if not args.check:
                path.write_text(content, encoding="utf-8")
    for name in outdated:
        print("out of date:" if args.check else "updated:", name)
    for source, languages in sorted(missing.items()):
        print("to translate:", repr(source), "-", " ".join(languages))
    return 1 if args.check and (outdated or missing) else 0


if __name__ == "__main__":
    sys.exit(main())
