#!/usr/bin/env python3
"""Writes test/ttf_rasterizer/stem_fit_golden.h: what the reference (stemfit.py) makes of every glyph of a few test
fonts at a few sizes, as hashes, for TtfStemFitTest.cpp to hold the C++ fitter to point for point.

Outlines come from FreeType unhinted (freetype-py), which the engine's loader matches glyph for glyph
(TtfVsFreeTypeTest.cpp). The standard widths come from each font's 'o', the lines from OS/2; for a shaped script's
font (2.13), both from the script's own characters, as a glyph of a shaped run is fitted.

    python3 tools/stem-fitter/gen_golden.py      # needs freetype-py and fontTools
"""
import shutil
import subprocess
import sys
from pathlib import Path

import freetype as F
from fontTools.ttLib import TTFont

sys.path.insert(0, str(Path(__file__).resolve().parent))
import stemfit  # noqa: E402

REPO = Path(__file__).resolve().parents[2]
FONT_DIR = REPO / "lib/EpdFont/builtinFonts/source"  # TTF_FONT_DIR
FIXTURE_DIR = REPO / "test/fixtures/fonts"  # TTF_FIXTURE_DIR
OUT = REPO / "test/ttf_rasterizer/stem_fit_golden.h"

# (directory, file, script): Latin sans, sans italic (no x fit), serif; CJK in TrueType and CFF outlines, sans and
# serif; the shaped scripts the fitter has rules for (stemfit.SCRIPTS), every glyph fitted with the script's references.
FONTS = [
    (0, "NotoSans/NotoSans-Regular.ttf", None),
    (0, "NotoSans/NotoSans-Italic.ttf", None),
    (0, "SourceSerif4Caption/SourceSerif4Caption-Regular.ttf", None),
    (1, "NotoSansJP-TrueType.ttf", None),
    (1, "NotoSansJP-Cff.otf", None),
    (1, "NotoSerifJP-Cff.otf", None),
    (1, "NotoSansDevanagari-Book-Regular.ttf", "deva"),
    (1, "NotoSansBengali-Book-Regular.ttf", "beng"),
    (1, "NotoNaskhArabic-Book-Regular.ttf", "arab"),
    (1, "NotoSansMyanmar-Book-Regular.ttf", "mymr"),
]
# ttf::FitScript's values.
FIT_SCRIPT = {None: 0, "deva": 1, "beng": 2, "arab": 3, "mymr": 4}
POINTS = [8, 10, 12, 14, 20]
BLOCK_GLYPHS = 256


def fnv1a(data, h=2166136261):
    for b in data:
        h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return h


def le(v, n):
    return (v & ((1 << (8 * n)) - 1)).to_bytes(n, "little")


def italic(font):
    """The engine's rule (TtfFace.cpp parseFace): macStyle, OS/2 fsSelection ITALIC or OBLIQUE, post.italicAngle."""
    if font["head"].macStyle & 2:
        return True
    if "OS/2" in font and font["OS/2"].fsSelection & 0x0201:
        return True
    return "post" in font and font["post"].italicAngle != 0


def os2_lines(font):
    os2 = font["OS/2"] if "OS/2" in font else None
    if os2 is None or os2.version < 2:
        return 0, 0
    return os2.sxHeight, os2.sCapHeight


def outline(face, glyph):
    face.load_glyph(glyph, F.FT_LOAD_NO_HINTING | F.FT_LOAD_NO_BITMAP)
    ol = face.glyph.outline
    return [[int(x), int(y)] for x, y in ol.points], [int(e) for e in ol.contours]


def script_outlines(face, script):
    """The outlines of the script's characters the face has and draws, as Rasterizer::measureScript loads them."""
    spec = stemfit.SCRIPTS[script]
    outlines = {}
    for c in spec["line"] + list(spec["std"][0]) + list(spec["std"][1]):
        g = face.get_char_index(c)
        if g and c not in outlines:
            pts, ends = outline(face, g)
            if pts:
                outlines[c] = (pts, ends)
    return outlines


