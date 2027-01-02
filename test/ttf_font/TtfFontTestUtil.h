#pragma once

#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <vector>

#include "FontBytes.h"
#include "TtfFace.h"
#include "TtfFamily.h"
#include "TtfFont.h"
#include "TtfRasterizer.h"
#include "TtfStemFit.h"

/// The bytes the test program's news hold now (TtfFontTest.cpp replaces operator new and delete to count them).
extern size_t heapBytesHeld;
/// The most they held since a test last set it.
extern size_t heapBytesPeak;
/// The next nothrow new of one object of exactly this many bytes fails, once (0: none); TtfFontTest.cpp's.
extern size_t refuseNextObjectBytes;

namespace ttf_test {

/// A font file read through ttf::FileSource, as the SD card serves it, with an I/O error on demand. Every read's
/// offset is kept, so a test can see which way the reads went.
struct MemoryFile {
  std::vector<uint8_t> bytes;
  bool failReads = false;
  /// Reads that do not lie inside [readsFrom, readsTo) fail as well.
  uint32_t readsFrom = 0;
  uint32_t readsTo = UINT32_MAX;
  uint32_t reads = 0;
  uint32_t stamp = 0x57A3;  ///< what the card says of the file: FileSource::stamp
  std::vector<uint32_t> offsets;

  ttf::FileSource source() { return {static_cast<uint32_t>(bytes.size()), &MemoryFile::read, this, stamp}; }

