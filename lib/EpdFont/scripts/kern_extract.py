"""Read a font's pair kerning from its layout tables, the way an OpenType shaper applies it.

FreeType's get_kerning() reads only the legacy 'kern' table, while modern fonts keep their kerning
in the GPOS 'kern' feature. extract_raw_kerning() reads both: the legacy table, and the feature's
PairPos lookups (type 2, and type 9 Extension lookups wrapping them) in both formats, by the rules
a shaper follows:
  - a script's 'kern' lookups are those its default language system lists (as its required
    feature too); a named language system's are not read. A shaper applies one script's, and a
    .cpfont holds one table for all of them, so each left glyph takes one set: the primary
    script's (latn, else DFLT) when a lookup of theirs covers it (a PairPos subtable with an
    XAdvance lists it first in a pair, and the lookup's flags keep it), even for a pair they do
    not kern; else the other scripts' lookups, less the primary's and less those only DFLT or
    dflt lists, which reach no script the font names. Taking every 'kern' lookup over-kerned
    Latin in fonts that split their kerning by script;
  - the lookups of a set each add their adjustment;
  - within one lookup, the FIRST subtable that matches a pair decides it, even with a zero value.
    A PairPos format 1 subtable matches only the pairs it lists; a format 2 subtable matches every
    pair whose left glyph it covers, through its class matrix (class 0 included). Fonts put their
    pair exceptions (format 1) ahead of their class kerning (format 2) for exactly this;
  - the legacy 'kern' table only counts when GPOS has no 'kern' feature. Fonts that carry both
    repeat their pairs in each;
  - a lookup whose LookupFlag skips a glyph by its class in the font's GDEF (IgnoreBaseGlyphs,
    IgnoreLigatures, IgnoreMarks, a MarkAttachmentType or UseMarkFilteringSet) kerns no pair holding
    it, as HarfBuzz and the firmware's GPOS reader (freeink-sdk Gpos.cpp) apply it to adjacent pairs.
    Without a GDEF (or one whose version is not 1.x) every glyph is unclassified and nothing is
    skipped; as in HarfBuzz, a class outside 1-4 counts as unclassified and the reserved flag bits
    change nothing. Caecilia LT's kern lookups set 0x000E over Latin letters classed as base glyphs:
    HarfBuzz kerns none of them, and neither do the converters.
Adding up every subtable and both tables instead kerned exception pairs twice: Literata's "Va" came
out at -160 units instead of -70, Inter's "L*" at -348 instead of -81.

Imported by fontconvert_sdcard.py and fontconvert.py, which used to carry a copy each. The browser
converter reads kerning the same way in tools/ftwasm/js (cpfont-writer.mjs prepareKerning(),
otf-tables.mjs pairPos()); test_kern_extract.py checks both on the same fonts.

Based on crosspoint-reader PRs #3795 and #3800 (Stefan VanBuren, @stefanvanburen).
"""

import sys

# LookupFlag bits that skip glyphs by their GDEF class (OpenType chapter 2).
IGNORE_BASE_GLYPHS = 0x0002
IGNORE_LIGATURES = 0x0004
IGNORE_MARKS = 0x0008
USE_MARK_FILTERING_SET = 0x0010
MARK_ATTACHMENT_TYPE = 0xFF00
SKIPPING_FLAGS = IGNORE_BASE_GLYPHS | IGNORE_LIGATURES | IGNORE_MARKS | USE_MARK_FILTERING_SET | MARK_ATTACHMENT_TYPE

# The ValueFormat bit of a ValueRecord's XAdvance. A PairPos subtable without it in its first record covers no left
# glyph for the primary script, as the firmware's GPOS reader reads it (freeink-sdk Gpos.cpp leftCoverage()).
X_ADVANCE = 0x0004
NO_REQUIRED_FEATURE = 0xFFFF


def _gdef(font):
    """The font's GDEF table as lookup flags read it, or None: none, or not version 1.x."""
    if 'GDEF' not in font:
        return None
    try:
        table = font['GDEF'].table
        if (table.Version >> 16) != 1:
            return None
        # Read what the flags need now: a GDEF fontTools cannot read counts as none, as a short one does in
        # the firmware.
        for name in ('GlyphClassDef', 'MarkAttachClassDef', 'MarkGlyphSetsDef'):
            getattr(table, name, None)
    except Exception:
        return None
    return table


