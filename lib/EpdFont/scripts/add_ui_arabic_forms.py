#!/usr/bin/env python3
"""Give the joined shapes of the Kurdish letters U+0695, U+06B5 and U+06CE code points a UI face can hold them under.

The UI draws Arabic in its contextual presentation forms (BidiUtils::arabicUiForms), and Unicode encodes none for
these three letters: Noto Sans Arabic UI holds their joined shapes as glyphs that only its GSUB table reaches. This
writes a copy of the font whose cmap names them, for convert-builtin-fonts.sh to cut the UI faces' Arabic from.

The code points are U+FDD0-FDDB, twelve of the 32 noncharacters Unicode sets aside inside the Arabic Presentation
Forms-A block for a program's own use: no text holds them, and nothing stores them (a formed string lives as long as
it is drawn), so they can be renumbered at any time. Three places have to agree with FORMS and LAM_ALEF_*:
lib/MiniBidi/minibidi.c, which writes them, scripts/gen_bidi_classes_ext.py, which makes them Arabic letters to the
bidi algorithm, and ui_font_coverage.py.

Usage: python add_ui_arabic_forms.py <NotoSansArabicUI-*.ttf> <out.ttf>
"""

import sys

from fontTools.ttLib import TTFont
from fontTools.ttLib.tables._g_l_y_f import Glyph, GlyphComponent

# Isolated, final, initial, medial, the order of Unicode's own forms.
FORMS = {
    0xFDD0: "uni0695",  # reh with small V below
    0xFDD1: "uni0695.fina",
    0xFDD2: "uni06B5",  # lam with small V
    0xFDD3: "uni06B5.fina",
    0xFDD4: "uni06B5.init",
    0xFDD5: "uni06B5.medi",
    0xFDD6: "uni06CE",  # farsi yeh with small V
    0xFDD7: "uni06CE.fina",
    0xFDD8: "uni06CE.init",
    0xFDD9: "uni06CE.medi",
}
# Lam with small V and alef. The font draws it after a letter that joins it; for the isolated one it has the plain
# Lam-Alef and the V (U+065A) and no glyph of both, so that one is put together here.
LAM_ALEF_ISOLATED = 0xFDDA
LAM_ALEF_FINAL = 0xFDDB
LAM_ALEF_FINAL_GLYPH = "uni06B50627.fina"
PLAIN_LAM_ALEF = "uni06440627"
SMALL_V = "uni065A"


def mark_offset(font, ligature, mark):
    """Where GPOS puts `mark` on the first letter of `ligature`, as an (x, y) offset of the mark's glyph."""
    for lookup in font["GPOS"].table.LookupList.Lookup:
        for subtable in lookup.SubTable:
            if subtable.LookupType == 9:
                subtable = subtable.ExtSubTable
            if subtable.LookupType != 5:
                continue
            if mark not in subtable.MarkCoverage.glyphs or ligature not in subtable.LigatureCoverage.glyphs:
                continue
            record = subtable.MarkArray.MarkRecord[subtable.MarkCoverage.glyphs.index(mark)]
            attach = subtable.LigatureArray.LigatureAttach[subtable.LigatureCoverage.glyphs.index(ligature)]
            anchor = attach.ComponentRecord[0].LigatureAnchor[record.Class]
            if anchor:
                return (anchor.XCoordinate - record.MarkAnchor.XCoordinate,
                        anchor.YCoordinate - record.MarkAnchor.YCoordinate)
    sys.exit(f"GPOS has no anchor for {mark} on {ligature}")


def add_isolated_lam_alef(font):
    """Add the isolated Lam-Alef with the V where the final one has it, moved by what GPOS moves a mark between the
    two. The anchors alone would set the V a tenth of an em higher than the font draws it in its own ligature."""
    glyf = font["glyf"]
    final_lam_alef, final_v = glyf[LAM_ALEF_FINAL_GLYPH].components
    if final_v.glyphName != SMALL_V:
        sys.exit(f"{LAM_ALEF_FINAL_GLYPH}: {final_v.glyphName} where {SMALL_V} was expected")
    isolated = mark_offset(font, PLAIN_LAM_ALEF, SMALL_V)
    final = mark_offset(font, final_lam_alef.glyphName, SMALL_V)

    glyph = Glyph()
    glyph.numberOfContours = -1
    glyph.components = []
    for name, x, y in ((PLAIN_LAM_ALEF, 0, 0),
                       (SMALL_V, final_v.x + isolated[0] - final[0], final_v.y + isolated[1] - final[1])):
        component = GlyphComponent()
        component.glyphName, component.x, component.y = name, x, y
        component.flags = 0x0002 | 0x0004  # ARGS_ARE_XY_VALUES, ROUND_XY_TO_GRID
        glyph.components.append(component)

    name = "uni06B50627"
    font.setGlyphOrder(font.getGlyphOrder() + [name])
    glyf.glyphOrder = font.getGlyphOrder()
    glyf.glyphs[name] = glyph
    font["hmtx"][name] = font["hmtx"][PLAIN_LAM_ALEF]
    glyph.recalcBounds(glyf)
    return name


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    font = TTFont(sys.argv[1])
    forms = dict(FORMS)
    forms[LAM_ALEF_ISOLATED] = add_isolated_lam_alef(font)
    forms[LAM_ALEF_FINAL] = LAM_ALEF_FINAL_GLYPH
    missing = [name for name in forms.values() if name not in font["glyf"].glyphs]
    if missing:
        sys.exit(f"{sys.argv[1]}: no glyph {', '.join(missing)}")
    for table in font["cmap"].tables:
        if table.isUnicode():
            table.cmap.update(forms)
    font.save(sys.argv[2])


if __name__ == "__main__":
    main()