  static bool read(void* ctx, const uint32_t offset, void* dst, const uint32_t len) {
    auto* file = static_cast<MemoryFile*>(ctx);
    ++file->reads;
    file->offsets.push_back(offset);
    if (file->failReads || offset > file->bytes.size() || len > file->bytes.size() - offset) return false;
    if (offset < file->readsFrom || uint64_t{offset} + len > file->readsTo) return false;
    std::memcpy(dst, file->bytes.data() + offset, len);
    return true;
  }
};

/// What the rasterizer draws for `cp` at `points`, straight from the file: what a stored glyph must equal.
struct Reference {
  EpdGlyph metrics{};
  std::vector<uint8_t> bitmap;
};

/// The stem fitter's reference values as TtfFont measures them for a style and a script (TtfFontSet::fitReferences):
/// Default, the OS/2 lines, then the face's 'o', emboldened when `bold` and at the Font Weight; a shaped script, its
/// own characters (Rasterizer::measureScript). Loads them into `rasterizer`: call before loading the glyph.
inline ttf::StemFitReferences fitReferencesOf(ttf::Rasterizer& rasterizer, FontBytes& bytes, const ttf::Face& face,
                                              const uint32_t ppem, const bool bold,
                                              const ttf::FitScript script = ttf::FitScript::Default,
                                              const uint8_t weight = 0) {
  const ttf::Strength strength = ttf::drawnStrength(ppem, bold, weight);
  if (script != ttf::FitScript::Default) {
    ttf::StemFitReferences references;
    EXPECT_EQ(ttf::Status::Ok, rasterizer.measureScript(bytes, face, ppem, strength, script, &references));
    return references;
  }
  ttf::StemFitReferences references = ttf::stemFitLines(face, ppem, strength.y);
  const uint16_t o = ttf::glyphIndex(bytes, face, 'o');
  EpdGlyph metrics{};
  if (o != 0 && rasterizer.load(bytes, face, o, ppem, &metrics) == ttf::Status::Ok) {
    if (!strength.any() || rasterizer.embolden(strength, &metrics) == ttf::Status::Ok) {
      rasterizer.measureStemFit(&references);
    }
  }
  return references;
}

/// What the rasterizer draws for a glyph at a pixels-per-em (26.6), emboldened at the engine's strength when `bold`,
/// then fitted as TtfFont fits it: a code point's glyph with its block's script's references, a glyph key's
/// (`byGlyph`: `id` is a glyph ID) with the face's shaped script's. A face whose script has no rules draws it unfitted.
/// `weight`: at that Font Weight step too, which leaves the advance alone when `kept`.
inline Reference drawnGlyph(const std::vector<uint8_t>& file, const bool byGlyph, const uint32_t id,
                            const uint32_t ppem, const bool bold, const uint8_t weight = 0, const bool kept = false) {
  FontBytes bytes(file.data(), static_cast<uint32_t>(file.size()));
  ttf::Face face;
  EXPECT_EQ(ttf::FaceStatus::Ok, ttf::parseFace(bytes, &face));
  ttf::Rasterizer rasterizer;
  EXPECT_TRUE(rasterizer.allocate(
      ttf::planScratch(face, static_cast<uint32_t>(TtfFont::kMaxNativePx) << 6, bold, false, false, weight)));
  const ttf::FitScript script = byGlyph ? ttf::FitScript::Shaped : ttf::fitScriptOf(id);
  const ttf::StemFitReferences references = fitReferencesOf(rasterizer, bytes, face, ppem, bold, script, weight);
  const uint16_t gid = byGlyph ? static_cast<uint16_t>(id) : ttf::glyphIndex(bytes, face, id);
  Reference ref;
  EXPECT_EQ(ttf::Status::Ok, rasterizer.load(bytes, face, gid, ppem, &ref.metrics));
  const ttf::Strength strength = ttf::drawnStrength(ppem, bold, weight, kept);
  if (strength.any()) {
    EXPECT_EQ(ttf::Status::Ok, rasterizer.embolden(strength, &ref.metrics));
  }
  if (references.fits) {
    EXPECT_EQ(ttf::Status::Ok, rasterizer.fit(references, !face.italic, &ref.metrics));
  }
  EXPECT_EQ(ttf::Status::Ok, rasterizer.rasterize(rasterizer.output()));
  ref.bitmap.assign(rasterizer.output(), rasterizer.output() + ref.metrics.dataLength);
  return ref;
}

/// What a stored glyph of `cp` must equal, at a pixels-per-em (26.6) or at a size in points.
inline Reference referenceAt(const std::vector<uint8_t>& file, const uint32_t cp, const uint32_t ppem) {
  return drawnGlyph(file, false, cp, ppem, false);
}

inline Reference reference(const std::vector<uint8_t>& file, const uint32_t cp, const uint8_t points) {
  return referenceAt(file, cp, ttf::ppemFromPoints(points));
}

/// What a glyph of a synthetic bold style must equal: emboldened, then fitted.
inline Reference emboldenedAt(const std::vector<uint8_t>& file, const uint32_t cp, const uint32_t ppem) {
  return drawnGlyph(file, false, cp, ppem, true);
}

/// What a glyph key (a shaped run's glyph) must draw, emboldened when `bold`.
inline Reference glyphReferenceAt(const std::vector<uint8_t>& file, const uint16_t gid, const uint32_t ppem,
                                  const bool bold = false) {
  return drawnGlyph(file, true, gid, ppem, bold);
}

constexpr uint32_t px(const uint32_t pixels) { return pixels << 6; }

/// A glyph's bitmap, wherever TtfFont keeps it: the ring, or the store's log.
inline std::vector<uint8_t> bitmapOf(const TtfFont& font, const uint8_t style, const EpdGlyph* glyph) {
  const uint8_t* bitmap = nullptr;
  if (!font.ownsBitmap(glyph, bitmap)) bitmap = font.font(style)->data->bitmap + glyph->dataOffset;
  return bitmap ? std::vector<uint8_t>(bitmap, bitmap + glyph->dataLength) : std::vector<uint8_t>{};
}

inline void expectDrawnAs(const Reference& ref, const TtfFont& font, const uint8_t style, const EpdGlyph* glyph) {
  ASSERT_NE(nullptr, glyph);
  EXPECT_EQ(ref.metrics.width, glyph->width);
  EXPECT_EQ(ref.metrics.height, glyph->height);
  EXPECT_EQ(ref.metrics.left, glyph->left);
  EXPECT_EQ(ref.metrics.top, glyph->top);
  EXPECT_EQ(ref.metrics.advanceX, glyph->advanceX);
  EXPECT_EQ(ref.bitmap, bitmapOf(font, style, glyph));
}

}  // namespace ttf_test