def _skips(gdef, flags, mark_set, glyph):
    """Whether a lookup with these flags skips `glyph` (HarfBuzz's check_glyph_property)."""
    classes = gdef.GlyphClassDef.classDefs if gdef.GlyphClassDef else {}
    glyph_class = classes.get(glyph, 0)
    if glyph_class == 1:
        return bool(flags & IGNORE_BASE_GLYPHS)
    if glyph_class == 2:
        return bool(flags & IGNORE_LIGATURES)
    if glyph_class != 3:
        return False  # unclassified, a component, or a class GDEF does not define
    if flags & IGNORE_MARKS:
        return True
    if flags & USE_MARK_FILTERING_SET:
        sets = getattr(gdef, 'MarkGlyphSetsDef', None) if gdef.Version >= 0x00010002 else None
        if sets is None or mark_set >= len(sets.Coverage):
            return True  # a set the table does not have holds no mark
        return glyph not in sets.Coverage[mark_set].glyphs
    if flags & MARK_ATTACHMENT_TYPE:
        attach = gdef.MarkAttachClassDef.classDefs if gdef.MarkAttachClassDef else {}
        return (attach.get(glyph, 0) & 0xFF) != flags >> 8
    return False


def _lookup_glyphs(gdef, lookup, glyphs):
    """The glyphs a lookup may kern: `glyphs`, less those its flags skip. A pair holding a skipped
    glyph is not the lookup's in either position, so dropping the glyph from both sides is the rule
    itself. The order of `glyphs` is kept (the converters' output depends on it)."""
    flags = lookup.LookupFlag
    if gdef is None or not flags & SKIPPING_FLAGS:
        return glyphs
    mark_set = getattr(lookup, 'MarkFilteringSet', 0) or 0
    return {glyph: None for glyph in glyphs if not _skips(gdef, flags, mark_set, glyph)}


def _pairpos_subtable(subtable, glyphs, raw_kern, claimed_pairs, claimed_left):
    """Adds what a PairPos subtable (format 1 or 2) kerns among `glyphs` to raw_kern.

    claimed_pairs and claimed_left are what earlier subtables of the same lookup matched: the pairs
    a format 1 subtable listed, and the left glyphs a format 2 subtable covered (all their pairs).
    Those are skipped here, and this subtable's matches are added to them.
    """
    if subtable.Format == 1:
        # Individual pairs: a listed pair matches whatever its value
        for i, coverage_glyph in enumerate(subtable.Coverage.glyphs):
            if coverage_glyph not in glyphs or coverage_glyph in claimed_left:
                continue
            pair_set = subtable.PairSet[i]
            for pvr in pair_set.PairValueRecord:
                key = (coverage_glyph, pvr.SecondGlyph)
                if pvr.SecondGlyph not in glyphs or key in claimed_pairs:
                    continue
                claimed_pairs.add(key)
                xa = 0
                if hasattr(pvr, 'Value1') and pvr.Value1:
                    xa = getattr(pvr.Value1, 'XAdvance', 0) or 0
                if xa != 0:
                    raw_kern[key] = raw_kern.get(key, 0) + xa
    elif subtable.Format == 2:
        # Class-based pairs — iterate by class, not by glyph, to avoid
        # O(glyphs²) explosion for CJK fonts with many requested glyphs.
        class_def1 = subtable.ClassDef1.classDefs if subtable.ClassDef1 else {}
        class_def2 = subtable.ClassDef2.classDefs if subtable.ClassDef2 else {}
        coverage_set = set(subtable.Coverage.glyphs)

        # Build reverse mappings: class_id -> list of glyph names
        left_by_class = {}   # only glyphs in coverage AND requested AND not claimed yet
        for glyph in glyphs:
            if glyph not in coverage_set or glyph in claimed_left:
                continue
            c1 = class_def1.get(glyph, 0)
            left_by_class.setdefault(c1, []).append(glyph)

        right_by_class = {}  # all requested glyphs
        for glyph in glyphs:
            c2 = class_def2.get(glyph, 0)
            right_by_class.setdefault(c2, []).append(glyph)

        # Iterate class pairs (typically << glyph pairs)
        for c1, class1_rec in enumerate(subtable.Class1Record):
            if c1 not in left_by_class:
                continue
            for c2, c2_rec in enumerate(class1_rec.Class2Record):
                xa = 0
                if hasattr(c2_rec, 'Value1') and c2_rec.Value1:
                    xa = getattr(c2_rec.Value1, 'XAdvance', 0) or 0
                if xa == 0:
                    continue
                if c2 not in right_by_class:
                    continue
                for lg in left_by_class[c1]:
                    for rg in right_by_class[c2]:
                        key = (lg, rg)
                        if key not in claimed_pairs:
                            raw_kern[key] = raw_kern.get(key, 0) + xa
            # A covered left glyph matches here with every right glyph, zero values included.
            claimed_left.update(left_by_class[c1])


