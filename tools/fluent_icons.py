#!/usr/bin/env python3
"""Builds the menu's icon font from the Fluent UI System Icons' SVGs (needs fontTools: pip install fonttools).

Reads the icon list from ui/icons.h (each IconId line ends in "// <saved name>, <drawing>"), the drawings from
third_party/fluent/icons/<drawing>_filled.svg (a drawing whose name ends in _regular is the outlined one, for a state that
is off), and writes ui/fluent_data.h: the saved names and a TrueType font with one glyph per icon at U+E000 + its IconId. To add an icon, copy its _20_filled.svg from the @fluentui/svg-icons package, add
its line to ui/icons.h and run this script from any folder.
"""
import io
import re
from pathlib import Path

from fontTools.fontBuilder import FontBuilder
from fontTools.pens.boundsPen import BoundsPen
from fontTools.pens.cu2quPen import Cu2QuPen
from fontTools.pens.transformPen import TransformPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.svgLib.path import parse_path

ROOT = Path(__file__).resolve().parent.parent
EM = 2048
# How much larger a drawing of each grid is made: at 1080p a row's 18-pixel icon shows the 20-pixel drawing at its own
# size, with its edges on whole pixels, and a button's 16-pixel icon the 16-pixel one
ZOOM = {16: 1.0, 20: 20 / 18}
FIRST = 0xE000


def icon_list():
    text = (ROOT / "ui/icons.h").read_text(encoding="utf-8")
    body = text[text.index("enum class IconId"):text.index("    Count,")]
    return re.findall(r"^    \w+,\s*// ([a-z0-9-]+), ([a-z0-9_]+)$", body, re.M)


def glyph(name):
    file = name if name.endswith("_regular") else name + "_filled"
    svg = (ROOT / f"third_party/fluent/icons/{file}.svg").read_text(encoding="utf-8")
    grid = int(file.rsplit("_", 2)[1])
    if f'viewBox="0 0 {grid} {grid}"' not in svg or re.search(r"<(?!/?(svg|path)\b)|fill-rule", svg):
        raise SystemExit(f"{file}.svg: expected only nonzero paths in a {grid} x {grid} viewBox")
    zoom = ZOOM[grid]
    s = EM / grid * zoom
    edge = EM * (1 - zoom) / 2
    paths = re.findall(r'<path d="([^"]+)"', svg)
    # A drawing that is not in the middle of its grid (a document with a badge) is moved there, by whole pixels
    box = BoundsPen(None)
    for d in paths:
        parse_path(d, box)
    x0, y0, x1, y1 = box.bounds
    dx, dy = int((grid - x0 - x1) / 2), int((grid - y0 - y1) / 2)
    pen = TTGlyphPen(None)
    # Up is positive in a font: the drawing is flipped, which also turns its outlines the way TrueType wants them
    to = TransformPen(Cu2QuPen(pen, 1.0), (s, 0, 0, -s, edge + dx * s, EM - edge - dy * s))
    for d in paths:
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
        "// Written by tools/fluent_icons.py: do not edit by hand.",
        "// Fluent UI System Icons, filled style (MIT License, Copyright (c) 2020 Microsoft Corporation; full text in",
        "// third_party/fluent/LICENSE), as a TrueType font with one glyph per ApexUi::IconId.",
        "",
        "namespace ApexUi::FluentData {",
        "",
        f"inline constexpr unsigned kFirst = 0x{FIRST:X}; // the glyph of IconId 0; the others follow in order",
        "",
        "// The name a preset saves for each icon (kept from the set the menu used before, so older presets keep theirs)",
        "inline constexpr const char* kNames[] = {",
    ]
    lines += [f'    "{name}",' for name, _ in icons]
    lines += ["};", "", "inline constexpr unsigned char kFont[] = {"]
    lines += ["    " + "".join(f"{b}," for b in data[i:i + 32]) for i in range(0, len(data), 32)]
    lines += ["};", "", "} // namespace ApexUi::FluentData", ""]
    (ROOT / "ui/fluent_data.h").write_text("\n".join(lines), encoding="utf-8", newline="\n")
    print(f"{len(icons)} icons, {len(data)} bytes")


if __name__ == "__main__":
    main()
