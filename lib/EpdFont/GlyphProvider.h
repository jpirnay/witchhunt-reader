#pragma once

#include <cstddef>
#include <cstdint>

#include "EpdFontData.h"

class BuildArena;
class ShapingFace;

/// What a provider that renders glyphs needs only for one its font does not hold yet (a TrueType family's scratch
/// block, and in SD mode its page cache), made for the first such lookup rather than held while nothing misses: where
/// that memory may come from, and whether it could be had. A built-in font's group ring (FontDecompressor) is taken
/// from the same lent region, for one group's read.
namespace glyph_miss {

namespace detail {
inline BuildArena* arena = nullptr;
inline BuildArena* (*lend)(size_t bytes) = nullptr;
inline uint32_t starved = 0;
inline uint32_t drawn = 0;
}  // namespace detail

/// The region lent to the misses (Scope), or nullptr: they use the heap.
inline BuildArena* arena() { return detail::arena; }

/// The region a TrueType miss that needs `bytes` draws in: the one lent (Scope), else one LendScope's lender lends now,
/// for the rest of the scope (asked once, lent or not; it may leave a miss the heap has room for to the heap), else
/// nullptr: the heap. Only a miss's scratch block asks: lending is worth it for that, not for a built-in font's ring.
inline BuildArena* lendingArena(const size_t bytes) {
  if (!detail::arena && detail::lend) {
    BuildArena* (*const lend)(size_t) = detail::lend;
    detail::lend = nullptr;
    detail::arena = lend(bytes);
  }
  return detail::arena;
}

/// The lender gives `region` back before its scope ends: no miss may draw in it any more.
inline void regionReturned(const BuildArena* region) {
  if (detail::arena == region) detail::arena = nullptr;
}

/// Lookups answered with nothing because that memory could not be had, not because the font lacks the glyph: a
/// layout made while the count moved measured such glyphs as missing, and a page drawn while it moved has gaps.
inline uint32_t starvedCount() { return detail::starved; }
inline void noteStarved() { ++detail::starved; }

/// Glyphs drawn that the font did not hold yet: a pass during which this moved paid for their memory.
inline uint32_t drawnCount() { return detail::drawn; }
inline void noteDrawn() { ++detail::drawn; }

/// Lends `lent` to the misses for the scope, nullptr none, and tells whether one went without memory meanwhile. A miss
/// takes a block from the arena and gives it back before its lookup returns, so the owner's blocks stay as they are;
/// the arena must outlive the scope. Nests.
class Scope {
 public:
  explicit Scope(BuildArena* lent) : previous_(detail::arena), starvedBefore_(detail::starved) { detail::arena = lent; }
  ~Scope() { detail::arena = previous_; }
  Scope(const Scope&) = delete;
  Scope& operator=(const Scope&) = delete;
  bool starved() const { return detail::starved != starvedBefore_; }

 private:
  BuildArena* previous_ = nullptr;
  uint32_t starvedBefore_ = 0;
};

/// For the scope, a TrueType miss that finds no region lent may have `lend` lend one (lendingArena()), which stays the
/// misses' until its lender gives it back (regionReturned()) or the scope ends. nullptr: none. Nests.
class LendScope {
 public:
  explicit LendScope(BuildArena* (*lend)(size_t bytes)) : previousLend_(detail::lend), previousArena_(detail::arena) {
    detail::lend = lend;
  }
  ~LendScope() {
    detail::lend = previousLend_;
    detail::arena = previousArena_;
  }
  LendScope(const LendScope&) = delete;
  LendScope& operator=(const LendScope&) = delete;

 private:
  BuildArena* (*previousLend_)(size_t) = nullptr;
  BuildArena* previousArena_ = nullptr;
};

}  // namespace glyph_miss

/// Supplies what a font's own tables do not hold.
///
/// EpdFont asks it for a glyph after the interval table misses, and for pair kerning when the font
/// carries no kern tables. GfxRenderer asks it whether a glyph's bitmap is one it keeps itself, and
/// lets it prepare a run of text before measuring or drawing it. SdCardFont implements it for its
/// glyph-miss ring; a font with no tables at all (TtfFont) answers every lookup through it.
class GlyphProvider {
 public:
  virtual ~GlyphProvider() = default;

  // Only a real italic file paired with its upright face opts into per-character style fallback.
  virtual bool hasNativeItalic(uint8_t /*requested*/) const { return false; }