def extract_raw_kerning(font, glyphs):
    """{(left glyph name, right glyph name): adjustment in design units} for the pairs of `glyphs`
    (glyph names: a set or a dict's keys) that `font` (a fontTools TTFont) kerns."""
    raw_kern = {}

    gpos = font['GPOS'].table if 'GPOS' in font else None
    kern_features = [fr for fr in gpos.FeatureList.FeatureRecord
                     if fr.FeatureTag == 'kern'] if gpos and gpos.FeatureList else []

    # 1. Legacy kern table, only when GPOS has no 'kern' feature
    if 'kern' in font and not kern_features:
        for subtable in font['kern'].kernTables:
            if hasattr(subtable, 'kernTable'):
                for (lg, rg), val in subtable.kernTable.items():
                    if lg in glyphs and rg in glyphs:
                        raw_kern[(lg, rg)] = raw_kern.get((lg, rg), 0) + val

    # 2. GPOS 'kern' feature: the primary script's lookups for every left glyph they cover, the
    #    other scripts' for the rest.
    if kern_features:
        gdef = _gdef(font)
        primary, fallback = _kern_lookup_sets(gpos)
        covered = _add_kern_lookups(gpos, gdef, primary, glyphs, raw_kern)
        fallback_kern = {}
        _add_kern_lookups(gpos, gdef, fallback, glyphs, fallback_kern)
        raw_kern.update((pair, value) for pair, value in fallback_kern.items() if pair[0] not in covered)
    return raw_kern


def _kern_lookup_sets(gpos):
    """The GPOS 'kern' lookups as (primary, fallback), sets of LookupList indices.

    A script's lookups are those of the 'kern' features its DefaultLangSys lists, its required
    feature included; a script without a DefaultLangSys has none, and LangSysRecords are not read.
    primary: latn's, else DFLT's, else none. fallback: the other scripts' less the primary's and
    less those only DFLT or dflt lists; that is, what the scripts tagged neither DFLT nor dflt
    list, less the primary's.
    """
    features = gpos.FeatureList.FeatureRecord
    scripts = []  # (tag, lookups) of each script with a DefaultLangSys, in ScriptList order
    for record in (gpos.ScriptList.ScriptRecord if gpos.ScriptList else []):
        langsys = record.Script.DefaultLangSys if record.Script else None
        if langsys is None:
            continue
        indices = list(langsys.FeatureIndex)
        if langsys.ReqFeatureIndex != NO_REQUIRED_FEATURE:
            indices.append(langsys.ReqFeatureIndex)
        lookups = {li for i in indices if i < len(features) and features[i].FeatureTag == 'kern'
                   for li in features[i].Feature.LookupListIndex}
        scripts.append((record.ScriptTag, lookups))
    primary = next((lookups for want in ('latn', 'DFLT') for tag, lookups in scripts if tag == want), set())
    named = set().union(*(lookups for tag, lookups in scripts if tag not in ('DFLT', 'dflt')))
    return primary, named - primary


def _add_kern_lookups(gpos, gdef, lookup_indices, glyphs, raw_kern):
    """Adds what the lookups kern among `glyphs` to raw_kern, each lookup once, and returns the left
    glyphs they cover: those a PairPos subtable with an XAdvance (X_ADVANCE) lists first in a pair,
    in a lookup whose flags keep them. Lookups add up, so the order they are read in does not matter."""
    covered = set()
    for li in sorted(lookup_indices):
        lookup = gpos.LookupList.Lookup[li]
        lookup_glyphs = _lookup_glyphs(gdef, lookup, glyphs)
        claimed_pairs, claimed_left = set(), set()
        for st in lookup.SubTable:
            actual = st
            # Unwrap Extension (lookup type 9) wrappers. After unwrapping,
            # `lookup.LookupType` is still 9 and the unwrapped subtable
            # carries `Format` rather than `LookupType`, so the *effective*
            # type for the dispatch below comes from `st.ExtensionLookupType`.
            if lookup.LookupType == 9 and hasattr(st, 'ExtSubTable'):
                actual = st.ExtSubTable
            effective_type = getattr(st, 'ExtensionLookupType', lookup.LookupType)
            if hasattr(actual, 'Format'):
                # Only PairPos (type 2) is kerning: another type under 'kern' (contextual
                # positioning, say) has a Format too, but none of the fields read above.
                if effective_type == 2:
                    if actual.Format in (1, 2) and actual.ValueFormat1 & X_ADVANCE:
                        covered.update(g for g in actual.Coverage.glyphs if g in lookup_glyphs)
                    _pairpos_subtable(actual, lookup_glyphs, raw_kern, claimed_pairs, claimed_left)
                else:
                    print(f"  Debug: skipping unsupported GPOS kern lookupType="
                          f"{effective_type} (outer={lookup.LookupType}, Format={actual.Format})",
                          file=sys.stderr)
    return covered