def run(directory, name, script, points):
    path = (FONT_DIR if directory == 0 else FIXTURE_DIR) / name
    font = TTFont(str(path), lazy=True)
    face = F.Face(str(path))
    face.set_char_size(points << 6, points << 6, 150, 150)
    ppem = (points * 64 * 150 + 36) // 72
    top = None
    if script:
        std, lines, top = stemfit.script_references(script, script_outlines(face, script), ppem)
    else:
        o_pts = o_ends = None
        o = face.get_char_index("o")
        if o:
            o_pts, o_ends = outline(face, o)
        std, o_top = stemfit.references(o_pts, o_ends, ppem)
        x_height, cap_height = os2_lines(font)
        lines = stemfit.lines_for(x_height, cap_height, face.size.x_scale, o_top)
    fit_x = not italic(font)

    blocks = []
    block = 2166136261
    moved = 0
    for g in range(face.num_glyphs):
        if g and g % BLOCK_GLYPHS == 0:
            blocks.append(block)
            block = 2166136261
        pts, ends = outline(face, g)
        before = [list(p) for p in pts]
        if not stemfit.fit_mark(pts, ppem, top):
            stemfit.fit(pts, ends, ppem, std, lines, fit_x)
        moved += pts != before
        data = bytearray(le(g, 2) + le(len(pts), 2))
        for x, y in pts:
            data += le(x, 4) + le(y, 4)
        block = fnv1a(data, block)
    blocks.append(block)
    return dict(directory=directory, name=name, script=FIT_SCRIPT[script], points=points, glyphs=face.num_glyphs,
                moved=moved, std=std, line=top[0] if top else 0, blocks=blocks)


def main():
    cases = []
    for directory, name, script in FONTS:
        for points in POINTS:
            case = run(directory, name, script, points)
            print(f"{name} {points} pt: {case['glyphs']} glyphs, {case['moved']} moved, std {case['std']}, "
                  f"line {case['line']}")
            cases.append(case)
    out = [
        "// Generated by tools/stem-fitter/gen_golden.py from the reference, tools/stem-fitter/stemfit.py: do not edit.",
        "// Per font and size, the FNV-1a hash of every glyph's fitted points, in blocks of kBlockGlyphs glyphs",
        "// (TtfStemFitTest.cpp).",
        "#pragma once",
        "",
        "#include <cstdint>",
        "",
        "namespace stem_fit_golden {",
        "",
        f"constexpr uint32_t kBlockGlyphs = {BLOCK_GLYPHS};",
        "",
        "struct Case {",
        "  bool fixture;       // under TTF_FIXTURE_DIR, else TTF_FONT_DIR",
        "  const char* file;",
        "  uint8_t script;     // ttf::FitScript: Default measures 'o' and reads OS/2, a shaped script its characters",
        "  uint32_t points;",
        "  uint32_t glyphs;",
        "  uint32_t moved;     // glyphs the fitter moved",
        "  int32_t stdX;       // the standard widths",
        "  int32_t stdY;",
        "  int32_t line;       // a shaped script's top line, 26.6; 0 for none",
        "  uint32_t blockCount;",
        "  const uint32_t* blocks;",
        "};",
        "",
    ]
    for k, c in enumerate(cases):
        values = ", ".join(f"0x{b:08X}u" for b in c["blocks"])
        out.append(f"constexpr uint32_t kBlocks{k}[] = {{{values}}};")
    out.append("")
    out.append("constexpr Case kCases[] = {")
    for k, c in enumerate(cases):
        out.append(f"    {{{'true' if c['directory'] else 'false'}, \"{c['name']}\", {c['script']}, {c['points']}, "
                   f"{c['glyphs']}, {c['moved']}, {c['std'][0]}, {c['std'][1]}, {c['line']}, {len(c['blocks'])}, "
                   f"kBlocks{k}}},")
    out.append("};")
    out.append("")
    out.append("}  // namespace stem_fit_golden")
    OUT.write_text("\n".join(out) + "\n")
    clang_format = shutil.which("clang-format-21") or shutil.which("clang-format")
    if clang_format:
        subprocess.run([clang_format, "-style=file", "-i", str(OUT)], check=True, cwd=REPO)
    else:
        print("no clang-format: format the header before committing it")
    print(f"wrote {OUT.relative_to(REPO)}")


if __name__ == "__main__":
    main()
