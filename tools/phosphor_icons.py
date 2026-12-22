#!/usr/bin/env python3
"""Builds the menu's icon font from the Phosphor SVGs (needs fontTools: pip install fonttools).

Reads the icon list from ui/icons.h (each IconId line ends in "// <saved name>, <svg file>"), the drawings from
third_party/phosphor/icons/<svg file>.svg, and writes ui/phosphor_data.h: the saved names and a TrueType font with one
glyph per icon at U+E000 + its IconId. To add an icon, copy its -fill.svg from the @phosphor-icons/core package, add its
line to ui/icons.h and run this script from any folder.
"""
import io
import re
from pathlib import Path

from fontTools.fontBuilder import FontBuilder
from fontTools.pens.cu2quPen import Cu2QuPen
from fontTools.pens.transformPen import TransformPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.svgLib.path import parse_path

ROOT = Path(__file__).resolve().parent.parent
GRID = 256  # Phosphor's viewBox
EM = 2048
ZOOM = 1.08  # Phosphor leaves more air around a drawing than the menu's icon box needs
FIRST = 0xE000


def icon_list():
    text = (ROOT / "ui/icons.h").read_text(encoding="utf-8")
    body = text[text.index("enum class IconId"):text.index("    Count,")]
    return re.findall(r"^    \w+,\s*// ([a-z0-9-]+), ([a-z0-9-]+)$", body, re.M)


def glyph(name):
    svg = (ROOT / f"third_party/phosphor/icons/{name}.svg").read_text(encoding="utf-8")
    if f'viewBox="0 0 {GRID} {GRID}"' not in svg or re.search(r"<(?!/?(svg|path)\b)", svg):
        raise SystemExit(f"{name}.svg: expected only paths in a {GRID} x {GRID} viewBox")
    s = EM / GRID * ZOOM
    edge = EM * (1 - ZOOM) / 2
    pen = TTGlyphPen(None)
    # Up is positive in a font: the drawing is flipped, which also turns its outlines the way TrueType wants them
    to = TransformPen(Cu2QuPen(pen, 1.0), (s, 0, 0, -s, edge, EM - edge))
    for d in re.findall(r'<path d="([^"]+)"', svg):
        parse_path(d, to)
    return pen.glyph()


def main():
    icons = icon_list()
    names = [".notdef"] + [f"i{n}" for n in range(len(icons))]
    glyphs = {".notdef": TTGlyphPen(None).glyph()} | {f"i{n}": glyph(svg) for n, (_, svg) in enumerate(icons)}
    font = FontBuilder(EM, isTTF=True)
    font.font.recalcTimestamp = False
    font.setupGlyphOrder(names)
    font.setupCharacterMap({FIRST + n: f"i{n}" for n in range(len(icons))})
    font.setupGlyf(glyphs)
    font.setupHorizontalMetrics({n: (EM, getattr(glyphs[n], "xMin", 0) or 0) for n in names})
    # The whole em is above the baseline: a glyph's box is exactly the square the menu draws the icon in
    font.setupHorizontalHeader(ascent=EM, descent=0)
    font.setupPost(keepGlyphNames=False)
    font.font["head"].created = font.font["head"].modified = 0
    out = io.BytesIO()
    font.save(out)
    data = out.getvalue()

    lines = [
        "#pragma once",
        "// Written by tools/phosphor_icons.py: do not edit by hand.",
        "// Phosphor Icons, fill weight (MIT License, Copyright (c) 2023 Phosphor Icons; full text in",
        "// third_party/phosphor/LICENSE), as a TrueType font with one glyph per ApexUi::IconId.",
        "",
        "namespace ApexUi::PhosphorData {",
        "",
        f"inline constexpr unsigned kFirst = 0x{FIRST:X}; // the glyph of IconId 0; the others follow in order",
        "",
        "// The name a preset saves for each icon (kept from the set the menu used before, so older presets keep theirs)",
        "inline constexpr const char* kNames[] = {",
    ]
    lines += [f'    "{name}",' for name, _ in icons]
    lines += ["};", "", "inline constexpr unsigned char kFont[] = {"]
    lines += ["    " + "".join(f"{b}," for b in data[i:i + 32]) for i in range(0, len(data), 32)]
    lines += ["};", "", "} // namespace ApexUi::PhosphorData", ""]
    (ROOT / "ui/phosphor_data.h").write_text("\n".join(lines), encoding="utf-8", newline="\n")
    print(f"{len(icons)} icons, {len(data)} bytes")


if __name__ == "__main__":
    main()