  /// The glyph for `codepoint`, or nullptr when the font has none. The record must stay valid at
  /// least until the next missGlyph() call on ANY provider of the same font: SdCardFont's styles
  /// share one miss ring. Callers consume the record (and its bitmap) before the next lookup.
  virtual const EpdGlyph* missGlyph(uint32_t codepoint) = 0;

  /// Whether missGlyph() would have a glyph for `codepoint`: for layout, which asks it of every character outside ASCII
  /// (BackupFont), so a provider that reads or renders glyphs answers from its tables. One whose tables are not in
  /// memory just now says yes: it cannot tell, and "no" would take the character away from the font.
  virtual bool hasGlyph(uint32_t codepoint) { return missGlyph(codepoint) != nullptr; }

  /// True when `glyph` is a record whose bitmap this provider keeps itself. `bitmap` then receives
  /// that bitmap, which is nullptr for a glyph with no pixels. False means the bitmap is at
  /// EpdFontData::bitmap + dataOffset as for any other glyph.
  virtual bool ownsBitmap(const EpdGlyph* glyph, const uint8_t*& bitmap) const {
    (void)glyph;
    (void)bitmap;
    return false;
  }

  /// Pair kerning in 4.4 fixed-point pixels. Asked only when the font carries no kern tables.
  virtual int8_t kerning(uint32_t leftCp, uint32_t rightCp) {
    (void)leftCp;
    (void)rightCp;
    return 0;
  }

  /// `utf8Text` is about to be measured or drawn in this provider's style: a provider that renders glyphs
  /// can prepare the ones it lacks in one batch. Lookups must still work for anything it skipped.
  virtual void prefetch(const char* utf8Text) { (void)utf8Text; }

  /// The renderer starts measuring or drawing the string `utf8Text`: the lookups that follow are its glyphs. Every
  /// text call of GfxRenderer says so, so a provider may settle per string where its glyphs come from. Unlike
  /// prefetch(), which a page's layout calls once for its words, this comes with every string drawn.
  virtual void beginText(const char* utf8Text) { (void)utf8Text; }

  /// True when this provider draws the keys of glyph_key (GlyphKey.h): a key from 0x110000 names a glyph by its ID.
  /// Anything else must not be asked for one.
  virtual bool drawsGlyphKeys() const { return false; }

  /// True when the font draws Arabic UI text in its contextual presentation forms (BidiUtils::arabicUiForms): the
  /// built-in UI faces, which carry the forms (FallbackFaceProvider). GfxRenderer then forms a string before it
  /// measures, fits or draws it; any other font is given the letters as they are.
  virtual bool formsArabic() const { return false; }

  /// The glyph-ID prefetch: prepare the glyphs `glyphs[0..count)` it lacks in one batch, as prefetch() does for text.
  /// Lookups must still work for anything it skipped.
  virtual void prefetchGlyphs(const uint16_t* glyphs, size_t count) {
    (void)glyphs;
    (void)count;
  }

  /// The shaping face of the file that draws this provider's style (a TrueType font's tables, shaped in place), and
  /// in `ppem26_6` the pixels per em (26.6) its glyphs are drawn at. nullptr for a provider with no such tables, and
  /// for one that has them but could not make the face for want of memory: that one also sets `*refused` (when
  /// `refused` is not null), and leaves it as it is otherwise, so a caller can tell a refusal from a font that cannot
  /// shape.
  virtual ShapingFace* shapingFace(uint32_t* ppem26_6, bool* refused) {
    (void)ppem26_6;
    (void)refused;
    return nullptr;
  }

  /// Whether this provider's shaping face is made now (shapingFace() would hand out one it holds): asked without
  /// making it, so a caller can tell a face it made from one a section build holds.
  virtual bool holdsShapingFace() const { return false; }

  /// The TrueType face behind this provider that draws `probe` (a script's probe letter: indic::ScriptInfo::probe,
  /// myanmar::kProbe) in the string begun last (beginText()), when its provider draws glyph keys: the face UI text in
  /// that script can be shaped over (its provider's shapingFace()). This provider then serves that face's glyphs by
  /// key (glyph_key) through missGlyph(), as it serves its characters. nullptr when no such face would draw `probe`:
  /// the script is drawn as its characters. Renders nothing; the face's cmap is the caller's to ask.
  virtual const EpdFontData* shapingSource(uint32_t probe) {
    (void)probe;
    return nullptr;
  }
};
