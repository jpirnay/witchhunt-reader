#include "TtfOpenType.h"

#include <GlyphKey.h>
#include <Gpos.h>
#include <Gsub.h>
#include <KernTable.h>
#include <Memory.h>

namespace ttf {

bool Kerning::resolve(FontBytes& bytes, const Face& face) {
  entries_.reset();
  count_ = 0;
  legacy_ = false;
  // The layout tables are read in place: in SD mode every table but the outlines is mapped.
  const uint8_t* gpos = face.gpos != 0 ? bytes.span(face.gpos, face.gposLength) : nullptr;
  if (gpos != nullptr) {
    const unsigned found = freeink::font::gpos::ResolveKernSubtables(gpos, face.gposLength, nullptr, 0);
    if (found != 0) {
      const uint16_t keep = found < kMaxEntries ? static_cast<uint16_t>(found) : kMaxEntries;
      entries_ = makeUniqueNoThrow<uint32_t[]>(keep);
      if (!entries_) return false;
      freeink::font::gpos::ResolveKernSubtables(gpos, face.gposLength, entries_.get(), keep);
      count_ = keep;
      return true;
    }
  }
  // No GPOS kerning: the legacy table, read in place at each pair.
  legacy_ = face.kern != 0 && bytes.span(face.kern, face.kernLength) != nullptr;
  return legacy_;
}

int32_t Kerning::pair(FontBytes& bytes, const Face& face, const uint16_t left, const uint16_t right,
                      bool* covered) const {
  if (count_ != 0) {
    if (const uint8_t* gpos = bytes.span(face.gpos, face.gposLength)) {
      // Without GDEF (or one that cannot be mapped) every glyph is unclassified: no lookup skips one.
      const uint8_t* gdef = face.gdef != 0 ? bytes.span(face.gdef, face.gdefLength) : nullptr;
      return freeink::font::gpos::PairKernAdjustment(gpos, face.gposLength, entries_.get(), count_, left, right, gdef,
                                                     gdef != nullptr ? face.gdefLength : 0, covered);
    }
  } else if (legacy_) {
    if (const uint8_t* kern = bytes.span(face.kern, face.kernLength)) {
      return freeink::font::kerntable::PairKernAdjustment(kern, face.kernLength, left, right, covered);
    }
  }
  if (covered) *covered = false;
  return 0;
}

bool kernsByGdefClass(FontBytes& bytes, const Face& face) {
  const uint8_t* gpos = face.gpos != 0 ? bytes.span(face.gpos, face.gposLength) : nullptr;
  const uint8_t* gdef = face.gdef != 0 ? bytes.span(face.gdef, face.gdefLength) : nullptr;
  return gpos != nullptr && gdef != nullptr &&
         freeink::font::gpos::KernsByGdefClass(gpos, face.gposLength, gdef, face.gdefLength);
}

bool splitsKernByScript(FontBytes& bytes, const Face& face) {
  const uint8_t* gpos = face.gpos != 0 ? bytes.span(face.gpos, face.gposLength) : nullptr;
  return gpos != nullptr && freeink::font::gpos::SplitsKernByScript(gpos, face.gposLength);
}

uint16_t Ligatures::glyphFor(FontBytes& bytes, const Face& face, const uint32_t codepoint) const {
  // A glyph key names the glyph itself; one past the font's glyphs names none.
  if (glyph_key::is(codepoint)) {
    const uint16_t glyph = glyph_key::glyphOf(codepoint);
    return glyph < face.numGlyphs ? glyph : 0;
  }
  if (codepoint >= kFirst && codepoint < kFirst + 5 && glyphs[codepoint - kFirst] != 0) {
    return glyphs[codepoint - kFirst];
  }
  return glyphIndex(bytes, face, codepoint);
}

bool resolveLigatures(FontBytes& bytes, const Face& face, Ligatures* out) {
  *out = Ligatures{};
  const uint8_t* gsub = face.gsub != 0 ? bytes.span(face.gsub, face.gsubLength) : nullptr;
  if (gsub == nullptr) return false;
  const uint32_t f = glyphIndex(bytes, face, 'f');
  const uint32_t i = glyphIndex(bytes, face, 'i');
  const uint32_t l = glyphIndex(bytes, face, 'l');
  if (f == 0) return false;
  const uint32_t sequences[5][3] = {{f, f, 0}, {f, i, 0}, {f, l, 0}, {f, f, i}, {f, f, l}};
  const unsigned lengths[5] = {2, 2, 2, 3, 3};
  for (uint8_t k = 0; k < 5; ++k) {
    if (sequences[k][lengths[k] - 1] == 0) continue;
    const uint32_t glyph = freeink::font::gsub::LigatureGlyphId(gsub, face.gsubLength, sequences[k], lengths[k]);
    // A glyph the font does not have would draw as missing, every time: without it the letters draw instead.
    out->glyphs[k] = glyph != 0 && glyph < face.numGlyphs ? static_cast<uint16_t>(glyph) : 0;
  }
  // In the order EpdFont searches them (left << 16 | right); ffi and ffl chain through ff.
  const auto add = [out](const uint32_t left, const uint32_t right, const uint8_t k) {
    if (out->glyphs[k] != 0) out->pairs[out->count++] = EpdLigaturePair{left << 16 | right, Ligatures::kFirst + k};
  };
  add('f', 'f', 0);
  add('f', 'i', 1);
  add('f', 'l', 2);
  if (out->glyphs[0] != 0) {
    add(Ligatures::kFirst, 'i', 3);
    add(Ligatures::kFirst, 'l', 4);
  }
  return out->count != 0;
}

}  // namespace ttf
