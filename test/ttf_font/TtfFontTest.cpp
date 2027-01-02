// TtfFont: a TrueType family installed into the glyph store, its glyphs rendered once and then read from flash; and
// TtfFontSet, families installed together into one store.
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <utility>
#include <vector>

#include "BuildArena.h"
#include "EpdFontFamily.h"
#include "GlyphProvider.h"
#include "MovingNorFlash.h"
#include "SimNorFlash.h"
#include "TtfBuilder.h"
#include "TtfFont.h"
#include "TtfFontTestUtil.h"
#include "TtfLayoutBuilder.h"
#include "TtfTestUtil.h"
#include "Utf8.h"

using namespace ttf_test;

// The bytes the program's news hold now: what a loaded family keeps is the difference across its load. Declared in
// TtfFontTestUtil.h, for the other test files of this program.
size_t heapBytesHeld = 0;
size_t heapBytesPeak = 0;
// The next nothrow new of one object of exactly this many bytes fails, once: an SD-mode plan's or read's page cache
// (ttf::CffBlock::planBytes(), readBytes()), or a shaping face, on a heap without room for it at that moment. Declared
// in TtfFontTestUtil.h as well.
size_t refuseNextObjectBytes = 0;

namespace {
// A nothrow array new of exactly this many bytes fails, as the scratch block's does on a heap without room for it.
size_t refuseArrayBytes = 0;

// A block with its size in front of it (malloc and free underneath, which the sanitizers pair as they pair any other).
constexpr size_t kSizeHeader = alignof(std::max_align_t);
void* holdBytes(const size_t size) noexcept {
  auto* const block = static_cast<unsigned char*>(std::malloc(kSizeHeader + size));
  if (!block) return nullptr;
  std::memcpy(block, &size, sizeof size);
  heapBytesHeld += size;
  if (heapBytesHeld > heapBytesPeak) heapBytesPeak = heapBytesHeld;
  return block + kSizeHeader;
}
void freeBytes(void* p) noexcept {
  if (!p) return;
  auto* const block = static_cast<unsigned char*>(p) - kSizeHeader;
  size_t size = 0;
  std::memcpy(&size, block, sizeof size);
  heapBytesHeld -= size;
  std::free(block);
}
}  // namespace

// The test program's new and delete, so a test can refuse an array new and count what the heap holds.
void* operator new(const size_t size) {
  if (void* p = holdBytes(size)) return p;
  throw std::bad_alloc();
}
void* operator new(const size_t size, const std::nothrow_t&) noexcept {
  if (refuseNextObjectBytes != 0 && size == refuseNextObjectBytes) {
    refuseNextObjectBytes = 0;
    return nullptr;
  }
  return holdBytes(size);
}
void* operator new[](const size_t size) {
  if (void* p = holdBytes(size)) return p;
  throw std::bad_alloc();
}
void* operator new[](const size_t size, const std::nothrow_t&) noexcept {
  if (refuseArrayBytes != 0 && size == refuseArrayBytes) return nullptr;
  return holdBytes(size);
}
void operator delete(void* p) noexcept { freeBytes(p); }
void operator delete(void* p, size_t) noexcept { freeBytes(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { freeBytes(p); }
void operator delete[](void* p) noexcept { freeBytes(p); }
void operator delete[](void* p, size_t) noexcept { freeBytes(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { freeBytes(p); }

namespace {

constexpr uint32_t kFlashBytes = 3538944 - 65536;  // the X3's font area: spiffs below the language slot
constexpr uint8_t kRegular = 0;
constexpr uint8_t kBold = 1;
constexpr uint8_t kItalic = 2;
constexpr uint8_t kBoldItalic = 3;
constexpr uint8_t kIdentityA[glyphstore::kIdentityBytes] = {'f', 'a', 'm', 'i', 'l', 'y', '-', 'A'};
constexpr uint8_t kIdentityB[glyphstore::kIdentityBytes] = {'f', 'a', 'm', 'i', 'l', 'y', '-', 'B'};

Reference emboldened(const std::vector<uint8_t>& file, const uint32_t cp, const uint8_t points) {
  return emboldenedAt(file, cp, ttf::ppemFromPoints(points));
}

/// The same, slanted at the engine's shear, emboldened first when `bold`, fitted in y between: what a glyph of a
/// synthetic italic style must equal. The plan is the one a regular-only family merges.
Reference slantedAt(const std::vector<uint8_t>& file, const uint32_t cp, const uint32_t ppem, const bool bold = false) {
  FontBytes bytes(file.data(), static_cast<uint32_t>(file.size()));
  ttf::Face face;
  EXPECT_EQ(ttf::FaceStatus::Ok, ttf::parseFace(bytes, &face));
  ttf::Rasterizer rasterizer;
  EXPECT_TRUE(
      rasterizer.allocate(ttf::planScratch(face, static_cast<uint32_t>(TtfFont::kMaxNativePx) << 6, true, true)));
  const ttf::StemFitReferences references = fitReferencesOf(rasterizer, bytes, face, ppem, bold, ttf::fitScriptOf(cp));
  Reference ref;
  EXPECT_EQ(ttf::Status::Ok, rasterizer.load(bytes, face, ttf::glyphIndex(bytes, face, cp), ppem, &ref.metrics));
  if (bold) EXPECT_EQ(ttf::Status::Ok, rasterizer.embolden(ttf::emboldenStrength(ppem), &ref.metrics));
  EXPECT_EQ(ttf::Status::Ok, rasterizer.fit(references, false, &ref.metrics));
  EXPECT_EQ(ttf::Status::Ok, rasterizer.slant(&ref.metrics));
  EXPECT_EQ(ttf::Status::Ok, rasterizer.rasterize(rasterizer.output()));
  ref.bitmap.assign(rasterizer.output(), rasterizer.output() + ref.metrics.dataLength);
  return ref;
}

Reference slanted(const std::vector<uint8_t>& file, const uint32_t cp, const uint8_t points, const bool bold = false) {
  return slantedAt(file, cp, ttf::ppemFromPoints(points), bold);
}

/// What an italic style must draw for `cp`, where the slant may not fit: the first of the slanted glyph (emboldened
/// first when `bold`), the same without the slant, and the plain one, each fitted and then unfitted, that the
/// rasterizer draws with left and top inside int8. `*leaning` says whether the slant stayed.
Reference drawnAt(const std::vector<uint8_t>& file, const uint32_t cp, const uint32_t ppem, const bool bold,
                  bool* leaning) {
  FontBytes bytes(file.data(), static_cast<uint32_t>(file.size()));
  ttf::Face face;
  EXPECT_EQ(ttf::FaceStatus::Ok, ttf::parseFace(bytes, &face));
  ttf::Rasterizer rasterizer;
  EXPECT_TRUE(
      rasterizer.allocate(ttf::planScratch(face, static_cast<uint32_t>(TtfFont::kMaxNativePx) << 6, true, true)));
  const ttf::StemFitReferences references = fitReferencesOf(rasterizer, bytes, face, ppem, bold, ttf::fitScriptOf(cp));
  const uint16_t index = ttf::glyphIndex(bytes, face, cp);
  Reference ref;
  for (int attempt = 0; attempt < 6; ++attempt) {
    const bool fit = attempt % 2 == 0;
    const bool slant = attempt < 2;
    const bool embolden = bold && attempt < 4;
    ttf::Status status = rasterizer.load(bytes, face, index, ppem, &ref.metrics);
    if (status == ttf::Status::Ok && embolden) {
      status = rasterizer.embolden(ttf::emboldenStrength(ppem), &ref.metrics);
    }
    if (status == ttf::Status::Ok && fit) status = rasterizer.fit(references, !face.italic && !slant, &ref.metrics);
    if (status == ttf::Status::Ok && slant) status = rasterizer.slant(&ref.metrics);
    const bool fits = ref.metrics.left >= INT8_MIN && ref.metrics.left <= INT8_MAX && ref.metrics.top >= INT8_MIN &&
                      ref.metrics.top <= INT8_MAX;
    if (status != ttf::Status::Ok || !fits) continue;
    EXPECT_EQ(ttf::Status::Ok, rasterizer.rasterize(rasterizer.output()));
    ref.bitmap.assign(rasterizer.output(), rasterizer.output() + ref.metrics.dataLength);
    *leaning = slant;
    return ref;
  }
  ADD_FAILURE() << "U+" << std::hex << cp << " draws in no form";
  return ref;
}

int yields = 0;
int lockChecks = 0;

/// A set of one family, loaded, held as that family: what each boot of the tests below sees.
struct Loaded {
  std::unique_ptr<TtfFontSet> set;
  TtfFont* operator->() const { return set->font(0); }
  TtfFont& operator*() const { return *set->font(0); }
  bool operator==(std::nullptr_t) const { return set == nullptr; }
};

class TtfFontTest : public ::testing::Test {
 protected:
  void SetUp() override {
    files[0].bytes = readFont("SourceSerif4Caption/SourceSerif4Caption-Regular.ttf");
    files[1].bytes = readFont("SourceSerif4Caption/SourceSerif4Caption-Bold.ttf");
    files[2].bytes = readFont("SourceSerif4Caption/SourceSerif4Caption-It.ttf");
    files[3].bytes = readFont("SourceSerif4Caption/SourceSerif4Caption-BoldIt.ttf");
    yields = lockChecks = 0;
  }
  void TearDown() override {
    TtfFont::setHooks({});
    refuseArrayBytes = 0;
    refuseNextObjectBytes = 0;
    EXPECT_EQ(0u, flash.violations());
    EXPECT_EQ(0u, flash.reprograms());
  }

  /// The family over the test's flash, loaded and set to `points`: what each boot sees. Null when it fails.
  Loaded open(const uint8_t* identity = kIdentityA, const uint8_t points = 14) {
    Loaded font{std::make_unique<TtfFontSet>(flash)};
    ttf::FileSource sources[4];
    for (int s = 0; s < 4; ++s) {
      if (!files[s].bytes.empty()) sources[s] = files[s].source();
    }
    if (!font.set->load(&sources, 1, identity, [this] { ++busy; })) return {};
    if (points != 0 && !font->setBodySize(points)) return {};
    return font;
  }

  /// Draws new glyphs from `cp` on until two segments of the log are live, so a reclaim has a tail to take.
  void fillToTwoSegments(const Loaded& font, uint32_t& cp) {
    for (; cp < 0x3000 && !font->ringMode(); ++cp) {
      font->glyph(kRegular, cp);
      const TtfFontSet::Stats stats = font.set->stats();
      if (stats.segments - stats.freeSegments >= 2) break;
    }
    ASSERT_FALSE(font->ringMode());
    ASSERT_GE(font.set->stats().segments - font.set->stats().freeSegments, 2u);
  }

  /// A one-style family built in memory, so a test can give a glyph any outline.
  void useBuiltFont(const Font& font) {
    files[0].bytes = buildFont(font);
    for (int s = 1; s < 4; ++s) files[s].bytes.clear();
  }

  SimNorFlash flash{kFlashBytes};
  MemoryFile files[4];
  int busy = 0;
};

}  // namespace

TEST_F(TtfFontTest, TheFirstLoadInstallsTheFamilyAndTheNextReusesIt) {
  ASSERT_NE(nullptr, open());
  EXPECT_EQ(1, busy);
  const uint32_t erases = flash.totalSectorErases();
  const auto again = open();
  ASSERT_NE(nullptr, again);
  EXPECT_EQ(1, busy);  // not installed twice
  EXPECT_EQ(erases, flash.totalSectorErases());
  EXPECT_NE(nullptr, again->font(kBold));
}

TEST_F(TtfFontTest, AnotherFamilyIsInstalledOverTheStore) {
  ASSERT_NE(nullptr, open(kIdentityA));
  ASSERT_NE(nullptr, open(kIdentityB));
  EXPECT_EQ(2, busy);
}

TEST_F(TtfFontTest, AStoreThatNoLongerMapsIsInstalledAgain) {
  ASSERT_NE(nullptr, open());
  flash.setFreePages(20);  // a firmware update left fewer mapping pages than the install planned for
  const auto font = open();
  ASSERT_NE(nullptr, font);
  EXPECT_EQ(2, busy);
  expectDrawnAs(reference(files[kRegular].bytes, 'A', 14), *font, kRegular, font->glyph(kRegular, 'A'));
}

TEST_F(TtfFontTest, AStyleThatNoLongerMapsIsInstalledAgain) {
  ASSERT_NE(nullptr, open());
  // Fewer mapping pages than the install planned for, but enough for the index and log regions: open() succeeds
  // and only a style's own mapping fails.
  flash.setFreePages(26);
  const auto font = open();
  ASSERT_NE(nullptr, font);
  EXPECT_EQ(2, busy);
  EXPECT_NE(nullptr, font->font(kBold));
  expectDrawnAs(reference(files[kRegular].bytes, 'A', 14), *font, kRegular, font->glyph(kRegular, 'A'));
  expectDrawnAs(reference(files[kBold].bytes, 'A', 14), *font, kBold, font->glyph(kBold, 'A'));
}

namespace {

uint32_t gReservedPages = 0;
uint32_t reservedPages() { return gReservedPages; }

}  // namespace

// The pages a book's hyphenation trie needs beside the open store (TtfFont::Hooks::reservedMapPages): a store
// installed without them is installed again with a log that leaves them, once.
TEST_F(TtfFontTest, AStoreThatLeavesTooFewPagesForATrieIsInstalledAgainOnce) {
  // The regular style's 4 pages, an index, a pair page and 2 spare leave 8 of 16 to the log.
  flash.setFreePages(16);
  ASSERT_NE(nullptr, open());
  ASSERT_EQ(8u, open().set->stats().segments);
  EXPECT_EQ(1, busy);

  gReservedPages = 4;  // German's trie
  TtfFont::Hooks hooks{};
  hooks.reservedMapPages = &reservedPages;
  TtfFont::setHooks(hooks);
  {
    const auto font = open();  // one set at a time holds the store's mappings, as on the device
    ASSERT_NE(nullptr, font);
    EXPECT_EQ(2, busy);
    EXPECT_EQ(4u, font.set->stats().segments);
    expectDrawnAs(reference(files[kRegular].bytes, 'A', 14), *font, kRegular, font->glyph(kRegular, 'A'));
  }
  EXPECT_NE(nullptr, open());
  EXPECT_EQ(2, busy) << "a store that leaves the pages is kept";

  gReservedPages = 2;  // a smaller trie: the store leaves more than it needs, and stays
  EXPECT_NE(nullptr, open());
  EXPECT_EQ(2, busy);
}

// Pages the log cannot spare are not reserved, and a store installed without them is not installed again at every
// load for them.
TEST_F(TtfFontTest, ReservedPagesTheLogCannotSpareInstallNothingAgain) {
  flash.setFreePages(13);  // a five-page log: 4 reserved would leave it 1
  gReservedPages = 4;
  TtfFont::Hooks hooks{};
  hooks.reservedMapPages = &reservedPages;
  TtfFont::setHooks(hooks);
  {
    const auto font = open();
    ASSERT_NE(nullptr, font);
    EXPECT_EQ(5u, font.set->stats().segments);
  }
  EXPECT_NE(nullptr, open());
  EXPECT_NE(nullptr, open());
  EXPECT_EQ(1, busy);
}

TEST_F(TtfFontTest, AFamilyWithoutARegularStyleIsRefused) {
  files[0].bytes.clear();
  EXPECT_EQ(nullptr, open());
  EXPECT_EQ(0u, flash.totalSectorErases());
}

TEST_F(TtfFontTest, AFamilyTooLargeForThePartitionIsRefusedBeforeAnyErase) {
  // 12 pages: the family's tables alone take 9 of them, and a header, an index, a pair page and a 4-page log 7 more.
  SimNorFlash small{768 * 1024};
  TtfFontSet set(small);
  ttf::FileSource sources[4];
  for (int s = 0; s < 4; ++s) sources[s] = files[s].source();
  EXPECT_FALSE(set.load(&sources, 1, kIdentityA, [this] { ++busy; }));
  EXPECT_EQ(0, busy);
  EXPECT_EQ(0u, small.totalSectorErases());
}

TEST_F(TtfFontTest, AStyleTheEngineCannotReadIsLeftOut) {
  files[kItalic].bytes.assign(5000, 0x41);  // the file changed after discovery: not a font any more
  const auto font = open();
  ASSERT_NE(nullptr, font);
  EXPECT_EQ(nullptr, font->font(kItalic));
  EXPECT_NE(nullptr, font->font(kBold));
}

TEST_F(TtfFontTest, StoredGlyphsAreWhatTheRasterizerDraws) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  for (const uint32_t cp : {uint32_t{'A'}, uint32_t{'g'}, uint32_t{'W'}, uint32_t{0xE9}, uint32_t{' '}}) {
    expectDrawnAs(reference(files[kRegular].bytes, cp, 14), *font, kRegular, font->glyph(kRegular, cp));
    expectDrawnAs(reference(files[kBold].bytes, cp, 14), *font, kBold, font->glyph(kBold, cp));
  }
}

TEST_F(TtfFontTest, AGlyphIsRenderedOnceAndThenReadFromTheStore) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  const EpdGlyph* first = font->glyph(kRegular, 'A');
  const uint32_t writes = flash.programCalls();
  const EpdGlyph* second = font->glyph(kRegular, 'A');
  EXPECT_EQ(first, second);  // the record in the log, in place
  EXPECT_EQ(1u, font->renders());
  EXPECT_EQ(1u, font->storeHits());
  EXPECT_EQ(writes, flash.programCalls());
  EXPECT_FALSE(font->ringMode());
}

TEST_F(TtfFontTest, StoredGlyphsSurviveTheNextBoot) {
  {
    const auto font = open();
    ASSERT_NE(nullptr, font);
    ASSERT_NE(nullptr, font->glyph(kBold, 'Q'));
  }
  const auto font = open();
  ASSERT_NE(nullptr, font);
  expectDrawnAs(reference(files[kBold].bytes, 'Q', 14), *font, kBold, font->glyph(kBold, 'Q'));
  EXPECT_EQ(0u, font->renders());
  EXPECT_EQ(1u, font->storeHits());
}

TEST_F(TtfFontTest, ACodepointTheFontLacksIsAskedOnlyOnce) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  EXPECT_EQ(nullptr, font->glyph(kRegular, 0x4E2D));  // Source Serif 4 Caption has no CJK
  const uint32_t writes = flash.programCalls();
  EXPECT_EQ(nullptr, font->glyph(kRegular, 0x4E2D));
  EXPECT_EQ(writes, flash.programCalls());  // the "missing" slot answered
}

TEST_F(TtfFontTest, ItsMapAnswersWhatItCoversWithoutRenderingOrWriting) {
  // What the UI asks of a loaded set's families to pick the one with CJK (SdCardFontManager::lendUiFont).
  const auto font = open();
  ASSERT_NE(nullptr, font);
  const uint32_t writes = flash.programCalls();
  const uint32_t renders = font->renders();
  EXPECT_TRUE(font->mapsCodepoint('A'));
  EXPECT_FALSE(font->mapsCodepoint(0x4E00));
  EXPECT_FALSE(font->mapsCodepoint(0x3042));
  EXPECT_EQ(writes, flash.programCalls());
  EXPECT_EQ(renders, font->renders());
}

TEST_F(TtfFontTest, DefaultIgnorableCodepointsHaveNoAdvanceAndNoInk) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  const uint32_t writes = flash.programCalls();
  const EpdGlyph* zwsp = font->glyph(kRegular, 0x200B);
  ASSERT_NE(nullptr, zwsp);
  EXPECT_EQ(0, zwsp->advanceX);
  EXPECT_EQ(0, zwsp->width);
  EXPECT_EQ(0, zwsp->height);
  const uint8_t* bitmap = &kIdentityA[0];
  EXPECT_TRUE(font->ownsBitmap(zwsp, bitmap));
  EXPECT_EQ(nullptr, bitmap);
  EXPECT_EQ(writes, flash.programCalls());  // nothing stored for it
}

TEST_F(TtfFontTest, EachBodySizeHasItsOwnGlyphs) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  const EpdGlyph* at14 = font->glyph(kRegular, 'M');
  ASSERT_TRUE(font->setBodySize(20));
  expectDrawnAs(reference(files[kRegular].bytes, 'M', 20), *font, kRegular, font->glyph(kRegular, 'M'));
  ASSERT_TRUE(font->setBodySize(14));
  EXPECT_EQ(at14, font->glyph(kRegular, 'M'));  // still stored under its own size
  EXPECT_EQ(2u, font->renders());
}

TEST_F(TtfFontTest, TheSmallestReaderSizeIsDrawnNatively) {
  const auto font = open(kIdentityA, 8);
  ASSERT_NE(nullptr, font);
  for (const uint32_t cp : {uint32_t{'a'}, uint32_t{'W'}, uint32_t{0xE9}}) {
    expectDrawnAs(reference(files[kRegular].bytes, cp, 8), *font, kRegular, font->glyph(kRegular, cp));
  }
}

TEST_F(TtfFontTest, TheLineMetricsAreTheFacesAtTheBodySize) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  FontBytes bytes(files[kRegular].bytes.data(), static_cast<uint32_t>(files[kRegular].bytes.size()));
  ttf::Face face;
  ASSERT_EQ(ttf::FaceStatus::Ok, ttf::parseFace(bytes, &face));
  const ttf::LineMetrics expected = ttf::lineMetrics(face, ttf::ppemFromPoints(14));
  const EpdFontData* data = font->font(kRegular)->data;
  EXPECT_EQ(expected.advanceY, data->advanceY);
  EXPECT_EQ(expected.ascender, data->ascender);
  EXPECT_EQ(expected.descender, data->descender);
  EXPECT_TRUE(data->is2Bit);
  EXPECT_EQ(0u, data->intervalCount);  // every lookup goes to the provider
  EXPECT_NE(nullptr, data->provider);
}

TEST_F(TtfFontTest, SizesOutsideTheReaderRangeAreRefused) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  EXPECT_FALSE(font->setBodySize(0));
  EXPECT_FALSE(font->setBodySize(TtfFont::kMaxPointSize + 1));
  EXPECT_EQ(14, font->bodySize());  // unchanged
  EXPECT_TRUE(font->setBodySize(TtfFont::kMaxPointSize));
}

TEST_F(TtfFontTest, AFaceWhoseLineHeightDoesNotFitIsRefused) {
  Font built;
  built.ascender = 5000;  // a 282 px line at the largest size
  built.glyphs.resize(2);
  built.glyphs[0].contours = {rect(0, 0, 400, 600)};
  built.glyphs[1].contours = {rect(50, 0, 450, 700)};
  built.cmap = {{'A', 1}};
  useBuiltFont(built);
  const auto font = open(kIdentityA, 0);
  ASSERT_NE(nullptr, font);
  EXPECT_TRUE(font->setBodySize(10));
  EXPECT_FALSE(font->setBodySize(TtfFont::kMaxPointSize));
  EXPECT_EQ(10, font->bodySize());
}

TEST_F(TtfFontTest, AWriteFailureSwitchesToTheRingWithTheSameGlyphs) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  ASSERT_NE(nullptr, font->glyph(kRegular, 'A'));  // stored before the failure
  flash.failNextProgram();
  const EpdGlyph* b = font->glyph(kRegular, 'B');
  EXPECT_TRUE(font->ringMode());
  expectDrawnAs(reference(files[kRegular].bytes, 'B', 14), *font, kRegular, b);
  const uint8_t* bitmap = nullptr;
  EXPECT_TRUE(font->ownsBitmap(b, bitmap));
  // Stored glyphs are still read from the store; new ones are drawn without a write.
  const uint32_t writes = flash.programCalls();
  EXPECT_FALSE(font->ownsBitmap(font->glyph(kRegular, 'A'), bitmap));
  expectDrawnAs(reference(files[kRegular].bytes, 'C', 14), *font, kRegular, font->glyph(kRegular, 'C'));
  EXPECT_EQ(writes, flash.programCalls());
}

TEST_F(TtfFontTest, RingRecordsStayValidForTheNextSevenLookups) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  flash.failNextProgram();
  const std::string letters = "BCDEFGHI";
  std::vector<const EpdGlyph*> glyphs;
  for (const char c : letters) glyphs.push_back(font->glyph(kRegular, static_cast<uint8_t>(c)));
  ASSERT_TRUE(font->ringMode());
  for (size_t i = 0; i < letters.size(); ++i) {
    expectDrawnAs(reference(files[kRegular].bytes, static_cast<uint8_t>(letters[i]), 14), *font, kRegular, glyphs[i]);
  }
}

TEST_F(TtfFontTest, AWipeAtTheNextBookOpenEndsTheRing) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  ASSERT_NE(nullptr, font->glyph(kRegular, 'A'));
  flash.failNextProgram();
  ASSERT_NE(nullptr, font->glyph(kRegular, 'B'));
  ASSERT_TRUE(font->ringMode());
  busy = 0;
  EXPECT_TRUE(font.set->wipeIfPending([this] { ++busy; }));
  EXPECT_EQ(1, busy);
  EXPECT_FALSE(font->ringMode());
  EXPECT_FALSE(font.set->wipeIfPending());  // nothing pending now
  const uint32_t renders = font->renders();
  const EpdGlyph* a = font->glyph(kRegular, 'A');  // the wipe emptied the store: rendered and stored again
  EXPECT_EQ(renders + 1, font->renders());
  const uint8_t* bitmap = nullptr;
  EXPECT_FALSE(font->ownsBitmap(a, bitmap));
  expectDrawnAs(reference(files[kRegular].bytes, 'A', 14), *font, kRegular, a);
}

TEST_F(TtfFontTest, AStoreMarkedFullActsAsAFullOneAndIsCounted) {
  // CMD:TTF:FULL: what a filled store does, at any size, without filling it. It stops writes and asks for room; nothing
  // is wiped.
  flash.setFreePages(12);  // the smallest log the planner makes, 4 pages, beside the regular style's 4
  const TtfFontSet::StoreEvents before = TtfFontSet::storeEvents();
  const auto font = open(kIdentityA, TtfFont::kMaxPointSize);
  ASSERT_NE(nullptr, font);
  ASSERT_NE(nullptr, font->glyph(kRegular, 'A'));
  TtfFontSet::Stats stats = font.set->stats();
  EXPECT_EQ(1, stats.families);
  EXPECT_FALSE(stats.ringMode);
  EXPECT_FALSE(stats.wipePending);
  EXPECT_GT(stats.logUsed, 0u);
  EXPECT_GT(stats.logSize, stats.logUsed);
  EXPECT_EQ(1u, stats.renders);
  uint32_t cp = 0x21;
  fillToTwoSegments(font, cp);
  ASSERT_TRUE(font.set->markFull());
  stats = font.set->stats();
  EXPECT_TRUE(stats.ringMode);
  EXPECT_FALSE(stats.wipePending);  // a full store is not wiped: it makes room
  EXPECT_EQ(before.fills + 1, TtfFontSet::storeEvents().fills);
  expectDrawnAs(reference(files[kRegular].bytes, 'B', TtfFont::kMaxPointSize), *font, kRegular,
                font->glyph(kRegular, 'B'));
  EXPECT_TRUE(font->ringMode());  // drawn, not stored
  EXPECT_TRUE(font.set->needsOpenRoom());
  ASSERT_TRUE(font.set->makeRoom(FlashGlyphStore::Budget::Open));
  EXPECT_FALSE(font.set->needsOpenRoom());
  EXPECT_FALSE(font->ringMode());
  EXPECT_EQ(before.rooms + 1, TtfFontSet::storeEvents().rooms);
  EXPECT_EQ(before.wipes, TtfFontSet::storeEvents().wipes);
}

TEST_F(TtfFontTest, AFullStoreSwitchesToTheRingAndMakingRoomEndsIt) {
  flash.setFreePages(12);  // the smallest log the planner makes, 4 pages, beside the regular style's 4
  const auto font = open(kIdentityA, TtfFont::kMaxPointSize);
  ASSERT_NE(nullptr, font);
  uint32_t cp = 0x21;
  for (; cp < 0x3000 && !font->ringMode(); ++cp) font->glyph(kRegular, cp);
  ASSERT_TRUE(font->ringMode());
  expectDrawnAs(reference(files[kRegular].bytes, 0x2026, TtfFont::kMaxPointSize), *font, kRegular,
                font->glyph(kRegular, 0x2026));
  EXPECT_FALSE(font.set->stats().wipePending);
  busy = 0;
  ASSERT_TRUE(font.set->makeRoom(FlashGlyphStore::Budget::Open, [this] { ++busy; }));
  EXPECT_EQ(1, busy);
  EXPECT_FALSE(font->ringMode());
  // Stored again from here on: the second lookup of a new glyph is a hit.
  const uint32_t renders = font->renders();
  ASSERT_NE(nullptr, font->glyph(kRegular, 'A'));
  const uint32_t rendersAfterFirst = font->renders();
  EXPECT_GE(rendersAfterFirst, renders);
  font->glyph(kRegular, 'A');
  EXPECT_EQ(rendersAfterFirst, font->renders());
}

TEST_F(TtfFontTest, MakingRoomEndsTheRing) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  ASSERT_NE(nullptr, font->glyph(kRegular, 'A'));
  ASSERT_TRUE(font.set->markFull());
  ASSERT_NE(nullptr, font->glyph(kRegular, 'B'));
  ASSERT_TRUE(font->ringMode());
  font.set->makeRoom(FlashGlyphStore::Budget::Idle);
  EXPECT_FALSE(font->ringMode());
  ASSERT_NE(nullptr, font->glyph(kRegular, 'C'));
  const uint32_t renders = font->renders();
  const uint32_t hits = font->storeHits();
  ASSERT_NE(nullptr, font->glyph(kRegular, 'C'));
  EXPECT_EQ(renders, font->renders());
  EXPECT_EQ(hits + 1, font->storeHits());
}

TEST_F(TtfFontTest, AWipeWaitsForRenderLock) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  ASSERT_NE(nullptr, font->glyph(kRegular, 'A'));
  flash.failNextProgram();
  ASSERT_NE(nullptr, font->glyph(kRegular, 'B'));
  ASSERT_TRUE(font->ringMode());
  static bool held = false;
  held = false;
  TtfFont::setHooks({[] { return held; }});
  busy = 0;
  EXPECT_FALSE(font.set->wipeIfPending([this] { ++busy; }));
  EXPECT_EQ(0, busy);
  EXPECT_TRUE(font->ringMode());  // still pending
  held = true;
  EXPECT_TRUE(font.set->wipeIfPending([this] { ++busy; }));
  EXPECT_EQ(1, busy);
  EXPECT_FALSE(font->ringMode());
}

TEST_F(TtfFontTest, MakingRoomWaitsForRenderLock) {
  flash.setFreePages(13);  // a five-page log
  const auto font = open(kIdentityA, TtfFont::kMaxPointSize);
  ASSERT_NE(nullptr, font);
  uint32_t cp = 0x21;
  fillToTwoSegments(font, cp);
  ASSERT_TRUE(font.set->markFull());
  ASSERT_NE(nullptr, font->glyph(kRegular, 'B'));
  ASSERT_TRUE(font->ringMode());
  static bool held = false;
  held = false;
  TtfFont::setHooks({[] { return held; }});
  busy = 0;
  EXPECT_FALSE(font.set->makeRoom(FlashGlyphStore::Budget::Open, [this] { ++busy; }));
  EXPECT_EQ(0, busy);
  EXPECT_TRUE(font->ringMode());
  held = true;
  EXPECT_TRUE(font.set->makeRoom(FlashGlyphStore::Budget::Open, [this] { ++busy; }));
  EXPECT_EQ(1, busy);
  EXPECT_FALSE(font->ringMode());
}

TEST_F(TtfFontTest, AnIdleStepLeavesAPendingWipeToTheNextOpen) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  ASSERT_NE(nullptr, font->glyph(kRegular, 'A'));
  flash.failNextProgram();
  ASSERT_NE(nullptr, font->glyph(kRegular, 'B'));
  ASSERT_TRUE(font->ringMode());
  ASSERT_TRUE(font.set->stats().wipePending);
  busy = 0;
  EXPECT_FALSE(font.set->makeRoom(FlashGlyphStore::Budget::Idle, [this] { ++busy; }));  // a wipe takes seconds
  EXPECT_EQ(0, busy);
  EXPECT_TRUE(font->ringMode());
  EXPECT_TRUE(font.set->stats().wipePending);
  EXPECT_FALSE(font.set->needsIdleRoom());
  EXPECT_TRUE(font.set->needsOpenRoom());
  EXPECT_TRUE(font.set->makeRoom(FlashGlyphStore::Budget::Open, [this] { ++busy; }));
  EXPECT_EQ(1, busy);
  EXPECT_FALSE(font->ringMode());
  EXPECT_FALSE(font.set->stats().wipePending);
  EXPECT_FALSE(font.set->needsOpenRoom());
}

TEST_F(TtfFontTest, MakingRoomWithoutAStoreDoesNothing) {
  TtfFontSet closed(flash);
  EXPECT_FALSE(closed.needsOpenRoom());
  EXPECT_FALSE(closed.makeRoom(FlashGlyphStore::Budget::Open));
}

TEST_F(TtfFontTest, ADrawnStoredGlyphIsCounted) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  const EpdGlyph* a = font->glyph(kRegular, 'A');
  ASSERT_NE(nullptr, a);
  ASSERT_TRUE(font.set->markFull());  // keeps the counts
  static bool counts = false;
  counts = false;
  TtfFont::Hooks hooks;
  hooks.countsDraw = [] { return counts; };
  TtfFont::setHooks(hooks);
  const uint8_t* bitmap = nullptr;
  EXPECT_FALSE(font->ownsBitmap(a, bitmap));
  EXPECT_EQ(0u, font.set->stats().drawsCounted);  // not the pass that counts
  counts = true;
  EXPECT_FALSE(font->ownsBitmap(a, bitmap));
  EXPECT_EQ(1u, font.set->stats().drawsCounted);
  // A ring glyph is not a record of the log.
  const EpdGlyph* b = font->glyph(kRegular, 'B');
  ASSERT_NE(nullptr, b);
  ASSERT_TRUE(font->ringMode());
  EXPECT_TRUE(font->ownsBitmap(b, bitmap));
  EXPECT_EQ(1u, font.set->stats().drawsCounted);
  // Without the hook every draw counts.
  TtfFont::setHooks({});
  EXPECT_FALSE(font->ownsBitmap(a, bitmap));
  EXPECT_EQ(2u, font.set->stats().drawsCounted);
}

TEST_F(TtfFontTest, UseCountsAreTakenAtTheNextMakeRoomNotInTheDraw) {
  // A five-segment log: with two live, the free ones are within one of the target, so counts are wanted.
  flash.setFreePages(13);
  const auto font = open(kIdentityA, TtfFont::kMaxPointSize);
  ASSERT_NE(nullptr, font);
  uint32_t cp = 0x21;
  // Each glyph is rendered and stored inside its draw, where a session-long block could pin a region the reader
  // released: the commit that nears a full ring takes no memory for the counts.
  fillToTwoSegments(font, cp);
  ASSERT_EQ(3u, font.set->stats().freeSegments);
  const EpdGlyph* a = font->glyph(kRegular, 'A');
  ASSERT_NE(nullptr, a);
  const uint8_t* bitmap = nullptr;
  ASSERT_FALSE(font->ownsBitmap(a, bitmap));  // a record of the log, drawn
  EXPECT_EQ(0u, font.set->stats().drawsCounted);
  EXPECT_TRUE(font.set->needsIdleRoom());  // an idle step would take them
  // The next idle step takes them, though it has no room to make.
  EXPECT_FALSE(font.set->makeRoom(FlashGlyphStore::Budget::Idle));
  EXPECT_FALSE(font.set->needsIdleRoom());
  a = font->glyph(kRegular, 'A');
  ASSERT_FALSE(font->ownsBitmap(a, bitmap));
  EXPECT_EQ(1u, font.set->stats().drawsCounted);
}

TEST_F(TtfFontTest, ASetLoadedOverAStoreNearFullCountsItsFirstDraws) {
  flash.setFreePages(13);
  {
    const auto first = open(kIdentityA, TtfFont::kMaxPointSize);
    ASSERT_NE(nullptr, first);
    uint32_t cp = 0x21;
    fillToTwoSegments(first, cp);
    ASSERT_EQ(3u, first.set->stats().freeSegments);
  }
  // The next boot opens the store near full: the load ends by keeping the counts, so they are kept when it returns.
  const auto font = open(kIdentityA, TtfFont::kMaxPointSize);
  ASSERT_NE(nullptr, font);
  const uint32_t renders = font->renders();
  const EpdGlyph* a = font->glyph(kRegular, 'A');
  ASSERT_NE(nullptr, a);
  ASSERT_EQ(renders, font->renders());  // read from the store
  const uint8_t* bitmap = nullptr;
  ASSERT_FALSE(font->ownsBitmap(a, bitmap));
  EXPECT_EQ(1u, font.set->stats().drawsCounted);
}

TEST_F(TtfFontTest, TheStatsShowTheRing) {
  flash.setFreePages(13);  // a five-page log
  const TtfFontSet::StoreEvents before = TtfFontSet::storeEvents();
  const auto font = open(kIdentityA, TtfFont::kMaxPointSize);
  ASSERT_NE(nullptr, font);
  for (const char c : {'A', 'B', 'C'}) ASSERT_NE(nullptr, font->glyph(kRegular, c));
  TtfFontSet::Stats stats = font.set->stats();
  EXPECT_GT(stats.segments, 0u);
  EXPECT_LE(stats.freeSegments, stats.segments);
  EXPECT_LT(stats.freeSegments, stats.segments);  // the head is live
  EXPECT_GE(stats.liveSlots, 3u);
  uint32_t cp = 0x21;
  fillToTwoSegments(font, cp);
  ASSERT_TRUE(font.set->markFull());
  ASSERT_TRUE(font.set->makeRoom(FlashGlyphStore::Budget::Open));
  const TtfFontSet::StoreEvents after = TtfFontSet::storeEvents();
  EXPECT_EQ(before.rooms + 1, after.rooms);
  EXPECT_GT(after.dropped, before.dropped);
}

TEST_F(TtfFontTest, ABrokenGlyphIsMarkedMissingAndNotTriedAgain) {
  Font built;
  built.glyphs.resize(3);
  built.glyphs[0].contours = {rect(0, 0, 400, 600)};
  built.glyphs[1].contours = {rect(50, 0, 450, 700)};
  built.glyphs[2].raw = {0x00, 0x01};  // one contour, then nothing: Malformed
  built.cmap = {{'A', 1}, {'B', 2}};
  useBuiltFont(built);
  const auto font = open();
  ASSERT_NE(nullptr, font);
  EXPECT_EQ(nullptr, font->glyph(kRegular, 'B'));
  const uint32_t writes = flash.programCalls();
  EXPECT_EQ(nullptr, font->glyph(kRegular, 'B'));
  EXPECT_EQ(writes, flash.programCalls());
  EXPECT_NE(nullptr, font->glyph(kRegular, 'A'));
  EXPECT_TRUE(font->slanted(kItalic));  // a one-style family: its bold and italic are synthetic (spec 7.1, 7.4)
}

TEST_F(TtfFontTest, AGlyphReachingTooFarFromThePenIsMissing) {
  Font built;
  built.glyphs.resize(3);
  built.glyphs[0].contours = {rect(0, 0, 400, 600)};
  built.glyphs[1].contours = {rect(50, 0, 450, 700)};
  built.glyphs[2].contours = {rect(0, 2900, 100, 3000)};  // 163 px above the baseline at 26 pt: past int8
  built.cmap = {{'A', 1}, {'T', 2}};
  useBuiltFont(built);
  const auto font = open(kIdentityA, TtfFont::kMaxPointSize);
  ASSERT_NE(nullptr, font);
  EXPECT_EQ(nullptr, font->glyph(kRegular, 'T'));
  const uint32_t writes = flash.programCalls();
  EXPECT_EQ(nullptr, font->glyph(kRegular, 'T'));
  EXPECT_EQ(writes, flash.programCalls());  // marked missing for good
  ASSERT_TRUE(font->setBodySize(10));       // 63 px: drawn
  EXPECT_NE(nullptr, font->glyph(kRegular, 'T'));
}

TEST_F(TtfFontTest, TextMeasuresTheSameColdWarmAndFromTheRing) {
  const char* text = "Sphinx of black quartz, judge my vow";
  int coldWidth = 0, coldHeight = 0;
  {
    const auto font = open();
    ASSERT_NE(nullptr, font);
    font->font(kRegular)->getTextDimensions(text, &coldWidth, &coldHeight);
    ASSERT_GT(coldWidth, 0);
  }
  int warmWidth = 0, warmHeight = 0;
  {
    const auto font = open();
    ASSERT_NE(nullptr, font);
    font->font(kRegular)->getTextDimensions(text, &warmWidth, &warmHeight);
    EXPECT_EQ(0u, font->renders());
  }
  int ringWidth = 0, ringHeight = 0;
  {
    const auto font = open(kIdentityB);  // a fresh store...
    ASSERT_NE(nullptr, font);
    flash.failNextProgram();  // ...that fails at its first write
    font->font(kRegular)->getTextDimensions(text, &ringWidth, &ringHeight);
    EXPECT_TRUE(font->ringMode());
  }
  EXPECT_EQ(coldWidth, warmWidth);
  EXPECT_EQ(coldHeight, warmHeight);
  EXPECT_EQ(coldWidth, ringWidth);
  EXPECT_EQ(coldHeight, ringHeight);
}

TEST_F(TtfFontTest, TheFamilyServesEpdFontFamilyStyles) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  const EpdFontFamily family(font->font(0), font->font(1), font->font(2), font->font(3));
  const EpdGlyphRef bold = family.getGlyph('W', EpdFontFamily::BOLD);
  ASSERT_TRUE(bold);
  EXPECT_EQ(reference(files[kBold].bytes, 'W', 14).metrics.advanceX, bold.advanceX);
  EXPECT_NE(family.getGlyph('W', EpdFontFamily::REGULAR).advanceX, bold.advanceX);
}

TEST_F(TtfFontTest, TheAppHooksAreCalled) {
  TtfFont::setHooks({[] {
                       ++lockChecks;
                       return true;
                     },
                     [] { ++yields; }});
  const auto font = open();
  ASSERT_NE(nullptr, font);
  EXPECT_GT(yields, 0);  // between install chunks
  EXPECT_EQ(0, lockChecks);
  ASSERT_NE(nullptr, font->glyph(kRegular, 'A'));
  EXPECT_EQ(1, lockChecks);  // a render checks the lock; a store hit does not need it
  ASSERT_NE(nullptr, font->glyph(kRegular, 'A'));
  EXPECT_EQ(1, lockChecks);
}

// --- prefetch() -------------------------------------------------------------------------------------------------

namespace {

std::string utf8(const std::vector<uint32_t>& codepoints) {
  std::string out;
  for (const uint32_t cp : codepoints) {
    if (cp < 0x80) {
      out += static_cast<char>(cp);
    } else {
      out += static_cast<char>(0xC0 | (cp >> 6));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    }
  }
  return out;
}

}  // namespace

TEST_F(TtfFontTest, PrefetchStoresATextsMissingGlyphsInBatches) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  const uint32_t writes = flash.programCalls();
  font->prefetch(kRegular, "Hello world");
  EXPECT_EQ(8u, font->renders());  // H e l o space w r d
  // One log write per batch and one slot per glyph; one glyph at a time would be two writes each.
  EXPECT_GE(flash.programCalls() - writes, 9u);
  EXPECT_LE(flash.programCalls() - writes, 10u);
  for (const char c : std::string("Hello world")) {
    expectDrawnAs(reference(files[kRegular].bytes, static_cast<uint8_t>(c), 14), *font, kRegular,
                  font->glyph(kRegular, static_cast<uint8_t>(c)));
  }
  EXPECT_EQ(8u, font->renders());  // all found in the store
}

TEST_F(TtfFontTest, PrefetchSkipsWhatIsAlreadyStored) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  font->prefetch(kRegular, "Hello world");
  const uint32_t writes = flash.programCalls();
  font->prefetch(kRegular, "Hello world, world");
  EXPECT_EQ(9u, font->renders());               // only the comma is new
  EXPECT_EQ(writes + 2, flash.programCalls());  // one batch, one slot
}

TEST_F(TtfFontTest, PrefetchRendersAtMostItsLimitAndLookupsRenderTheRest) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  std::vector<uint32_t> codepoints;
  for (uint32_t cp = 'A'; cp <= 'Z'; ++cp) codepoints.push_back(cp);
  for (uint32_t cp = 'a'; cp <= 'z'; ++cp) codepoints.push_back(cp);
  for (uint32_t cp = '0'; cp <= '9'; ++cp) codepoints.push_back(cp);
  for (uint32_t cp = 0xC0; cp <= 0xD6; ++cp) codepoints.push_back(cp);
  font->prefetch(kRegular, utf8(codepoints).c_str());
  EXPECT_EQ(TtfFontSet::kPrefetchGlyphs, font->renders());
  for (const uint32_t cp : codepoints) {
    expectDrawnAs(reference(files[kRegular].bytes, cp, 14), *font, kRegular, font->glyph(kRegular, cp));
  }
  EXPECT_EQ(codepoints.size(), font->renders());
}

TEST_F(TtfFontTest, PrefetchMarksCodepointsTheFontLacks) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  font->prefetch(kRegular, "\xE4\xB8\xAD");  // U+4E2D
  const uint32_t writes = flash.programCalls();
  EXPECT_EQ(nullptr, font->glyph(kRegular, 0x4E2D));
  EXPECT_EQ(writes, flash.programCalls());
}

TEST_F(TtfFontTest, PrefetchInRingModeWritesNothing) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  flash.failNextProgram();
  ASSERT_NE(nullptr, font->glyph(kRegular, 'A'));
  ASSERT_TRUE(font->ringMode());
  const uint32_t writes = flash.programCalls();
  const uint32_t renders = font->renders();
  font->prefetch(kRegular, "DEF");
  EXPECT_EQ(writes, flash.programCalls());
  EXPECT_EQ(renders, font->renders());  // nothing to batch for: they are drawn as they are looked up
}

TEST_F(TtfFontTest, PrefetchYieldsBetweenGlyphs) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  TtfFont::setHooks({[] {
                       ++lockChecks;
                       return true;
                     },
                     [] { ++yields; }});
  font->prefetch(kRegular, "abc");
  EXPECT_EQ(3, yields);
  EXPECT_EQ(1, lockChecks);
}

TEST_F(TtfFontTest, EpdFontFamilyPrefetchReachesTheStylesFont) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  const EpdFontFamily family(font->font(0), font->font(1), font->font(2), font->font(3));
  family.prefetch("Wolf", 1u << EpdFontFamily::BOLD);
  EXPECT_EQ(4u, font->renders());
  expectDrawnAs(reference(files[kBold].bytes, 'W', 14), *font, kBold, font->glyph(kBold, 'W'));
  EXPECT_EQ(4u, font->renders());  // prefetched
}

// --- Native sizes: headings, CSS sizes and drop caps at their own pixel size ---

namespace {

/// A native size's glyph, as the renderer asks for it: through the style's provider.
const EpdGlyph* nativeGlyph(const EpdFont* font, const uint32_t cp) {
  return font ? font->data->provider->missGlyph(cp) : nullptr;
}

}  // namespace

TEST_F(TtfFontTest, ANativeSizeIsDrawnAtItsOwnPixelSize) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  const EpdFont* fonts[4] = {};
  ASSERT_TRUE(font->nativeFonts(40, fonts));
  for (const uint8_t style : {kRegular, kBold, kItalic}) {
    ASSERT_NE(nullptr, fonts[style]);
    expectDrawnAs(referenceAt(files[style].bytes, 'M', px(40)), *font, style, nativeGlyph(fonts[style], 'M'));
  }
  // Its line metrics are the face's at 40 px.
  FontBytes bytes(files[kRegular].bytes.data(), static_cast<uint32_t>(files[kRegular].bytes.size()));
  ttf::Face face;
  ASSERT_EQ(ttf::FaceStatus::Ok, ttf::parseFace(bytes, &face));
  const ttf::LineMetrics expected = ttf::lineMetrics(face, px(40));
  EXPECT_EQ(expected.advanceY, fonts[kRegular]->data->advanceY);
  EXPECT_EQ(expected.ascender, fonts[kRegular]->data->ascender);
  EXPECT_EQ(expected.descender, fonts[kRegular]->data->descender);
}

TEST_F(TtfFontTest, ANativeSizeIsMadeOnceAndStoredApartFromTheBody) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  const EpdFont* first[4] = {};
  const EpdFont* again[4] = {};
  const EpdFont* other[4] = {};
  ASSERT_TRUE(font->nativeFonts(40, first));
  ASSERT_TRUE(font->nativeFonts(40, again));
  ASSERT_TRUE(font->nativeFonts(41, other));
  EXPECT_EQ(first[kRegular], again[kRegular]);
  EXPECT_NE(first[kRegular], other[kRegular]);
  EXPECT_EQ(2u, font->nativeSizeCount());
  const EpdGlyph* body = font->glyph(kRegular, 'M');
  const EpdGlyph* at40 = nativeGlyph(first[kRegular], 'M');
  ASSERT_NE(nullptr, at40);
  EXPECT_NE(body->width, at40->width);
  EXPECT_EQ(at40, nativeGlyph(again[kRegular], 'M'));  // read from the store the second time
  EXPECT_EQ(2u, font->renders());
}

TEST_F(TtfFontTest, NativeSizesOutsideTheRangeAreRefused) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  const EpdFont* fonts[4] = {};
  EXPECT_FALSE(font->nativeFonts(TtfFont::kMinNativePx - 1, fonts));
  EXPECT_FALSE(font->nativeFonts(TtfFont::kMaxNativePx + 1, fonts));
  EXPECT_EQ(nullptr, fonts[kRegular]);
  EXPECT_EQ(0u, font->nativeSizeCount());
}

TEST_F(TtfFontTest, TheLargestNativeSizeDrawsEveryGlyphOfTheFamily) {
  // Planned for: the output region holds each glyph, and its top fits EpdGlyphRef.
  const auto font = open();
  ASSERT_NE(nullptr, font);
  EXPECT_EQ(120, font->maxNativePx());  // all of kMaxNativePx: the tallest glyph tops 127 px only above 122 px
  const EpdFont* fonts[4] = {};
  ASSERT_TRUE(font->nativeFonts(font->maxNativePx(), fonts));
  for (const uint32_t cp : {uint32_t{'W'}, uint32_t{'@'}, uint32_t{'Q'}, uint32_t{0xC5}}) {
    for (const uint8_t style : {kRegular, kBold, kItalic}) {
      const EpdGlyph* glyph = nativeGlyph(fonts[style], cp);
      ASSERT_NE(nullptr, glyph) << std::hex << cp << " style " << int{style};
      expectDrawnAs(referenceAt(files[style].bytes, cp, px(font->maxNativePx())), *font, style, glyph);
    }
  }
}

TEST_F(TtfFontTest, TheLargestNativeSizeKeepsTheFamilysTallestGlyphInsideEpdGlyphRef) {
  // A glyph reaching 1.2 em above the baseline (stacked accents, as in Vietnamese capitals) passes int8's 127 px
  // top above 105 px: the family's native sizes stop there, and larger text is the largest of them scaled.
  Font built;
  built.glyphs.resize(2);
  built.glyphs[0].contours = {rect(0, 0, 400, 600)};
  built.glyphs[1].contours = {rect(50, 0, 450, 1200)};
  built.cmap = {{'A', 1}};
  useBuiltFont(built);
  const auto font = open();
  ASSERT_NE(nullptr, font);
  EXPECT_EQ(104, font->maxNativePx());  // 127 * 1000 / 1200, less a pixel for rounding
  const EpdFont* fonts[4] = {};
  EXPECT_FALSE(font->nativeFonts(105, fonts));
  ASSERT_TRUE(font->nativeFonts(104, fonts));
  const EpdGlyph* tall = nativeGlyph(fonts[kRegular], 'A');
  ASSERT_NE(nullptr, tall);  // drawn, not marked missing
  EXPECT_LE(tall->top, INT8_MAX);
}

TEST_F(TtfFontTest, TheRingStaysWithinItsBudgetAndGoesWithTheNativeSizes) {
  // A native size's glyphs are large (2-4 KB at the largest size); drawn through the ring, eight of them would hold
  // tens of KB until the next wipe. A record is promised only until the next miss, so the oldest go first.
  const auto font = open();
  ASSERT_NE(nullptr, font);
  const EpdFont* fonts[4] = {};
  ASSERT_TRUE(font->nativeFonts(font->maxNativePx(), fonts));
  flash.failNextProgram();  // the size's claim fails: its glyphs are drawn into the ring
  for (const char c : std::string("WMQ@BDGHKNOR")) {
    const EpdGlyph* glyph = nativeGlyph(fonts[kRegular], static_cast<uint8_t>(c));
    const uint8_t* bitmap = nullptr;
    ASSERT_TRUE(font->ownsBitmap(glyph, bitmap)) << c;
    expectDrawnAs(referenceAt(files[kRegular].bytes, static_cast<uint8_t>(c), px(font->maxNativePx())), *font, kRegular,
                  glyph);  // the newest record is always whole
    EXPECT_LE(font.set->ringBytes(), TtfFontSet::kRingBudgetBytes) << c;
  }
  font->dropNativeSizes();  // only where no record is in use: book open
  EXPECT_EQ(0u, font.set->ringBytes());
}

TEST_F(TtfFontTest, WhenEveryNativeSizeIsHeldTheNearestServesUntilTheyAreDropped) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  const EpdFont* fonts[4] = {};
  for (uint8_t i = 0; i < TtfFont::kMaxNativeSizes; ++i) {
    ASSERT_TRUE(font->nativeFonts(static_cast<uint8_t>(TtfFont::kMinNativePx + i), fonts)) << int{i};
  }
  const EpdFont* largestHeld[4] = {};
  const uint8_t largestPx = TtfFont::kMinNativePx + TtfFont::kMaxNativeSizes - 1;
  uint32_t served = 0;
  ASSERT_TRUE(font->nativeFonts(largestPx, largestHeld, &served));
  EXPECT_EQ(px(largestPx), served);  // its own size
  ASSERT_TRUE(font->nativeFonts(font->maxNativePx(), fonts, &served));
  EXPECT_EQ(largestHeld[kRegular], fonts[kRegular]);
  EXPECT_EQ(px(largestPx), served);  // the nearest size serves, and says so: the caller scales it
  EXPECT_EQ(TtfFont::kMaxNativeSizes, font->nativeSizeCount());
  font->dropNativeSizes();
  EXPECT_EQ(0u, font->nativeSizeCount());
  ASSERT_TRUE(font->nativeFonts(font->maxNativePx(), fonts));
  expectDrawnAs(referenceAt(files[kRegular].bytes, 'M', px(font->maxNativePx())), *font, kRegular,
                nativeGlyph(fonts[kRegular], 'M'));
}

TEST_F(TtfFontTest, ADroppedSizeMadeAgainFindsItsStoredGlyphs) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  const EpdFont* fonts[4] = {};
  ASSERT_TRUE(font->nativeFonts(40, fonts));
  ASSERT_NE(nullptr, nativeGlyph(fonts[kRegular], 'M'));
  font->dropNativeSizes();
  ASSERT_TRUE(font->nativeFonts(40, fonts));
  expectDrawnAs(referenceAt(files[kRegular].bytes, 'M', px(40)), *font, kRegular, nativeGlyph(fonts[kRegular], 'M'));
  EXPECT_EQ(1u, font->renders());
}

TEST_F(TtfFontTest, ASizeTheFullTableRefusesIsDrawnFromTheRingWhileTheOthersStore) {
  const auto font = open();  // the body takes the first size entry
  ASSERT_NE(nullptr, font);
  const EpdFont* fonts[4] = {};
  // Every native size takes an entry at its first glyph: 16, dropped, then 15 more fill the 32 entries.
  for (uint8_t pixels = 20; pixels < 20 + 31; ++pixels) {
    if (font->nativeSizeCount() == TtfFont::kMaxNativeSizes) font->dropNativeSizes();
    ASSERT_TRUE(font->nativeFonts(pixels, fonts));
    ASSERT_NE(nullptr, nativeGlyph(fonts[kRegular], 'a')) << int{pixels};
  }
  font->dropNativeSizes();
  ASSERT_TRUE(font->nativeFonts(60, fonts));
  const EpdGlyph* refused = nativeGlyph(fonts[kRegular], 'M');
  const uint8_t* bitmap = nullptr;
  EXPECT_TRUE(font->ownsBitmap(refused, bitmap));  // drawn without being stored
  expectDrawnAs(referenceAt(files[kRegular].bytes, 'M', px(60)), *font, kRegular, refused);
  EXPECT_FALSE(font->ringMode());
  EXPECT_FALSE(font->ownsBitmap(font->glyph(kRegular, 'Q'), bitmap));  // the body still stores its glyphs
  // The wipe at the next chapter or book open frees the table.
  EXPECT_TRUE(font.set->wipeIfPending());
  EXPECT_FALSE(font->ownsBitmap(nativeGlyph(fonts[kRegular], 'M'), bitmap));
  expectDrawnAs(referenceAt(files[kRegular].bytes, 'M', px(60)), *font, kRegular, nativeGlyph(fonts[kRegular], 'M'));
}

TEST_F(TtfFontTest, PrefetchStoresANativeSizesGlyphs) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  const EpdFont* fonts[4] = {};
  ASSERT_TRUE(font->nativeFonts(48, fonts));
  fonts[kRegular]->data->provider->prefetch("Chapter One");
  const uint32_t renders = font->renders();
  EXPECT_EQ(10u, renders);  // C h a p t e r O n and the space (no ink, but a glyph): each once
  for (const char c : std::string("Chapter One")) {
    expectDrawnAs(referenceAt(files[kRegular].bytes, static_cast<uint8_t>(c), px(48)), *font, kRegular,
                  nativeGlyph(fonts[kRegular], static_cast<uint8_t>(c)));
  }
  EXPECT_EQ(renders, font->renders());
}

// --- Kerning and ligatures ---

namespace {

// Glyphs 1-4 for A-D, 1000 units per em. A kerns B by -100 units and D by 0; C kerns with nothing.
Font kernedBoxes() {
  Font font;
  font.glyphs.resize(5);
  for (auto& glyph : font.glyphs) glyph.contours = {rect(0, 0, 400, 600)};
  for (uint16_t g = 1; g <= 4; ++g) font.cmap[static_cast<uint32_t>('A' + g - 1)] = g;
  LayoutLookup lookup;
  PairSubtable pairs;
  pairs.pairs = {{1, {{2, -100}, {4, 0}}}};
  lookup.pairSubtables = {pairs};
  font.extraTables = {{"GPOS", layoutTable({{"latn", {0}}}, {{"kern", {0}}}, {lookup})}};
  return font;
}

// The boxes kerned as a font that splits its kern lookups by script kerns them (Segoe Script, Frank Ruehl CLM): latn's
// lookup kerns A/B by -100 units, cyrl's A/B by -50 and C/D by -60.
Font scriptKernedBoxes() {
  Font font = kernedBoxes();
  LayoutLookup latin;
  PairSubtable latinPairs;
  latinPairs.pairs = {{1, {{2, -100}}}};
  latin.pairSubtables = {latinPairs};
  LayoutLookup cyrillic;
  PairSubtable cyrillicPairs;
  cyrillicPairs.pairs = {{1, {{2, -50}}}, {3, {{4, -60}}}};
  cyrillic.pairSubtables = {cyrillicPairs};
  font.extraTables = {
      {"GPOS", layoutTable({{"cyrl", {1}}, {"latn", {0}}}, {{"kern", {0}}, {"kern", {1}}}, {latin, cyrillic})}};
  return font;
}

}  // namespace

TEST_F(TtfFontTest, KerningIsTheFontsAtEachSizesScale) {
  useBuiltFont(kernedBoxes());
  const auto font = open();
  // -100 units at 29.17 px per em: -2.9 px, in 4.4. Asked again, as EpdFont asks, it comes from the store.
  EXPECT_EQ(-47, font->kerning(kRegular, 'A', 'B'));
  EXPECT_EQ(-47, font->font(kRegular)->getKerning('A', 'B'));
  EXPECT_EQ(1u, font->kernLookups());
  const EpdFont* fonts[4] = {};
  ASSERT_TRUE(font->nativeFonts(48, fonts));
  EXPECT_EQ(-77, fonts[kRegular]->getKerning('A', 'B'));  // the same pair at 48 px: -4.8 px
  EXPECT_EQ(1u, font->kernLookups());
}

TEST_F(TtfFontTest, KerningTakesTheLatinLookupsFirst) {
  // A/B's left glyph is one latn's kern lookup covers: it kerns by that alone, -100 units (every script's lookups
  // together gave -150). C, which latn's leave out, kerns by cyrl's: -60 units.
  useBuiltFont(scriptKernedBoxes());
  const auto font = open();
  EXPECT_EQ(-47, font->kerning(kRegular, 'A', 'B'));
  EXPECT_EQ(-28, font->kerning(kRegular, 'C', 'D'));
}

TEST_F(TtfFontTest, CaeciliaLookupFlagsTakeLetterKerningAway) {
  // Source Serif at 14 pt kerns A/V by -120 units (-3.5 px) and T/o by -40 (-1.2 px), in 4.4 pixels. Given Caecilia
  // LT's lookup flags (0x000E), its GDEF's base glyphs are skipped, as HarfBuzz skips them: neither pair kerns.
  {
    const auto font = open();
    EXPECT_EQ(-56, font->kerning(kRegular, 'A', 'V'));
    EXPECT_EQ(-19, font->kerning(kRegular, 'T', 'o'));
  }
  setKernLookupFlags(files[kRegular].bytes, 0x000E);
  const auto font = open(kIdentityB);  // another file: installed again
  EXPECT_EQ(0, font->kerning(kRegular, 'A', 'V'));
  EXPECT_EQ(0, font->kerning(kRegular, 'T', 'o'));
}

// The store as an install from before GDEF-aware kerning left it: its geometry's flag byte reserved and zero (the
// header's check written again to match).
void markInstalledBeforeGdefKerning(SimNorFlash& chip) {
  glyphstore::Header header;
  std::memcpy(&header, chip.raw(), sizeof header);
  // As this firmware installs; kerning by script came later still.
  ASSERT_EQ(glyphstore::kFlagGdefKerning | glyphstore::kFlagScriptKerning, header.geometry.flags);
  header.geometry.flags = 0;
  header.check = glyphstore::fnv1a(&header, offsetof(glyphstore::Header, check));
  std::memcpy(chip.raw(), &header, sizeof header);
}

TEST_F(TtfFontTest, AStoreFromBeforeGdefKerningKeepsFamiliesWhoseKerningItDoesNotChange) {
  // Source Serif's, Noto Sans's and Inter's kern lookups skip only marks, and kern no pair holding one: their pairs
  // are the same, and a store installed before keeps them.
  const std::vector<std::vector<std::string>> families = {
      {"SourceSerif4Caption/SourceSerif4Caption-Regular.ttf", "SourceSerif4Caption/SourceSerif4Caption-Bold.ttf",
       "SourceSerif4Caption/SourceSerif4Caption-It.ttf", "SourceSerif4Caption/SourceSerif4Caption-BoldIt.ttf"},
      {"NotoSans/NotoSans-Regular.ttf", "NotoSans/NotoSans-Bold.ttf", "NotoSans/NotoSans-Italic.ttf",
       "NotoSans/NotoSans-BoldItalic.ttf"},
      {"Inter/Inter-Regular.ttf", "Inter/Inter-Bold.ttf"}};
  for (uint8_t f = 0; f < families.size(); ++f) {
    const auto& names = families[f];
    for (int s = 0; s < 4; ++s) files[s].bytes = s < static_cast<int>(names.size()) ? readFont(names[s]) : Bytes{};
    const uint8_t identity[glyphstore::kIdentityBytes] = {'f', 'a', 'm', 'i',
                                                          'l', 'y', '-', static_cast<uint8_t>('C' + f)};
    busy = 0;
    ASSERT_NE(nullptr, open(identity)) << names[0];
    EXPECT_EQ(1, busy) << names[0];
    markInstalledBeforeGdefKerning(flash);
    ASSERT_NE(nullptr, open(identity)) << names[0];
    EXPECT_EQ(1, busy) << names[0];  // not installed again
    // Found to kern as before: remembered in the header sector's last word, so the next open skips the check.
    uint32_t checked = 0;
    std::memcpy(&checked, flash.raw() + glyphstore::kGdefCheckedOffset, sizeof checked);
    EXPECT_EQ(glyphstore::kGdefCheckedMagic, checked) << names[0];
    ASSERT_NE(nullptr, open(identity)) << names[0];
    EXPECT_EQ(1, busy) << names[0];
  }
}

TEST_F(TtfFontTest, AStoreFromBeforeGdefKerningIsInstalledOnceMoreForAFamilyWhoseKerningChanges) {
  // Source Serif given Caecilia LT's lookup flags (0x000E), and Noto Sans Grantha 2.001, whose lookup that ignores
  // marks kerns sha before the anusvara: their stored pairs are kerned otherwise now. Installed again once, then kept.
  for (const bool grantha : {false, true}) {
    if (grantha) {
      files[0].bytes = readFixture("NotoSansGrantha-Kern-Regular.ttf");
      for (int s = 1; s < 4; ++s) files[s].bytes.clear();
    } else {
      setKernLookupFlags(files[0].bytes, 0x000E);
    }
    const uint8_t* identity = grantha ? kIdentityB : kIdentityA;
    busy = 0;
    ASSERT_NE(nullptr, open(identity));
    EXPECT_EQ(1, busy);
    markInstalledBeforeGdefKerning(flash);
    {
      // Read-only, as a resume opens it: drawn as it is, its pairs as they were.
      TtfFontSet same(flash);
      ttf::FileSource sources[4];
      for (int s = 0; s < 4; ++s) {
        if (!files[s].bytes.empty()) sources[s] = files[s].source();
      }
      EXPECT_TRUE(same.load(&sources, 1, identity, [this] { ++busy; }, TtfFontSet::Install::Never));
      EXPECT_EQ(1, busy);
    }
    ASSERT_NE(nullptr, open(identity));
    EXPECT_EQ(2, busy) << grantha;  // installed again
    uint32_t checked = 0;
    std::memcpy(&checked, flash.raw() + glyphstore::kGdefCheckedOffset, sizeof checked);
    EXPECT_EQ(glyphstore::kErased, checked);  // the new install's flag says it all
    ASSERT_NE(nullptr, open(identity));
    EXPECT_EQ(2, busy) << grantha;  // and kept from then on
  }
}

// The store as an install from before kerning by script left it: kFlagScriptKerning clear (the header's check written
// again to match).
void markInstalledBeforeScriptKerning(SimNorFlash& chip) {
  glyphstore::Header header;
  std::memcpy(&header, chip.raw(), sizeof header);
  ASSERT_NE(0, header.geometry.flags & glyphstore::kFlagScriptKerning);  // as this firmware installs
  header.geometry.flags &= static_cast<uint8_t>(~glyphstore::kFlagScriptKerning);
  header.check = glyphstore::fnv1a(&header, offsetof(glyphstore::Header, check));
  std::memcpy(chip.raw(), &header, sizeof header);
}

TEST_F(TtfFontTest, AStoreFromBeforeScriptKerningKeepsFamiliesWhoseKerningItDoesNotChange) {
  // Source Serif, Noto Sans and Inter kern every script's letters by lookups those scripts share, and the boxes by
  // latn's alone: their pairs are the same, and a store installed before keeps them.
  const std::vector<std::vector<std::string>> families = {
      {"SourceSerif4Caption/SourceSerif4Caption-Regular.ttf", "SourceSerif4Caption/SourceSerif4Caption-Bold.ttf",
       "SourceSerif4Caption/SourceSerif4Caption-It.ttf", "SourceSerif4Caption/SourceSerif4Caption-BoldIt.ttf"},
      {"NotoSans/NotoSans-Regular.ttf", "NotoSans/NotoSans-Bold.ttf", "NotoSans/NotoSans-Italic.ttf",
       "NotoSans/NotoSans-BoldItalic.ttf"},
      {"Inter/Inter-Regular.ttf", "Inter/Inter-Bold.ttf"},
      {}};
  for (uint8_t f = 0; f < families.size(); ++f) {
    const auto& names = families[f];
    if (names.empty()) {
      useBuiltFont(kernedBoxes());
    } else {
      for (int s = 0; s < 4; ++s) files[s].bytes = s < static_cast<int>(names.size()) ? readFont(names[s]) : Bytes{};
    }
    const std::string name = names.empty() ? "boxes" : names[0];
    const uint8_t identity[glyphstore::kIdentityBytes] = {'f', 'a', 'm', 'i',
                                                          'l', 'y', '-', static_cast<uint8_t>('C' + f)};
    busy = 0;
    ASSERT_NE(nullptr, open(identity)) << name;
    EXPECT_EQ(1, busy) << name;
    markInstalledBeforeScriptKerning(flash);
    ASSERT_NE(nullptr, open(identity)) << name;
    EXPECT_EQ(1, busy) << name;  // not installed again
    // Found to kern as before: remembered in the header sector's second-to-last word, so the next open skips the check.
    uint32_t checked = 0;
    std::memcpy(&checked, flash.raw() + glyphstore::kScriptCheckedOffset, sizeof checked);
    EXPECT_EQ(glyphstore::kScriptCheckedMagic, checked) << name;
    ASSERT_NE(nullptr, open(identity)) << name;
    EXPECT_EQ(1, busy) << name;
  }
}

TEST_F(TtfFontTest, AStoreFromBeforeScriptKerningIsInstalledOnceMoreForAFamilyWhoseKerningChanges) {
  // The boxes kerned by script: A/B kerned -150 units before, -100 now. Installed again once, then kept.
  useBuiltFont(scriptKernedBoxes());
  ASSERT_NE(nullptr, open());
  EXPECT_EQ(1, busy);
  markInstalledBeforeScriptKerning(flash);
  {
    // Read-only, as a resume opens it: drawn as it is, its pairs as they were.
    TtfFontSet same(flash);
    ttf::FileSource sources[4];
    sources[0] = files[0].source();
    EXPECT_TRUE(same.load(&sources, 1, kIdentityA, [this] { ++busy; }, TtfFontSet::Install::Never));
    EXPECT_EQ(1, busy);
  }
  ASSERT_NE(nullptr, open());
  EXPECT_EQ(2, busy);  // installed again
  uint32_t checked = 0;
  std::memcpy(&checked, flash.raw() + glyphstore::kScriptCheckedOffset, sizeof checked);
  EXPECT_EQ(glyphstore::kErased, checked);  // the new install's flag says it all
  ASSERT_NE(nullptr, open());
  EXPECT_EQ(2, busy);  // and kept from then on
}

TEST_F(TtfFontTest, StoredKerningServesTheNextBoot) {
  useBuiltFont(kernedBoxes());
  {
    const auto font = open();
    ASSERT_EQ(-47, font->kerning(kRegular, 'A', 'B'));
  }
  const auto font = open();
  EXPECT_EQ(-47, font->kerning(kRegular, 'A', 'B'));
  EXPECT_EQ(0u, font->kernLookups());
}

TEST_F(TtfFontTest, OnlyPairsWhoseLeftGlyphKernsAreStored) {
  useBuiltFont(kernedBoxes());
  const auto font = open();
  const uint32_t writes = flash.programCalls();
  EXPECT_EQ(0, font->kerning(kRegular, 'C', 'A'));  // C kerns with nothing: no slot spent
  EXPECT_EQ(writes, flash.programCalls());
  EXPECT_EQ(0, font->kerning(kRegular, 'A', 'D'));  // A kerns, not with D: remembered as 0
  EXPECT_LT(writes, flash.programCalls());
  EXPECT_EQ(0, font->kerning(kRegular, 'A', 'D'));
  EXPECT_EQ(2u, font->kernLookups());
}

TEST_F(TtfFontTest, ALeftGlyphThatKernsWithNothingIsLookedUpOnce) {
  // Such pairs are not stored, yet every word gap asks for one (in a font whose space kerns with nothing).
  useBuiltFont(kernedBoxes());
  const auto font = open();
  EXPECT_EQ(0, font->kerning(kRegular, 'C', 'A'));
  EXPECT_EQ(1u, font->kernLookups());
  EXPECT_EQ(0, font->kerning(kRegular, 'C', 'A'));  // the same pair again
  EXPECT_EQ(0, font->kerning(kRegular, 'C', 'B'));  // another pair with C on the left
  const EpdFont* fonts[4] = {};
  ASSERT_TRUE(font->nativeFonts(48, fonts));
  EXPECT_EQ(0, fonts[kRegular]->getKerning('C', 'D'));  // and at another size
  EXPECT_EQ(1u, font->kernLookups());
  // A left glyph that kerns still kerns, whatever its pairs before gave: a right glyph the font lacks ('Z') says
  // nothing of the left one, nor does a pair it kerns by 0.
  EXPECT_EQ(0, font->kerning(kRegular, 'A', 'Z'));
  EXPECT_EQ(0, font->kerning(kRegular, 'A', 'D'));
  EXPECT_EQ(-47, font->kerning(kRegular, 'A', 'B'));
  EXPECT_EQ(4u, font->kernLookups());
}

TEST_F(TtfFontTest, ALeftLetterBeyondLatinThatKernsWithNothingIsLookedUpOnce) {
  // The bit set stops at U+0250; a Hebrew, Arabic or Indic letter that kerns with nothing is remembered in the
  // direct-mapped set instead, so it too reads the font once and not with every word.
  Font font = kernedBoxes();
  font.cmap[0x05D0] = 3;  // alef drawn by the glyph that kerns with nothing
  font.cmap[0x05D1] = 1;  // bet by the glyph that kerns
  useBuiltFont(font);
  const auto opened = open();
  EXPECT_EQ(0, opened->kerning(kRegular, 0x05D0, 'A'));
  EXPECT_EQ(1u, opened->kernLookups());
  EXPECT_EQ(0, opened->kerning(kRegular, 0x05D0, 'A'));
  EXPECT_EQ(0, opened->kerning(kRegular, 0x05D0, 'B'));
  EXPECT_EQ(1u, opened->kernLookups());
  // A left letter that kerns is not remembered as one that does not.
  EXPECT_EQ(-47, opened->kerning(kRegular, 0x05D1, 'B'));
  EXPECT_EQ(2u, opened->kernLookups());
}

TEST_F(TtfFontTest, ALeftCodePointTheFaceLacksIsLookedUpOnce) {
  // A fallback face asks a Latin body font for the pairs of a script it does not have: every word, both glyphs
  // missing. The left one is remembered as kerning with nothing.
  useBuiltFont(kernedBoxes());
  const auto font = open();
  EXPECT_EQ(0, font->kerning(kRegular, 0x05D0, 0x05D1));
  EXPECT_EQ(1u, font->kernLookups());
  EXPECT_EQ(0, font->kerning(kRegular, 0x05D0, 0x05D1));
  EXPECT_EQ(0, font->kerning(kRegular, 0x05D0, 'A'));
  EXPECT_EQ(1u, font->kernLookups());
  // The set holds 64 letters; one more than that in a row evicts the first, which reads the font once again.
  for (uint32_t cp = 0x0600; cp < 0x0600 + 200; cp++) EXPECT_EQ(0, font->kerning(kRegular, cp, 'A'));
  const uint32_t after = font->kernLookups();
  EXPECT_EQ(0, font->kerning(kRegular, 0x0600 + 199, 'A'));  // the last one is still there
  EXPECT_EQ(after, font->kernLookups());
}

TEST_F(TtfFontTest, KerningGoesOnWithoutWritesInRingMode) {
  useBuiltFont(kernedBoxes());
  const auto font = open();
  flash.failNextProgram();
  ASSERT_NE(nullptr, font->glyph(kRegular, 'A'));
  ASSERT_TRUE(font->ringMode());
  const uint32_t writes = flash.programCalls();
  EXPECT_EQ(-47, font->kerning(kRegular, 'A', 'B'));
  EXPECT_EQ(writes, flash.programCalls());
}

TEST_F(TtfFontTest, AFontWithoutKerningAsksNothing) {
  Font plain = kernedBoxes();
  plain.extraTables.clear();
  useBuiltFont(plain);
  const auto font = open();
  EXPECT_EQ(0, font->kerning(kRegular, 'A', 'B'));
  EXPECT_EQ(0u, font->kernLookups());
}

// What a family keeps on the heap grows with the styles it has, a native size's too: a book's accent family of one
// style holds no memory for the three it lacks.
TEST_F(TtfFontTest, AFamilyHoldsMemoryOnlyForTheStylesItHas) {
  Font built = kernedBoxes();
  built.extraTables.clear();  // no kerning: nothing else a style holds differs between them
  // Declared bold italic, so no style is synthetic: ASyntheticStyleCostsItsFontsAndNoFile counts those.
  built.macStyle = 3;
  const std::vector<uint8_t> bytes = buildFont(built);
  const uint8_t* const identities[] = {kIdentityA, kIdentityB, kIdentityA};
  const int styleCounts[] = {1, 2, 4};
  size_t family[3] = {};
  size_t native[3] = {};
  for (int i = 0; i < 3; ++i) {
    for (int s = 0; s < 4; ++s) {
      files[s].bytes = s < styleCounts[i] ? bytes : std::vector<uint8_t>{};
    }
    ASSERT_NE(nullptr, open(identities[i]));  // installed: what an install or the first mapping keeps is not counted
    const size_t before = heapBytesHeld;
    const auto font = open(identities[i]);
    ASSERT_NE(nullptr, font);
    family[i] = heapBytesHeld - before;
    const EpdFont* fonts[4] = {};
    const size_t beforeNative = heapBytesHeld;
    ASSERT_TRUE(font->nativeFonts(40, fonts));
    native[i] = heapBytesHeld - beforeNative;
    for (int s = 0; s < 4; ++s) EXPECT_EQ(s < styleCounts[i], fonts[s] != nullptr) << s;
    EXPECT_EQ(styleCounts[i] > kBold, font->font(kBold) != nullptr);
  }
  std::printf("[  heap    ] loaded set, 1/2/4 styles: %zu/%zu/%zu B; a native size: %zu/%zu/%zu B\n", family[0],
              family[1], family[2], native[0], native[1], native[2]);
  const size_t perStyle = family[1] - family[0];
  EXPECT_GT(perStyle, 0u);
  EXPECT_EQ(3 * perStyle, family[2] - family[0]);
  const size_t perNativeStyle = native[1] - native[0];
  EXPECT_GT(perNativeStyle, 0u);
  EXPECT_EQ(3 * perNativeStyle, native[2] - native[0]);
}

TEST_F(TtfFontTest, TheFiLigatureDrawsTheGlyphGsubNames) {
  Font font;
  font.glyphs.resize(4);
  font.glyphs[0].contours = {rect(0, 0, 400, 600)};
  font.glyphs[1].contours = {rect(0, 0, 300, 700)};  // f
  font.glyphs[2].contours = {rect(0, 0, 200, 500)};  // i
  font.glyphs[3].contours = {rect(0, 0, 900, 700)};  // the fi ligature: wider than f and i together
  font.cmap = {{'f', 1}, {'i', 2}};
  LayoutLookup liga;
  liga.type = 4;
  liga.ligatures = {{{1, 2}, 3}};
  font.extraTables = {{"GSUB", layoutTable({{"latn", {0}}}, {{"liga", {0}}}, {liga}, /*gsub=*/true)}};
  useBuiltFont(font);
  const auto ttf = open();
  ASSERT_NE(nullptr, ttf);
  const EpdFont* regular = ttf->font(kRegular);
  EXPECT_EQ(1u, regular->data->ligaturePairCount);
  const char* rest = "i";
  EXPECT_EQ(0xFB01u, regular->applyLigatures('f', rest));
  const EpdGlyph* fi = ttf->glyph(kRegular, 0xFB01);
  ASSERT_NE(nullptr, fi);
  EXPECT_GE(fi->width, 26);  // 900 units at 29.17 px per em
  // Every size shares the style's table.
  const EpdFont* fonts[4] = {};
  ASSERT_TRUE(ttf->nativeFonts(40, fonts));
  EXPECT_EQ(regular->data->ligaturePairs, fonts[kRegular]->data->ligaturePairs);
}

TEST_F(TtfFontTest, ALigatureKernsAsTheGlyphGsubNames) {
  // "fi" then "x": EpdFont asks for the pair (U+FB01, x), which the font kerns through the ligature's glyph (4),
  // not through the cmap (no U+FB01 there) nor the i.
  Font font;
  font.glyphs.resize(5);
  for (auto& glyph : font.glyphs) glyph.contours = {rect(0, 0, 400, 600)};
  font.cmap = {{'f', 1}, {'i', 2}, {'x', 3}};
  LayoutLookup liga;
  liga.type = 4;
  liga.ligatures = {{{1, 2}, 4}};
  LayoutLookup kern;
  PairSubtable pairs;
  pairs.pairs = {{4, {{3, -100}}}};
  kern.pairSubtables = {pairs};
  font.extraTables = {{"GSUB", layoutTable({{"latn", {0}}}, {{"liga", {0}}}, {liga}, /*gsub=*/true)},
                      {"GPOS", layoutTable({{"latn", {0}}}, {{"kern", {0}}}, {kern})}};
  useBuiltFont(font);
  const auto ttf = open();
  ASSERT_NE(nullptr, ttf);
  // -100 units at 29.17 px per em, in 4.4, as in layout so in drawing.
  EXPECT_EQ(-47, ttf->kerning(kRegular, 0xFB01, 'x'));
  EXPECT_EQ(-47, ttf->font(kRegular)->getKerning(0xFB01, 'x'));
  EXPECT_EQ(0, ttf->kerning(kRegular, 'i', 'x'));
}

// --- TtfFontSet: families drawn from one store ------------------------------------------------------------------

namespace {

constexpr uint8_t kIdentitySet[glyphstore::kIdentityBytes] = {'s', 'e', 't'};

// A body family (Source Serif 4 Caption, four styles) and an accent family (Inter, two), as Publisher Fonts loads a
// reader font and a book's accent family.
class TtfFontSetTest : public TtfFontTest {
 protected:
  void SetUp() override {
    TtfFontTest::SetUp();
    accent[kRegular].bytes = readFont("Inter/Inter-Regular.ttf");
    accent[kBold].bytes = readFont("Inter/Inter-Bold.ttf");
  }

  /// `count` of the body and the accent family (the accent family first if `accentFirst`), on `chip` or the test's
  /// flash, each at 14 pt: what each boot sees. Null when it fails.
  std::unique_ptr<TtfFontSet> openSet(const uint8_t* identity = kIdentitySet, const uint8_t count = 2,
                                      const bool accentFirst = false, SimNorFlash* chip = nullptr) {
    auto set = std::make_unique<TtfFontSet>(chip ? *chip : flash);
    ttf::FileSource sources[2][4];
    MemoryFile* order[2] = {files, accent};
    if (accentFirst) std::swap(order[0], order[1]);
    for (uint8_t f = 0; f < 2; ++f) {
      for (int s = 0; s < 4; ++s) {
        if (!order[f][s].bytes.empty()) sources[f][s] = order[f][s].source();
      }
    }
    if (!set->load(sources, count, identity, [this] { ++busy; })) return nullptr;
    for (uint8_t f = 0; f < count; ++f) {
      if (!set->font(f)->setBodySize(14)) return nullptr;
    }
    return set;
  }

  MemoryFile accent[4];
};

}  // namespace

TEST_F(TtfFontSetTest, TheFamiliesAreInstalledTogetherAndTheNextLoadReusesThem) {
  ASSERT_NE(nullptr, openSet());
  EXPECT_EQ(1, busy);
  const uint32_t erases = flash.totalSectorErases();
  const auto set = openSet();
  ASSERT_NE(nullptr, set);
  EXPECT_EQ(1, busy);  // not installed twice
  EXPECT_EQ(erases, flash.totalSectorErases());
  EXPECT_EQ(2, set->familyCount());
  EXPECT_NE(nullptr, set->font(0)->font(kItalic));
  EXPECT_NE(nullptr, set->font(1)->font(kBold));
  EXPECT_TRUE(set->font(1)->slanted(kItalic));  // no Inter italic file: the regular, slanted (spec 7.4)
  EXPECT_EQ(nullptr, set->font(2));
}

TEST_F(TtfFontSetTest, EachFamilyDrawsItsOwnGlyphsAndFindsThemTheNextBoot) {
  {
    const auto set = openSet();
    ASSERT_NE(nullptr, set);
    for (const uint32_t cp : {uint32_t{'A'}, uint32_t{'g'}, uint32_t{0xE9}}) {
      expectDrawnAs(reference(files[kRegular].bytes, cp, 14), *set->font(0), kRegular,
                    set->font(0)->glyph(kRegular, cp));
      expectDrawnAs(reference(accent[kRegular].bytes, cp, 14), *set->font(1), kRegular,
                    set->font(1)->glyph(kRegular, cp));
    }
    expectDrawnAs(reference(accent[kBold].bytes, 'W', 14), *set->font(1), kBold, set->font(1)->glyph(kBold, 'W'));
  }
  const auto set = openSet();
  ASSERT_NE(nullptr, set);
  expectDrawnAs(reference(files[kRegular].bytes, 'g', 14), *set->font(0), kRegular, set->font(0)->glyph(kRegular, 'g'));
  expectDrawnAs(reference(accent[kRegular].bytes, 'g', 14), *set->font(1), kRegular,
                set->font(1)->glyph(kRegular, 'g'));
  EXPECT_EQ(0u, set->font(0)->renders());  // both from the store
  EXPECT_EQ(0u, set->font(1)->renders());
}

TEST_F(TtfFontSetTest, TheFamiliesShareOneScratchBlock) {
  SimNorFlash alone{kFlashBytes};
  uint32_t largest = 0;
  uint32_t both = 0;
  for (const bool accentFirst : {false, true}) {
    const auto one = openSet(accentFirst ? kIdentityB : kIdentityA, 1, accentFirst, &alone);
    ASSERT_NE(nullptr, one);
    largest = std::max(largest, one->scratchBytes());
    both += one->scratchBytes();
  }
  const auto set = openSet();
  ASSERT_NE(nullptr, set);
  // Sized for the larger of each part (mergePlans), not for the two families. Neither family needs the more of every
  // part here, so the block is a little over the larger family's own (10 bytes, measured).
  EXPECT_LE(largest, set->scratchBytes());
  EXPECT_LT(set->scratchBytes(), both);
}

TEST_F(TtfFontSetTest, ASetChangedSinceTheInstallIsInstalledAgain) {
  ASSERT_NE(nullptr, openSet());
  // The body alone (a book without an accent family) is another set, though family 0's keys would still match.
  ttf::FileSource sources[4];
  for (int s = 0; s < 4; ++s) sources[s] = files[s].source();
  TtfFontSet body(flash);
  ASSERT_TRUE(body.load(&sources, 1, kIdentityA, [this] { ++busy; }));
  EXPECT_EQ(2, busy);
  ASSERT_TRUE(body.font(0)->setBodySize(14));
  expectDrawnAs(reference(files[kRegular].bytes, 'A', 14), *body.font(0), kRegular, body.font(0)->glyph(kRegular, 'A'));
  EXPECT_EQ(1u, body.font(0)->renders());  // the install emptied the store
}

TEST_F(TtfFontSetTest, TheFamiliesInAnotherOrderAreAnotherSet) {
  {
    const auto set = openSet();
    ASSERT_NE(nullptr, set);
    ASSERT_NE(nullptr, set->font(0)->glyph(kRegular, 'A'));
  }
  // The caller's identity says the order (ttf::setIdentity): family 0 is now Inter, and draws as Inter.
  const auto swapped = openSet(kIdentityB, 2, /*accentFirst=*/true);
  ASSERT_NE(nullptr, swapped);
  EXPECT_EQ(2, busy);
  expectDrawnAs(reference(accent[kRegular].bytes, 'A', 14), *swapped->font(0), kRegular,
                swapped->font(0)->glyph(kRegular, 'A'));
}

TEST_F(TtfFontSetTest, KerningIsEachFamilysOwnAndServesTheNextBoot) {
  SimNorFlash alone{kFlashBytes};
  int8_t own[2] = {};
  for (const bool accentFirst : {false, true}) {
    const auto one = openSet(accentFirst ? kIdentityB : kIdentityA, 1, accentFirst, &alone);
    ASSERT_NE(nullptr, one);
    own[accentFirst ? 1 : 0] = one->font(0)->kerning(kRegular, 'A', 'V');
  }
  ASSERT_NE(own[0], own[1]);  // the two fonts kern A-V differently
  {
    const auto set = openSet();
    ASSERT_NE(nullptr, set);
    EXPECT_EQ(own[0], set->font(0)->kerning(kRegular, 'A', 'V'));
    EXPECT_EQ(own[1], set->font(1)->kerning(kRegular, 'A', 'V'));
  }
  const auto set = openSet();
  ASSERT_NE(nullptr, set);
  EXPECT_EQ(own[0], set->font(0)->kerning(kRegular, 'A', 'V'));
  EXPECT_EQ(own[1], set->font(1)->kerning(kRegular, 'A', 'V'));
  EXPECT_EQ(0u, set->font(0)->kernLookups() + set->font(1)->kernLookups());  // both from the pair index
}

TEST_F(TtfFontSetTest, EachFamilyHasItsOwnNativeSizes) {
  const auto set = openSet();
  ASSERT_NE(nullptr, set);
  const EpdFont* body[4] = {};
  const EpdFont* accented[4] = {};
  ASSERT_TRUE(set->font(0)->nativeFonts(40, body));
  ASSERT_TRUE(set->font(1)->nativeFonts(40, accented));
  expectDrawnAs(referenceAt(files[kRegular].bytes, 'M', px(40)), *set->font(0), kRegular,
                nativeGlyph(body[kRegular], 'M'));
  expectDrawnAs(referenceAt(accent[kRegular].bytes, 'M', px(40)), *set->font(1), kRegular,
                nativeGlyph(accented[kRegular], 'M'));
  EXPECT_EQ(1, set->font(0)->nativeSizeCount());
  EXPECT_EQ(1, set->font(1)->nativeSizeCount());
}

TEST_F(TtfFontSetTest, PrefetchStoresOnlyItsFamilysGlyphs) {
  const auto set = openSet();
  ASSERT_NE(nullptr, set);
  set->font(1)->prefetch(kRegular, "Hamburgefonts");
  const uint32_t accentRenders = set->font(1)->renders();
  EXPECT_GT(accentRenders, 0u);
  ASSERT_NE(nullptr, set->font(1)->glyph(kRegular, 'H'));
  EXPECT_EQ(accentRenders, set->font(1)->renders());  // stored by the batch
  ASSERT_NE(nullptr, set->font(0)->glyph(kRegular, 'H'));
  EXPECT_EQ(1u, set->font(0)->renders());  // the body family's H was not
}

TEST_F(TtfFontSetTest, AFailedWriteRingsEveryFamilyAndOneWipeServesThemAgain) {
  const auto set = openSet();
  ASSERT_NE(nullptr, set);
  ASSERT_NE(nullptr, set->font(0)->glyph(kRegular, 'A'));
  flash.failNextProgram();
  const EpdGlyph* b = set->font(1)->glyph(kRegular, 'B');
  EXPECT_TRUE(set->font(0)->ringMode());  // the store is the set's
  EXPECT_TRUE(set->font(1)->ringMode());
  expectDrawnAs(reference(accent[kRegular].bytes, 'B', 14), *set->font(1), kRegular, b);
  expectDrawnAs(reference(files[kRegular].bytes, 'C', 14), *set->font(0), kRegular, set->font(0)->glyph(kRegular, 'C'));
  busy = 0;
  EXPECT_TRUE(set->wipeIfPending([this] { ++busy; }));
  EXPECT_EQ(1, busy);
  EXPECT_FALSE(set->ringMode());
  for (uint8_t f = 0; f < 2; ++f) {
    const uint8_t* bitmap = nullptr;
    EXPECT_FALSE(set->font(f)->ownsBitmap(set->font(f)->glyph(kRegular, 'A'), bitmap)) << int{f};  // stored again
  }
  expectDrawnAs(reference(files[kRegular].bytes, 'A', 14), *set->font(0), kRegular, set->font(0)->glyph(kRegular, 'A'));
  expectDrawnAs(reference(accent[kRegular].bytes, 'A', 14), *set->font(1), kRegular,
                set->font(1)->glyph(kRegular, 'A'));
}

TEST_F(TtfFontSetTest, AnAccentFamilyWithoutARegularStyleRefusesTheSetBeforeAnyErase) {
  accent[kRegular].bytes.clear();
  EXPECT_EQ(nullptr, openSet());
  EXPECT_EQ(0, busy);
  EXPECT_EQ(0u, flash.totalSectorErases());
}

// --- Stage B phase 3: several accent families ------------------------------------------------------------------

namespace {

// Families of files, in the set's order, loaded on `chip` at 14 pt as the set `identity`; null when the set cannot
// be drawn.
std::unique_ptr<TtfFontSet> openFamilies(NorFlash& chip, const std::vector<MemoryFile*>& families, int& busy,
                                         const uint8_t* identity = kIdentitySet, bool* failedForNow = nullptr) {
  auto set = std::make_unique<TtfFontSet>(chip);
  std::vector<std::array<ttf::FileSource, 4>> sources(families.size());
  for (size_t f = 0; f < families.size(); ++f) {
    for (int s = 0; s < 4; ++s) {
      if (!families[f][s].bytes.empty()) sources[f][s] = families[f][s].source();
    }
  }
  static_assert(sizeof(std::array<ttf::FileSource, 4>) == sizeof(TtfFontSet::Files), "one family's files");
  const bool loaded = set->load(reinterpret_cast<const TtfFontSet::Files*>(sources.data()),
                                static_cast<uint8_t>(families.size()), identity, [&busy] { ++busy; });
  if (failedForNow) *failedForNow = set->failedForNow();
  if (!loaded) return nullptr;
  for (uint8_t f = 0; f < families.size(); ++f) {
    if (!set->font(f)->setBodySize(14)) return nullptr;
  }
  return set;
}

}  // namespace

TEST_F(TtfFontSetTest, ABodyAndThreeAccentFamiliesAreDrawnFromOneStore) {
  // Inter as the body (two styles), and three one-style accent families: the four of TtfFontSet::kMaxFamilies.
  MemoryFile ubuntu[4];
  MemoryFile ubuntuBold[4];
  MemoryFile serif[4];
  ubuntu[kRegular].bytes = readFont("Ubuntu/Ubuntu-Regular.ttf");
  ubuntuBold[kRegular].bytes = readFont("Ubuntu/Ubuntu-Bold.ttf");
  serif[kRegular].bytes = files[kRegular].bytes;
  const auto set = openFamilies(flash, {accent, ubuntu, ubuntuBold, serif}, busy);
  ASSERT_NE(nullptr, set);
  EXPECT_EQ(TtfFontSet::kMaxFamilies, set->familyCount());
  EXPECT_EQ(1, busy);
  const MemoryFile* const sources[] = {accent, ubuntu, ubuntuBold, serif};
  for (uint8_t f = 0; f < 4; ++f) {
    expectDrawnAs(reference(sources[f][kRegular].bytes, 'g', 14), *set->font(f), kRegular,
                  set->font(f)->glyph(kRegular, 'g'));
  }
}

namespace {

// Sector erases over the store's first style blocks: `bytes` from where planLayout puts them, a page in.
uint32_t erasesOver(const SimNorFlash& flash, const uint32_t bytes) {
  uint32_t total = 0;
  const uint32_t first = glyphstore::kHeaderRegionBytes / glyphstore::kSectorBytes;
  for (uint32_t s = first; s < first + glyphstore::alignUp(bytes, glyphstore::kSectorBytes) / glyphstore::kSectorBytes;
       ++s) {
    total += flash.sectorErases(s);
  }
  return total;
}

}  // namespace

TEST_F(TtfFontSetTest, AnotherSetWithTheSameLeadingFamilyKeepsItsStyleBlocks) {
  // A TrueType reader font beside one book's accent family, then beside another's: the reader font's blocks hold
  // their files where the new layout puts them, and are neither erased nor written again.
  ASSERT_NE(nullptr, openSet());
  const uint32_t bodyBytes = static_cast<uint32_t>(files[kRegular].bytes.size());
  const uint32_t before = erasesOver(flash, bodyBytes);
  MemoryFile ubuntu[4];
  ubuntu[kRegular].bytes = readFont("Ubuntu/Ubuntu-Regular.ttf");
  const auto set = openFamilies(flash, {files, ubuntu}, busy, kIdentityB);
  ASSERT_NE(nullptr, set);
  EXPECT_EQ(2, busy);                               // installed again: another set
  EXPECT_EQ(before, erasesOver(flash, bodyBytes));  // the body Regular's block kept
  EXPECT_EQ(0u, flash.reprograms());                // and nothing written over it
  expectDrawnAs(reference(files[kBold].bytes, 'W', 14), *set->font(0), kBold, set->font(0)->glyph(kBold, 'W'));
  expectDrawnAs(reference(ubuntu[kRegular].bytes, 'W', 14), *set->font(1), kRegular,
                set->font(1)->glyph(kRegular, 'W'));  // where Inter was: written anew
}

TEST_F(TtfFontSetTest, ABlockHoldingAnotherFileIsWrittenAgain) {
  ASSERT_NE(nullptr, openSet());
  const uint32_t interBytes = static_cast<uint32_t>(accent[kRegular].bytes.size());
  const uint32_t before = erasesOver(flash, interBytes);
  // Inter first: its block starts where the body Regular's did, which holds that file.
  const auto swapped = openSet(kIdentityB, 2, /*accentFirst=*/true);
  ASSERT_NE(nullptr, swapped);
  EXPECT_LT(before, erasesOver(flash, interBytes));
  expectDrawnAs(reference(accent[kRegular].bytes, 'A', 14), *swapped->font(0), kRegular,
                swapped->font(0)->glyph(kRegular, 'A'));
}

TEST_F(TtfFontSetTest, MoreStylesThanTheStoreHoldsAreRefusedBeforeAnyErase) {
  // The body's four, Inter's two, the body's four again: ten style blocks for the store's eight.
  EXPECT_EQ(nullptr, openFamilies(flash, {files, accent, files}, busy));
  EXPECT_EQ(0, busy);
  EXPECT_EQ(0u, flash.totalSectorErases());
}

// --- Stage 2c-4: SD mode, a style's tables in the store and its outlines on the card ---------------------------

namespace {

constexpr uint32_t kPage = glyphstore::kPageBytes;
// Source Serif 4 Caption's four styles take 21 of a font area's pages in flash mode (the whole files, 14 pages, and a
// header, an index, a pair page and a 4-page log), 16 in SD mode (their tables, 9 pages): on 20 pages only SD mode
// fits.
constexpr uint32_t kSdOnlyBytes = 20 * kPage;

void expectWrittenOnce(const SimNorFlash& chip) {
  EXPECT_EQ(0u, chip.violations());
  EXPECT_EQ(0u, chip.reprograms());
}

uint32_t erasesBetween(const SimNorFlash& chip, const uint32_t from, const uint32_t to) {
  uint32_t total = 0;
  for (uint32_t sector = from / glyphstore::kSectorBytes; sector < to / glyphstore::kSectorBytes; ++sector) {
    total += chip.sectorErases(sector);
  }
  return total;
}

}  // namespace

TEST_F(TtfFontSetTest, AFamilyTooLargeForFlashModeIsDrawnFromTheCardAsFlashModeDrawsIt) {
  SimNorFlash chip{kSdOnlyBytes};
  {
    const auto set = openFamilies(chip, {files}, busy);
    ASSERT_NE(nullptr, set);
    EXPECT_EQ(1, busy);
    TtfFont& font = *set->font(0);
    EXPECT_TRUE(font.readsCard());
    for (uint8_t style = 0; style < 4; ++style) {
      for (const uint32_t cp : {uint32_t{'A'}, uint32_t{'g'}, uint32_t{'W'}, uint32_t{0xE9}, uint32_t{' '}}) {
        expectDrawnAs(reference(files[style].bytes, cp, 14), font, style, font.glyph(style, cp));
      }
    }
    const EpdFont* fonts[4] = {};
    ASSERT_TRUE(font.nativeFonts(40, fonts));
    expectDrawnAs(referenceAt(files[kRegular].bytes, 'M', px(40)), font, kRegular, nativeGlyph(fonts[kRegular], 'M'));
    EXPECT_GT(set->sdPageReads(), 0u);
  }
  // The next boot draws them from the store: neither rendered again nor read from the card, but for the table
  // directory the open compares with the block's, and the heads of GSUB and GPOS, whose script lists say the block has
  // no CPac room.
  for (MemoryFile& file : files) file.offsets.clear();
  const auto set = openFamilies(chip, {files}, busy);
  ASSERT_NE(nullptr, set);
  EXPECT_EQ(1, busy);
  expectDrawnAs(reference(files[kBold].bytes, 'W', 14), *set->font(0), kBold, set->font(0)->glyph(kBold, 'W'));
  EXPECT_EQ(0u, set->font(0)->renders());
  const std::vector<uint8_t>& bold = files[kBold].bytes;
  const uint32_t directoryEnd = 12 + 16u * static_cast<uint32_t>(bold[4] << 8 | bold[5]);
  ASSERT_FALSE(files[kBold].offsets.empty());
  const auto layoutTable = [&bold](const char* name) {
    const size_t at = findRecord(bold, name);
    const auto word = [&](const size_t from) {
      return static_cast<uint32_t>(bold[from]) << 24 | bold[from + 1] << 16 | bold[from + 2] << 8 | bold[from + 3];
    };
    return std::pair<uint32_t, uint32_t>{word(at + 8), word(at + 8) + word(at + 12)};
  };
  const auto gsub = layoutTable("GSUB");
  const auto gpos = layoutTable("GPOS");
  for (const uint32_t offset : files[kBold].offsets) {
    const bool layout =
        (offset >= gsub.first && offset < gsub.second) || (offset >= gpos.first && offset < gpos.second);
    EXPECT_TRUE(offset < directoryEnd || layout) << offset;
  }
  expectWrittenOnce(chip);
}

TEST_F(TtfFontSetTest, KerningAndLigaturesInSdModeAreFlashModes) {
  SimNorFlash chip{kSdOnlyBytes};
  const auto card = openFamilies(chip, {files}, busy);
  const auto whole = openFamilies(flash, {files}, busy);
  ASSERT_NE(nullptr, card);
  ASSERT_NE(nullptr, whole);
  ASSERT_TRUE(card->font(0)->readsCard());
  ASSERT_FALSE(whole->font(0)->readsCard());
  for (const auto& [left, right] : {std::pair<uint32_t, uint32_t>{'A', 'V'}, {'T', 'o'}, {'W', 'e'}, {'f', 'i'}}) {
    EXPECT_EQ(whole->font(0)->kerning(kRegular, left, right), card->font(0)->kerning(kRegular, left, right));
  }
  EXPECT_NE(0, card->font(0)->kerning(kRegular, 'A', 'V'));
  const EpdFont* regular = card->font(0)->font(kRegular);
  ASSERT_NE(nullptr, regular);
  ASSERT_GT(regular->data->ligaturePairCount, 0u);  // GSUB read from the store, in place
  EXPECT_EQ(whole->font(0)->font(kRegular)->data->ligaturePairCount, regular->data->ligaturePairCount);
  const EpdGlyph* fromCard = card->font(0)->glyph(kRegular, 0xFB01);
  const EpdGlyph* fromFlash = whole->font(0)->glyph(kRegular, 0xFB01);
  ASSERT_NE(nullptr, fromCard);
  ASSERT_NE(nullptr, fromFlash);
  EXPECT_EQ(bitmapOf(*whole->font(0), kRegular, fromFlash), bitmapOf(*card->font(0), kRegular, fromCard));
}

TEST_F(TtfFontSetTest, APrefetchReadsTheOutlinesForwardThroughTheFile) {
  // A backward seek makes SdFat walk the file's cluster chain from its start (spec 5.1): the page's misses, in
  // whatever order the text has them, are drawn in glyph order, which is file order.
  SimNorFlash chip{kSdOnlyBytes};
  const auto set = openFamilies(chip, {files}, busy);
  ASSERT_NE(nullptr, set);
  // The stem fitter reads 'o' once, at the size's first miss (TtfFontSet::fitReferences): that miss comes first.
  ASSERT_NE(nullptr, set->font(0)->glyph(kRegular, '.'));
  const uint32_t before = set->font(0)->renders();
  files[kRegular].offsets.clear();
  set->font(0)->prefetch(kRegular, "zyxwvutsrqponmlkjihgfedcbaZYXWVUTSRQPONMLKJIHGFEDCBA");
  const std::vector<uint32_t>& reads = files[kRegular].offsets;
  ASSERT_GT(reads.size(), 4u);
  EXPECT_TRUE(std::is_sorted(reads.begin(), reads.end()));
  const uint32_t rendered = set->font(0)->renders() - before;
  EXPECT_EQ(52u, rendered);
  for (const uint32_t cp : {uint32_t{'a'}, uint32_t{'q'}, uint32_t{'Z'}}) {
    expectDrawnAs(reference(files[kRegular].bytes, cp, 14), *set->font(0), kRegular, set->font(0)->glyph(kRegular, cp));
  }
  EXPECT_EQ(before + rendered, set->font(0)->renders());  // stored by the batch
}

TEST_F(TtfFontSetTest, AFileOnTheCardThatChangedInstallsTheSetAgain) {
  // The identity covers each file's name, size and time; its stamp, the path too. A store whose SD-mode file is
  // another than the one its tables came from would read outlines at the wrong offsets, so it is installed again.
  SimNorFlash chip{kSdOnlyBytes};
  ASSERT_NE(nullptr, openFamilies(chip, {files}, busy));
  files[kItalic].stamp ^= 1;  // the same name, size and time, in another directory
  auto set = openFamilies(chip, {files}, busy);
  ASSERT_NE(nullptr, set);
  EXPECT_EQ(2, busy);
  expectDrawnAs(reference(files[kItalic].bytes, 'g', 14), *set->font(0), kItalic, set->font(0)->glyph(kItalic, 'g'));
  set.reset();
  // Another file of another size under the same identity: installed again too, its own outlines drawn.
  files[kItalic].bytes = readFont("SourceSerif4Caption/SourceSerif4Caption-BoldIt.ttf");
  set = openFamilies(chip, {files}, busy);
  ASSERT_NE(nullptr, set);
  EXPECT_EQ(3, busy);
  expectDrawnAs(reference(files[kItalic].bytes, 'g', 14), *set->font(0), kItalic, set->font(0)->glyph(kItalic, 'g'));
  set.reset();
  ASSERT_NE(nullptr, openFamilies(chip, {files}, busy));
  EXPECT_EQ(3, busy);  // and kept from then on
  expectWrittenOnce(chip);
}

TEST_F(TtfFontSetTest, AFileRewrittenInPlaceAtTheSameSizeAndTimeInstallsTheSetAgain) {
  // The stamp and the size match; the file's table directory does not (one table's checksum changed).
  SimNorFlash chip{kSdOnlyBytes};
  ASSERT_NE(nullptr, openFamilies(chip, {files}, busy));
  std::vector<uint8_t>& italic = files[kItalic].bytes;
  italic[findRecord(italic, "GPOS") + 4] ^= 0x5A;
  const auto set = openFamilies(chip, {files}, busy);
  ASSERT_NE(nullptr, set);
  EXPECT_EQ(2, busy);
  expectDrawnAs(reference(italic, 'k', 14), *set->font(0), kItalic, set->font(0)->glyph(kItalic, 'k'));
  expectWrittenOnce(chip);
}

TEST_F(TtfFontSetTest, StylesOnTheCardDrawAsFlashModeWhileTheirTablesMove) {
  // The styles' tables map one at a time: each change of style moves them, and what still points at the last one's
  // reads poison. Every glyph, pair and ligature is asked for right after another style's.
  SimNorFlash chip{kSdOnlyBytes};
  MovingNorFlash moving(chip);
  const auto card = openFamilies(moving, {files}, busy);
  const auto whole = openFamilies(flash, {files}, busy);
  ASSERT_NE(nullptr, card);
  ASSERT_NE(nullptr, whole);
  ASSERT_TRUE(card->font(0)->readsCard());
  ASSERT_FALSE(whole->font(0)->readsCard());
  EXPECT_EQ(2u, moving.liveCopies());  // the glyph regions and one style
  const uint32_t mapsBefore = moving.maps();
  for (const uint32_t cp : {uint32_t{'A'}, uint32_t{'g'}, uint32_t{'W'}, uint32_t{0xE9}, uint32_t{0xFB01}}) {
    for (const uint8_t style : {kRegular, kItalic, kBold, kBoldItalic}) {
      const EpdGlyph* const fromCard = card->font(0)->glyph(style, cp);
      const EpdGlyph* const fromFlash = whole->font(0)->glyph(style, cp);
      ASSERT_NE(nullptr, fromCard) << cp << " in style " << unsigned{style};
      ASSERT_NE(nullptr, fromFlash) << cp << " in style " << unsigned{style};
      EXPECT_EQ(fromFlash->advanceX, fromCard->advanceX) << cp << " in style " << unsigned{style};
      EXPECT_EQ(fromFlash->left, fromCard->left) << cp << " in style " << unsigned{style};
      EXPECT_EQ(fromFlash->top, fromCard->top) << cp << " in style " << unsigned{style};
      EXPECT_EQ(bitmapOf(*whole->font(0), style, fromFlash), bitmapOf(*card->font(0), style, fromCard))
          << cp << " in style " << unsigned{style};
    }
  }
  for (const auto& [left, right] : {std::pair<uint32_t, uint32_t>{'A', 'V'}, {'T', 'o'}, {'W', 'e'}}) {
    for (const uint8_t style : {kRegular, kItalic, kBold, kBoldItalic}) {
      EXPECT_EQ(whole->font(0)->kerning(style, left, right), card->font(0)->kerning(style, left, right))
          << left << ' ' << right << " in style " << unsigned{style};
    }
  }
  EXPECT_GE(moving.maps() - mapsBefore, 20u);  // the tables moved for the glyphs
  EXPECT_EQ(2u, moving.liveCopies());
  expectWrittenOnce(chip);
}

TEST_F(TtfFontSetTest, AnAccentGoesToTheCardOnlyForALargerLog) {
  // 47 pages and 14 free mapping pages: both families whole leave a 4-page log, where an accent in flash mode asks for
  // 8. Inter's styles are the larger ones, 6 pages against 4. As the body it takes as many mapping pages with the
  // accent on the card, which would be read there for nothing.
  {
    SimNorFlash tight{47 * kPage, 14};
    const auto set = openFamilies(tight, {accent, files}, busy);
    ASSERT_NE(nullptr, set);
    EXPECT_EQ(2, set->familyCount());
    EXPECT_FALSE(set->font(0)->readsCard());
    EXPECT_FALSE(set->font(1)->readsCard());
    EXPECT_EQ(4 * kPage, set->stats().logSize);
  }
  // As the accent its pages go to the log.
  SimNorFlash tight{47 * kPage, 14};
  const auto set = openFamilies(tight, {files, accent}, busy);
  ASSERT_NE(nullptr, set);
  EXPECT_FALSE(set->font(0)->readsCard());
  EXPECT_TRUE(set->font(1)->readsCard());
  EXPECT_EQ(6 * kPage, set->stats().logSize);
}

TEST_F(TtfFontSetTest, ACardReadErrorDrawsTheGlyphAsMissingAndAsksAgain) {
  SimNorFlash chip{kSdOnlyBytes};
  const auto set = openFamilies(chip, {files}, busy);
  ASSERT_NE(nullptr, set);
  files[kRegular].failReads = true;
  EXPECT_EQ(nullptr, set->font(0)->glyph(kRegular, 'R'));  // transient: not marked as missing
  files[kRegular].failReads = false;
  expectDrawnAs(reference(files[kRegular].bytes, 'R', 14), *set->font(0), kRegular, set->font(0)->glyph(kRegular, 'R'));
  EXPECT_FALSE(set->ringMode());
}

TEST_F(TtfFontSetTest, TheBodyStaysInFlashModeWhileTheAccentFamilyGoesToTheCard) {
  // 32 pages: Source Serif 4 Caption's and Inter's whole files (26 pages and a header) leave no room for an index, a
  // pair page and a 4-page log; Caption whole and Inter's tables (6 pages) leave a log of 8.
  SimNorFlash chip{32 * kPage};
  {
    const auto set = openFamilies(chip, {files, accent}, busy);
    ASSERT_NE(nullptr, set);
    EXPECT_FALSE(set->font(0)->readsCard());
    EXPECT_TRUE(set->font(1)->readsCard());
    expectDrawnAs(reference(files[kRegular].bytes, 'Q', 14), *set->font(0), kRegular,
                  set->font(0)->glyph(kRegular, 'Q'));
    expectDrawnAs(reference(accent[kBold].bytes, 'Q', 14), *set->font(1), kBold, set->font(1)->glyph(kBold, 'Q'));
    for (MemoryFile& file : files) file.reads = 0;
    accent[kRegular].reads = 0;
    ASSERT_NE(nullptr, set->font(0)->glyph(kRegular, 'k'));
    ASSERT_NE(nullptr, set->font(1)->glyph(kRegular, 'k'));
    EXPECT_EQ(0u, files[kRegular].reads);   // the body's outlines come from flash
    EXPECT_GT(accent[kRegular].reads, 0u);  // the accent's from the card
  }
  const auto set = openFamilies(chip, {files, accent}, busy);
  ASSERT_NE(nullptr, set);
  EXPECT_EQ(1, busy);
  expectDrawnAs(reference(accent[kBold].bytes, 'Q', 14), *set->font(1), kBold, set->font(1)->glyph(kBold, 'Q'));
  EXPECT_EQ(0u, set->font(1)->renders());
  expectWrittenOnce(chip);
}

TEST_F(TtfFontSetTest, AnAccentFamilyKeepsFlashModeOnlyWhileTheLogKeepsEightPages) {
  // 33 pages: both families whole leave a log of 4 pages (the least the planner allows), Inter on the card one of
  // 9. The accent goes to the card; the body stays whole.
  SimNorFlash tight{33 * kPage};
  const auto set = openFamilies(tight, {files, accent}, busy);
  ASSERT_NE(nullptr, set);
  EXPECT_FALSE(set->font(0)->readsCard());
  EXPECT_TRUE(set->font(1)->readsCard());
  // The test's 53 pages leave both whole a log of 20 (the 32 mapping pages bound it): both stay in flash mode, as
  // before SD mode.
  const auto roomy = openFamilies(flash, {files, accent}, busy);
  ASSERT_NE(nullptr, roomy);
  EXPECT_FALSE(roomy->font(0)->readsCard());
  EXPECT_FALSE(roomy->font(1)->readsCard());
}

TEST_F(TtfFontSetTest, ABodyTooLargeForFlashModeTakesTheAccentFamiliesToTheCardWithIt) {
  // 26 pages: Source Serif 4 Caption whole does not fit beside Inter's tables (27 pages at the least); every style's
  // tables do (9 + 6 pages, a header, an index, a pair page and a log of 8).
  SimNorFlash chip{26 * kPage};
  const auto set = openFamilies(chip, {files, accent}, busy);
  ASSERT_NE(nullptr, set);
  EXPECT_TRUE(set->font(0)->readsCard());
  EXPECT_TRUE(set->font(1)->readsCard());
  expectDrawnAs(reference(files[kItalic].bytes, 'y', 14), *set->font(0), kItalic, set->font(0)->glyph(kItalic, 'y'));
  expectDrawnAs(reference(accent[kRegular].bytes, 'y', 14), *set->font(1), kRegular,
                set->font(1)->glyph(kRegular, 'y'));
  expectWrittenOnce(chip);
}

TEST_F(TtfFontSetTest, AnSdModeBlockThatHoldsItsTablesIsKept) {
  // Source Serif 4 Caption whole beside Inter's tables, then beside Inter's and Ubuntu's (33 pages, as in
  // AnAccentFamilyKeepsFlashModeOnlyWhileTheLogKeepsEightPages): the first six blocks hold what the new layout puts
  // there, the SD-mode ones included, and only Ubuntu's tables are written.
  SimNorFlash chip{33 * kPage};
  ASSERT_NE(nullptr, openFamilies(chip, {files, accent}, busy));
  const uint32_t interAt = glyphstore::kHeaderRegionBytes + (4 + 3 + 4 + 3) * kPage;  // Caption's four whole files
  const uint32_t before = erasesBetween(chip, glyphstore::kHeaderRegionBytes, interAt + 6 * kPage);
  MemoryFile ubuntu[4];
  ubuntu[kRegular].bytes = readFont("Ubuntu/Ubuntu-Regular.ttf");
  const auto set = openFamilies(chip, {files, accent, ubuntu}, busy, kIdentityB);
  ASSERT_NE(nullptr, set);
  EXPECT_EQ(2, busy);
  EXPECT_FALSE(set->font(0)->readsCard());
  ASSERT_TRUE(set->font(1)->readsCard());
  ASSERT_TRUE(set->font(2)->readsCard());
  EXPECT_EQ(before, erasesBetween(chip, glyphstore::kHeaderRegionBytes, interAt + 6 * kPage));  // all six kept
  expectDrawnAs(reference(accent[kBold].bytes, 'B', 14), *set->font(1), kBold, set->font(1)->glyph(kBold, 'B'));
  expectDrawnAs(reference(ubuntu[kRegular].bytes, 'B', 14), *set->font(2), kRegular,
                set->font(2)->glyph(kRegular, 'B'));
  expectWrittenOnce(chip);
}

TEST_F(TtfFontSetTest, APowerCutInAnSdModeInstallIsInstalledWholeAtTheNextLoad) {
  // Inter Regular on 10 pages: its tables (3 pages) fit, its file (6) does not. A cut at every 997th step of the
  // install (a block made from the file's tables, then the header): the next boot finds no store, or a whole one, and
  // draws from it what the file draws, without programming a byte twice.
  MemoryFile inter[4];
  inter[kRegular].bytes = accent[kRegular].bytes;
  SimNorFlash dry{10 * kPage};
  ASSERT_NE(nullptr, openFamilies(dry, {inter}, busy));
  ASSERT_TRUE(openFamilies(dry, {inter}, busy)->font(0)->readsCard());
  const Reference want = reference(inter[kRegular].bytes, 'G', 14);
  const uint64_t steps = dry.steps();
  for (const bool partial : {false, true}) {
    for (uint64_t cut = 0; cut < steps; cut += 997) {
      SimNorFlash chip{10 * kPage};
      chip.partialCut(partial);
      chip.cutAfterSteps(static_cast<int64_t>(cut));
      openFamilies(chip, {inter}, busy);
      chip.powerCycle();
      const auto set = openFamilies(chip, {inter}, busy);
      ASSERT_NE(nullptr, set) << cut;
      expectDrawnAs(want, *set->font(0), kRegular, set->font(0)->glyph(kRegular, 'G'));
      expectWrittenOnce(chip);
      if (HasFailure()) return;
    }
  }
}

TEST_F(TtfFontSetTest, AWholeReaderFontAndThreeAccentFamiliesOnTheCardFitTogether) {
  // Phase 3's case: a TrueType reader font whole (Source Serif 4 Caption), and a book's three accent families (Inter
  // in two styles, Noto Sans Italic, Ubuntu Bold), here on 40 pages. Whole, they need 49 (Noto Sans Italic's block
  // with its CPac, as it shapes Devanagari), and phase 3 left some out; with only Noto Sans Italic and Ubuntu Bold on
  // the card the log keeps 4 pages, under the 8 an accent in flash mode needs; with all three accents' tables on the
  // card all four load, eight style blocks.
  MemoryFile script[4];
  MemoryFile code[4];
  script[kRegular].bytes = readFont("NotoSans/NotoSans-Italic.ttf");
  code[kRegular].bytes = readFont("Ubuntu/Ubuntu-Bold.ttf");
  SimNorFlash chip{40 * kPage};
  const auto set = openFamilies(chip, {files, accent, script, code}, busy);
  ASSERT_NE(nullptr, set);
  EXPECT_EQ(4, set->familyCount());
  EXPECT_FALSE(set->font(0)->readsCard());
  for (uint8_t f = 1; f < 4; ++f) EXPECT_TRUE(set->font(f)->readsCard()) << int{f};
  const MemoryFile* const sources[] = {files, accent, script, code};
  for (uint8_t f = 0; f < 4; ++f) {
    expectDrawnAs(reference(sources[f][kRegular].bytes, 'e', 14), *set->font(f), kRegular,
                  set->font(f)->glyph(kRegular, 'e'));
  }
}

TEST_F(TtfFontSetTest, AFamilyTooLargeEvenForSdModeIsRefusedBeforeAnyErase) {
  // Source Serif 4 Caption's tables alone take 9 pages, and a header, an index, a pair page and a 4-page log 7 more.
  SimNorFlash chip{15 * kPage};
  EXPECT_EQ(nullptr, openFamilies(chip, {files}, busy));
  EXPECT_EQ(0, busy);
  EXPECT_EQ(0u, chip.totalSectorErases());
}

// --- What only a miss needs: made for the first glyph the store does not hold, in a lent arena or on the heap ------

TEST_F(TtfFontSetTest, AGlyphFromTheStoreNeedsNoMissMemory) {
  {
    const auto set = openSet();
    ASSERT_NE(nullptr, set);
    ASSERT_NE(nullptr, set->font(0)->glyph(kRegular, 'A'));
    ASSERT_NE(nullptr, set->font(1)->glyph(kRegular, 'A'));
  }
  const auto set = openSet();  // the next boot: the store holds both
  ASSERT_NE(nullptr, set);
  EXPECT_EQ(0u, set->releaseMissMemory());  // nothing made at load
  const uint32_t drawn = glyph_miss::drawnCount();
  expectDrawnAs(reference(files[kRegular].bytes, 'A', 14), *set->font(0), kRegular, set->font(0)->glyph(kRegular, 'A'));
  expectDrawnAs(reference(accent[kRegular].bytes, 'A', 14), *set->font(1), kRegular,
                set->font(1)->glyph(kRegular, 'A'));
  set->font(0)->prefetch(kRegular, "AAA");
  EXPECT_EQ(0u, set->font(0)->renders());
  EXPECT_EQ(drawn, glyph_miss::drawnCount());
  EXPECT_EQ(0u, set->releaseMissMemory());  // and nothing made for them
}

TEST_F(TtfFontSetTest, TheFirstMissMakesTheScratchBlockAndTheReleaseFreesIt) {
  const auto set = openSet();
  ASSERT_NE(nullptr, set);
  ASSERT_GT(set->scratchBytes(), 0u);  // planned at load
  EXPECT_EQ(0u, set->releaseMissMemory());
  const uint32_t drawn = glyph_miss::drawnCount();
  expectDrawnAs(reference(files[kRegular].bytes, 'Q', 14), *set->font(0), kRegular, set->font(0)->glyph(kRegular, 'Q'));
  EXPECT_EQ(drawn + 1, glyph_miss::drawnCount());
  // Held on the heap for the misses after it, in either family, until the release.
  expectDrawnAs(reference(accent[kRegular].bytes, 'Q', 14), *set->font(1), kRegular,
                set->font(1)->glyph(kRegular, 'Q'));
  EXPECT_EQ(set->scratchBytes(), set->releaseMissMemory());  // flash mode: the scratch block alone, no ring
  EXPECT_EQ(0u, set->releaseMissMemory());
  // Made again by the next miss, and the glyphs stored meanwhile need none.
  expectDrawnAs(reference(files[kRegular].bytes, 'Q', 14), *set->font(0), kRegular, set->font(0)->glyph(kRegular, 'Q'));
  EXPECT_EQ(0u, set->releaseMissMemory());
  expectDrawnAs(reference(files[kRegular].bytes, 'z', 14), *set->font(0), kRegular, set->font(0)->glyph(kRegular, 'z'));
  EXPECT_EQ(set->scratchBytes(), set->releaseMissMemory());
}

TEST_F(TtfFontSetTest, AMissInALentArenaDrawsThereAndGivesItBack) {
  const auto set = openSet();
  ASSERT_NE(nullptr, set);
  BuildArena arena(48 * 1024);
  ASSERT_TRUE(arena.valid());
  // What the arena's owner holds, as a section build holds its page block while it lays a line out.
  BuildArena::Block page = arena.reserveBlock();
  auto* line = static_cast<uint8_t*>(arena.alloc(100));
  ASSERT_NE(nullptr, line);
  std::fill_n(line, 100, uint8_t{0x5A});
  const size_t used = arena.used();
  {
    const glyph_miss::Scope misses(&arena);
    expectDrawnAs(reference(files[kRegular].bytes, 'W', 14), *set->font(0), kRegular,
                  set->font(0)->glyph(kRegular, 'W'));
    set->font(1)->prefetch(kRegular, "Wavy");
    EXPECT_EQ(4u, set->font(1)->renders());
    EXPECT_FALSE(misses.starved());
    {
      const glyph_miss::Scope heap(nullptr);  // nested: none lent
      expectDrawnAs(reference(files[kRegular].bytes, 'v', 14), *set->font(0), kRegular,
                    set->font(0)->glyph(kRegular, 'v'));
    }
    EXPECT_EQ(&arena, glyph_miss::arena());
  }
  EXPECT_EQ(nullptr, glyph_miss::arena());
  EXPECT_GE(arena.highWater(), used + set->scratchBytes());  // drawn in the arena
  EXPECT_EQ(used, arena.used());                             // and given back
  EXPECT_TRUE(std::all_of(line, line + 100, [](const uint8_t b) { return b == 0x5A; }));
  EXPECT_TRUE(arena.release(page));  // the owner's block is still the newest
  // Only the nested lookup outside the arena made its block on the heap.
  EXPECT_EQ(set->scratchBytes(), set->releaseMissMemory());
}

TEST_F(TtfFontSetTest, AnArenaWithoutRoomLeavesTheMissToTheHeap) {
  const auto set = openSet();
  ASSERT_NE(nullptr, set);
  BuildArena small(1024);
  {
    const glyph_miss::Scope misses(&small);
    expectDrawnAs(reference(files[kRegular].bytes, 'M', 14), *set->font(0), kRegular,
                  set->font(0)->glyph(kRegular, 'M'));
  }
  EXPECT_EQ(0u, small.used());
  EXPECT_EQ(0u, small.highWater());
  EXPECT_EQ(0u, small.failedAllocSize());  // never asked: its log would say its owner ran out
  EXPECT_EQ(set->scratchBytes(), set->releaseMissMemory());
}

TEST_F(TtfFontSetTest, AMissThatFindsNoMemoryIsDrawnAsMissingCountedAndAskedAgain) {
  const auto set = openSet();
  ASSERT_NE(nullptr, set);
  refuseArrayBytes = set->scratchBytes();
  const uint32_t renders = set->font(0)->renders();
  {
    const glyph_miss::Scope misses(nullptr);
    set->font(0)->prefetch(kRegular, "Kite");  // draws nothing, and says nothing: the lookups ask again
    EXPECT_FALSE(misses.starved());
    EXPECT_EQ(nullptr, set->font(0)->glyph(kRegular, 'K'));
    EXPECT_TRUE(misses.starved());
  }
  EXPECT_EQ(renders, set->font(0)->renders());
  EXPECT_EQ(0u, set->releaseMissMemory());
  // Not marked missing in the store: drawn once the memory is there.
  refuseArrayBytes = 0;
  const uint32_t starved = glyph_miss::starvedCount();
  expectDrawnAs(reference(files[kRegular].bytes, 'K', 14), *set->font(0), kRegular, set->font(0)->glyph(kRegular, 'K'));
  EXPECT_EQ(starved, glyph_miss::starvedCount());
  EXPECT_EQ(renders + 1, set->font(0)->renders());
}

TEST_F(TtfFontSetTest, WhatTheAppCanSpareIsFreedOnceBeforeAMissGoesWithout) {
  const auto set = openSet();
  ASSERT_NE(nullptr, set);
  static int reclaims = 0;
  static bool frees = false;
  reclaims = 0;
  frees = true;
  TtfFont::setHooks({nullptr, nullptr, [] {
                       ++reclaims;
                       if (frees) refuseArrayBytes = 0;  // the built-in font caches given back
                       return frees;
                     }});
  const Reference r = reference(files[kRegular].bytes, 'R', 14);  // before any refusal
  refuseArrayBytes = set->scratchBytes();
  expectDrawnAs(r, *set->font(0), kRegular, set->font(0)->glyph(kRegular, 'R'));
  EXPECT_EQ(1, reclaims);
  EXPECT_EQ(set->scratchBytes(), set->releaseMissMemory());
  // Nothing to spare: asked once, and the miss goes without.
  frees = false;
  refuseArrayBytes = set->scratchBytes();
  const uint32_t starved = glyph_miss::starvedCount();
  EXPECT_EQ(nullptr, set->font(0)->glyph(kRegular, 'S'));
  EXPECT_EQ(2, reclaims);
  EXPECT_EQ(starved + 1, glyph_miss::starvedCount());
  // The rest of the pass goes without at once, with nothing asked of the heap or the app; the next pass asks again.
  refuseArrayBytes = 0;
  EXPECT_EQ(nullptr, set->font(0)->glyph(kRegular, 'T'));
  EXPECT_EQ(2, reclaims);
  EXPECT_EQ(starved + 2, glyph_miss::starvedCount());
  EXPECT_EQ(0u, set->releaseMissMemory());
  const Reference t = reference(files[kRegular].bytes, 'T', 14);
  expectDrawnAs(t, *set->font(0), kRegular, set->font(0)->glyph(kRegular, 'T'));
}

TEST_F(TtfFontSetTest, ASetLoadedAgainWithoutAnInstallOpensTheStoreAsItIsOrNotAtAll) {
  // The ladder's heavier step unloads the set for a decode and loads the same one again: cheap, as the store holds
  // it; and never an install, which would erase the store under the page being drawn.
  {
    const auto set = openSet();
    ASSERT_NE(nullptr, set);
    ASSERT_NE(nullptr, set->font(1)->glyph(kRegular, 'A'));
  }
  ttf::FileSource sources[2][4];
  for (int s = 0; s < 4; ++s) {
    if (!files[s].bytes.empty()) sources[0][s] = files[s].source();
    if (!accent[s].bytes.empty()) sources[1][s] = accent[s].source();
  }
  const uint32_t erases = flash.totalSectorErases();
  {
    TtfFontSet again(flash);
    ASSERT_TRUE(again.load(sources, 2, kIdentitySet, [this] { ++busy; }, TtfFontSet::Install::Never));
    ASSERT_TRUE(again.font(1)->setBodySize(14));
    expectDrawnAs(reference(accent[kRegular].bytes, 'A', 14), *again.font(1), kRegular,
                  again.font(1)->glyph(kRegular, 'A'));
    EXPECT_EQ(0u, again.font(1)->renders());  // from the store
  }
  // Another set, here the body alone, is refused, and the store keeps what it holds.
  {
    TtfFontSet other(flash);
    EXPECT_FALSE(other.load(sources, 1, kIdentityA, [this] { ++busy; }, TtfFontSet::Install::Never));
  }
  EXPECT_EQ(1, busy);
  EXPECT_EQ(erases, flash.totalSectorErases());
  TtfFontSet same(flash);
  EXPECT_TRUE(same.load(sources, 2, kIdentitySet, {}, TtfFontSet::Install::Never));
}

TEST_F(TtfFontSetTest, AnSdModeMissMakesItsPageCacheWhereItMakesTheScratchBlock) {
  SimNorFlash chip{kSdOnlyBytes};
  const auto set = openFamilies(chip, {files}, busy);
  ASSERT_NE(nullptr, set);
  ASSERT_TRUE(set->readsCard());
  EXPECT_EQ(0u, set->releaseMissMemory());  // nothing made at load, the page cache neither
  // In a lent arena, the page cache with the scratch block, both given back.
  BuildArena arena(48 * 1024);
  {
    const glyph_miss::Scope misses(&arena);
    expectDrawnAs(reference(files[kRegular].bytes, 'A', 14), *set->font(0), kRegular,
                  set->font(0)->glyph(kRegular, 'A'));
  }
  EXPECT_GE(arena.highWater(), set->scratchBytes() + sizeof(ttf::SdPageCache));
  EXPECT_EQ(0u, arena.used());
  EXPECT_EQ(0u, set->releaseMissMemory());
  const uint32_t pagesRead = set->sdPageReads();
  EXPECT_GT(pagesRead, 0u);  // kept count of when the cache went
  // On the heap, until the release, the ring with them once the store stops taking glyphs.
  ASSERT_NE(nullptr, set->font(0)->glyph(kRegular, 'B'));
  chip.failNextProgram();
  ASSERT_NE(nullptr, set->font(0)->glyph(kRegular, 'C'));
  ASSERT_TRUE(set->ringMode());
  ASSERT_GT(set->ringBytes(), 0u);
  const uint32_t ring = set->ringBytes();
  EXPECT_EQ(set->scratchBytes() + sizeof(ttf::SdPageCache) + ring, set->releaseMissMemory());
  EXPECT_EQ(0u, set->ringBytes());
  EXPECT_GT(set->sdPageReads(), pagesRead);
  // Made again for the next miss, which reads its outline from the card through it.
  for (MemoryFile& file : files) file.reads = 0;
  expectDrawnAs(reference(files[kRegular].bytes, 'g', 14), *set->font(0), kRegular, set->font(0)->glyph(kRegular, 'g'));
  EXPECT_GT(files[kRegular].reads, 0u);
}

// --- OpenType CFF families ---

TEST_F(TtfFontTest, AnOtfFamilyDrawsInFlashMode) {
  files[kRegular].bytes = readFont("OpenDyslexic/OpenDyslexic-Regular.otf");
  for (int s = 1; s < 4; ++s) files[s].bytes.clear();
  const auto font = open();
  ASSERT_NE(nullptr, font);
  for (const uint32_t cp : {uint32_t{'A'}, uint32_t{'g'}, uint32_t{'W'}, uint32_t{' '}}) {
    expectDrawnAs(reference(files[kRegular].bytes, cp, 14), *font, kRegular, font->glyph(kRegular, cp));
  }
  // OpenDyslexic's one kern lookup widens "!" and its like before a space: 160 units, 4.6 px at 14 pt.
  EXPECT_GT(font->kerning(kRegular, '!', ' '), 0);
  EXPECT_EQ(0, font->kerning(kRegular, 'A', 'B'));
}

TEST_F(TtfFontTest, ACjkCffFamilyDrawsInFlashMode) {
  files[kRegular].bytes = readFixture("NotoSansJP-CffFlat.otf");
  for (int s = 1; s < 4; ++s) files[s].bytes.clear();
  ASSERT_FALSE(files[kRegular].bytes.empty());
  const auto font = open();
  ASSERT_NE(nullptr, font);
  for (const uint32_t cp : {uint32_t{0x6F22} /* kanji */, uint32_t{0x3042} /* hiragana a */}) {
    const EpdGlyph* glyph = font->glyph(kRegular, cp);
    ASSERT_NE(nullptr, glyph) << cp;
    EXPECT_GT(glyph->dataLength, 0u) << cp;
    expectDrawnAs(reference(files[kRegular].bytes, cp, 14), *font, kRegular, glyph);
  }
}

// --- OpenType CFF families in SD mode: the CFF table rebuilt in the style block, the charstrings on the card ---

namespace {

// A CFF fixture padded to the 24 pages of kSdOnlyBytes, which nothing reads past its tables: too large for flash mode
// there, while its tables are not.
std::vector<uint8_t> tooLargeForFlashMode(const std::string& fixture) {
  std::vector<uint8_t> font = readFixture(fixture);
  EXPECT_FALSE(font.empty()) << fixture;
  font.resize(kSdOnlyBytes);
  return font;
}

// Every codepoint the font maps to a glyph, below U+10000.
std::vector<uint32_t> mappedCodepoints(const std::vector<uint8_t>& font) {
  FontBytes bytes(font.data(), static_cast<uint32_t>(font.size()));
  ttf::Face face;
  EXPECT_EQ(ttf::FaceStatus::Ok, ttf::parseFace(bytes, &face));
  std::vector<uint32_t> codepoints;
  for (uint32_t cp = 0x20; cp < 0x10000; ++cp) {
    if (ttf::glyphIndex(bytes, face, cp) != 0) codepoints.push_back(cp);
  }
  return codepoints;
}

// The CharStrings INDEX's data in the file: what an SD-mode CFF style reads from the card.
std::pair<uint32_t, uint32_t> charStringData(const std::vector<uint8_t>& font) {
  FontBytes bytes(font.data(), static_cast<uint32_t>(font.size()));
  ttf::Face face;
  EXPECT_EQ(ttf::FaceStatus::Ok, ttf::parseFace(bytes, &face));
  return {face.cff.charStrings.dataStart, face.cff.charStrings.end};
}

}  // namespace

TEST_F(TtfFontTest, ACffFamilyMakesRoomAndDrawsEveryGlyphAfterIt) {
  // The store makes room for a CFF family as for a TrueType one: the drawn glyphs are kept, nothing is wiped, and
  // every glyph drawn before, kept or dropped, draws as FreeType's afterwards.
  files[kRegular].bytes = readFixture("NotoSansJP-CffFlat.otf");
  for (int s = 1; s < 4; ++s) files[s].bytes.clear();
  flash.setFreePages(16);
  const TtfFontSet::StoreEvents before = TtfFontSet::storeEvents();
  const auto font = open(kIdentityA, TtfFont::kMaxPointSize);
  ASSERT_NE(nullptr, font);
  const std::vector<uint32_t> cps = mappedCodepoints(files[kRegular].bytes);
  size_t i = 0;
  for (; i < cps.size() && !font->ringMode(); ++i) {
    font->glyph(kRegular, cps[i]);
    const TtfFontSet::Stats stats = font.set->stats();
    if (stats.segments - stats.freeSegments >= 2) break;
  }
  ASSERT_FALSE(font->ringMode());
  ASSERT_GE(font.set->stats().segments - font.set->stats().freeSegments, 2u) << i << " of " << cps.size();
  ASSERT_TRUE(font.set->markFull());
  for (size_t k = 0; k < 8; ++k) font->glyph(kRegular, cps[k]);  // drawn while full: counted, kept by the reclaim
  EXPECT_TRUE(font->ringMode());
  ASSERT_TRUE(font.set->makeRoom(FlashGlyphStore::Budget::Open));
  EXPECT_FALSE(font->ringMode());
  EXPECT_EQ(before.rooms + 1, TtfFontSet::storeEvents().rooms);
  EXPECT_EQ(before.wipes, TtfFontSet::storeEvents().wipes);
  for (size_t k = 0; k <= i && k < cps.size(); ++k) {
    expectDrawnAs(reference(files[kRegular].bytes, cps[k], TtfFont::kMaxPointSize), *font, kRegular,
                  font->glyph(kRegular, cps[k]));
    if (HasFailure()) return;
  }
}

TEST_F(TtfFontSetTest, ACffFamilyDrawsInSdMode) {
  MemoryFile serif[4];
  serif[kRegular].bytes = tooLargeForFlashMode("NotoSerifJP-CffFlat.otf");
  SimNorFlash chip{kSdOnlyBytes};
  const auto set = openFamilies(chip, {serif}, busy);
  ASSERT_NE(nullptr, set);
  TtfFont& font = *set->font(0);
  ASSERT_TRUE(font.readsCard());
  // A batch of new glyphs reads only their charstrings from the card, each once, in file order: at most a page for
  // each, and the one the last of them runs into.
  const char* const kana =
      "\xE3\x81\x82\xE3\x81\x84\xE3\x81\x86\xE3\x81\x88\xE3\x81\x8A\xE3\x81\x8B\xE3\x81\x8D"
      "\xE3\x81\x8F\xE3\x81\x91\xE3\x81\x93";  // あいうえおかきくけこ
  const uint32_t before = set->sdPageReads();
  font.prefetch(kRegular, kana);
  EXPECT_EQ(10u, font.renders());
  EXPECT_LE(set->sdPageReads() - before, 10u + 1u);
  EXPECT_GT(set->sdPageReads(), before);
  // Every glyph of the fixture as flash mode draws it.
  const std::vector<uint32_t> codepoints = mappedCodepoints(serif[kRegular].bytes);
  ASSERT_GT(codepoints.size(), 250u);
  for (const uint32_t cp : codepoints) {
    expectDrawnAs(reference(serif[kRegular].bytes, cp, 14), font, kRegular, font.glyph(kRegular, cp));
    if (HasFailure()) return;
  }
  expectWrittenOnce(chip);
}

TEST_F(TtfFontSetTest, ACardReadErrorInACffCharStringDrawsTheGlyphAsMissingAndAsksAgain) {
  MemoryFile serif[4];
  serif[kRegular].bytes = tooLargeForFlashMode("NotoSerifJP-CffFlat.otf");
  SimNorFlash chip{kSdOnlyBytes};
  const auto set = openFamilies(chip, {serif}, busy);
  ASSERT_NE(nullptr, set);
  TtfFont& font = *set->font(0);
  ASSERT_TRUE(font.readsCard());
  // The charstring is the one read the card serves: a failed read must draw nothing, neither from the bytes of an
  // earlier window nor with a status of Ok, and so commit nothing to the glyph store.
  const std::vector<uint32_t> codepoints = mappedCodepoints(serif[kRegular].bytes);
  ASSERT_GT(codepoints.size(), 250u);
  serif[kRegular].failReads = true;
  for (size_t i = 0; i < 20; ++i) {
    const uint32_t cp = codepoints[i * 7];
    EXPECT_EQ(nullptr, font.glyph(kRegular, cp)) << "U+" << std::hex << cp;  // transient: not marked as missing
  }
  const uint32_t renders = font.renders();
  serif[kRegular].failReads = false;
  for (size_t i = 0; i < 20; ++i) {
    const uint32_t cp = codepoints[i * 7];
    expectDrawnAs(reference(serif[kRegular].bytes, cp, 14), font, kRegular, font.glyph(kRegular, cp));
    if (HasFailure()) return;
  }
  EXPECT_GT(font.renders(), renders);  // each was drawn now, none had been
  EXPECT_FALSE(set->ringMode());
}

TEST_F(TtfFontSetTest, ASubroutinizedCffKeepsItsSubroutinesInTheBlock) {
  MemoryFile serif[4];
  serif[kRegular].bytes = tooLargeForFlashMode("NotoSerifJP-Cff.otf");
  SimNorFlash chip{kSdOnlyBytes};
  const auto set = openFamilies(chip, {serif}, busy);
  ASSERT_NE(nullptr, set);
  ASSERT_TRUE(set->font(0)->readsCard());
  // From now on the card serves only the charstring data, in the 512-byte pages the cache reads: the global and
  // local subroutines, the font DICTs and everything else a glyph needs come from the block.
  const auto [dataStart, dataEnd] = charStringData(serif[kRegular].bytes);
  constexpr uint32_t kCachePage = ttf::SdPageCache::kPageBytes;
  serif[kRegular].readsFrom = dataStart / kCachePage * kCachePage;
  serif[kRegular].readsTo = (dataEnd + kCachePage - 1) / kCachePage * kCachePage;
  serif[kRegular].reads = 0;
  for (const uint32_t cp : mappedCodepoints(serif[kRegular].bytes)) {
    expectDrawnAs(reference(serif[kRegular].bytes, cp, 14), *set->font(0), kRegular, set->font(0)->glyph(kRegular, cp));
    if (HasFailure()) return;
  }
  EXPECT_GT(serif[kRegular].reads, 0u);
}

TEST_F(TtfFontSetTest, AChangedOtfFileIsInstalledOver) {
  MemoryFile cjk[4];
  cjk[kRegular].bytes = tooLargeForFlashMode("NotoSerifJP-CffFlat.otf");
  SimNorFlash chip{kSdOnlyBytes};
  ASSERT_NE(nullptr, openFamilies(chip, {cjk}, busy));
  EXPECT_EQ(1, busy);
  constexpr uint32_t kKanji = 0x6F22;
  // The same file in another directory: its stamp changed.
  cjk[kRegular].stamp ^= 1;
  auto set = openFamilies(chip, {cjk}, busy);
  ASSERT_NE(nullptr, set);
  EXPECT_EQ(2, busy);
  ASSERT_TRUE(set->font(0)->readsCard());
  expectDrawnAs(reference(cjk[kRegular].bytes, kKanji, 14), *set->font(0), kRegular,
                set->font(0)->glyph(kRegular, kKanji));
  set.reset();
  // Another font rewritten in its place, at the same size and time: its table directory tells it apart.
  cjk[kRegular].bytes = tooLargeForFlashMode("NotoSansJP-CffFlat.otf");
  set = openFamilies(chip, {cjk}, busy);
  ASSERT_NE(nullptr, set);
  EXPECT_EQ(3, busy);
  expectDrawnAs(reference(cjk[kRegular].bytes, kKanji, 14), *set->font(0), kRegular,
                set->font(0)->glyph(kRegular, kKanji));
  set.reset();
  ASSERT_NE(nullptr, openFamilies(chip, {cjk}, busy));
  EXPECT_EQ(3, busy);  // and kept from then on
  expectWrittenOnce(chip);
}

TEST_F(TtfFontSetTest, AFamilyOfTrueTypeAndCffStylesDrawsEachFromItsOwnOutlines) {
  MemoryFile mixed[4];
  mixed[kRegular].bytes = readFont("SourceSerif4Caption/SourceSerif4Caption-Regular.ttf");
  mixed[kBold].bytes = readFont("OpenDyslexic/OpenDyslexic-Bold.otf");
  const auto expectEachStylesOwn = [&](TtfFontSet& set) {
    TtfFont& font = *set.font(0);
    for (const uint32_t cp : {uint32_t{'A'}, uint32_t{'g'}, uint32_t{'W'}}) {
      const Reference regular = reference(mixed[kRegular].bytes, cp, 14);
      const Reference bold = reference(mixed[kBold].bytes, cp, 14);
      ASSERT_NE(regular.bitmap, bold.bitmap) << cp;
      expectDrawnAs(regular, font, kRegular, font.glyph(kRegular, cp));
      expectDrawnAs(bold, font, kBold, font.glyph(kBold, cp));
    }
  };
  {
    // Flash mode: both files whole.
    const auto set = openFamilies(flash, {mixed}, busy);
    ASSERT_NE(nullptr, set);
    EXPECT_FALSE(set->font(0)->readsCard());
    expectEachStylesOwn(*set);
  }
  // SD mode: the bold file too large for flash mode on 24 pages; each style's outlines read from its own file.
  mixed[kBold].bytes.resize(kSdOnlyBytes);
  SimNorFlash chip{kSdOnlyBytes};
  const auto set = openFamilies(chip, {mixed}, busy);
  ASSERT_NE(nullptr, set);
  ASSERT_TRUE(set->font(0)->readsCard());
  mixed[kRegular].reads = 0;
  mixed[kBold].reads = 0;
  expectEachStylesOwn(*set);
  EXPECT_GT(mixed[kRegular].reads, 0u);
  EXPECT_GT(mixed[kBold].reads, 0u);
  expectWrittenOnce(chip);
}

// --- SD mode: a failure for now (no memory, a card read) is never a reason to install ---

TEST_F(TtfFontSetTest, APlanWithoutMemoryAtTheOpenInstallsNothing) {
  MemoryFile cjk[4];
  cjk[kRegular].bytes = tooLargeForFlashMode("NotoSerifJP-CffFlat.otf");
  SimNorFlash chip{kSdOnlyBytes};
  ASSERT_NE(nullptr, openFamilies(chip, {cjk}, busy));
  const uint32_t erases = chip.totalSectorErases();
  // The open checks the file against its block through a plan, whose page cache the heap cannot hold this once: the
  // load fails for now, and the store stays as it is.
  refuseNextObjectBytes = ttf::CffBlock::planBytes();
  bool forNow = false;
  EXPECT_EQ(nullptr, openFamilies(chip, {cjk}, busy, kIdentitySet, &forNow));
  EXPECT_TRUE(forNow);
  EXPECT_EQ(1, busy);
  EXPECT_EQ(erases, chip.totalSectorErases());
  // With the memory back, the next load draws from the store as installed.
  const auto set = openFamilies(chip, {cjk}, busy);
  ASSERT_NE(nullptr, set);
  EXPECT_EQ(1, busy);
  expectDrawnAs(reference(cjk[kRegular].bytes, 0x6F22, 14), *set->font(0), kRegular,
                set->font(0)->glyph(kRegular, 0x6F22));
  expectWrittenOnce(chip);
}

TEST_F(TtfFontSetTest, ACardReadErrorAtTheOpenInstallsNothing) {
  // A CFF file whose CFF table cannot be read past its first sector, and a TrueType family whose files cannot be read
  // at all: neither load installs, both fail for now, and both draw once the card reads again.
  MemoryFile cjk[4];
  cjk[kRegular].bytes = tooLargeForFlashMode("NotoSerifJP-CffFlat.otf");
  SimNorFlash cffChip{kSdOnlyBytes};
  ASSERT_NE(nullptr, openFamilies(cffChip, {cjk}, busy));
  SimNorFlash trueTypeChip{kSdOnlyBytes};
  ASSERT_NE(nullptr, openFamilies(trueTypeChip, {files}, busy));
  ASSERT_EQ(2, busy);
  const uint32_t cffErases = cffChip.totalSectorErases();
  const uint32_t trueTypeErases = trueTypeChip.totalSectorErases();
  cjk[kRegular].readsTo = ttf::SdPageCache::kPageBytes;
  for (MemoryFile& file : files) file.failReads = true;
  bool forNow = false;
  EXPECT_EQ(nullptr, openFamilies(cffChip, {cjk}, busy, kIdentitySet, &forNow));
  EXPECT_TRUE(forNow);
  forNow = false;
  EXPECT_EQ(nullptr, openFamilies(trueTypeChip, {files}, busy, kIdentitySet, &forNow));
  EXPECT_TRUE(forNow);
  EXPECT_EQ(2, busy);
  EXPECT_EQ(cffErases, cffChip.totalSectorErases());
  EXPECT_EQ(trueTypeErases, trueTypeChip.totalSectorErases());
  cjk[kRegular].readsTo = UINT32_MAX;
  for (MemoryFile& file : files) file.failReads = false;
  const auto cff = openFamilies(cffChip, {cjk}, busy);
  const auto trueType = openFamilies(trueTypeChip, {files}, busy);
  ASSERT_NE(nullptr, cff);
  ASSERT_NE(nullptr, trueType);
  EXPECT_EQ(2, busy);
  expectDrawnAs(reference(cjk[kRegular].bytes, 0x6F22, 14), *cff->font(0), kRegular,
                cff->font(0)->glyph(kRegular, 0x6F22));
  expectDrawnAs(reference(files[kItalic].bytes, 'q', 14), *trueType->font(0), kItalic,
                trueType->font(0)->glyph(kItalic, 'q'));
  expectWrittenOnce(cffChip);
  expectWrittenOnce(trueTypeChip);
}

TEST_F(TtfFontSetTest, AKeptBlockThatCannotBeReadForNowIsNotErased) {
  // The file moved (its stamp changed), so the set is installed again; the block it would keep cannot be compared
  // this once, its DICT INDEXes made without the memory for their page cache. The install stops before any erase.
  MemoryFile cjk[4];
  cjk[kRegular].bytes = tooLargeForFlashMode("NotoSerifJP-CffFlat.otf");
  SimNorFlash chip{kSdOnlyBytes};
  ASSERT_NE(nullptr, openFamilies(chip, {cjk}, busy));
  const uint32_t erases = chip.totalSectorErases();
  cjk[kRegular].stamp ^= 1;
  refuseNextObjectBytes = ttf::CffBlock::readBytes();
  bool forNow = false;
  EXPECT_EQ(nullptr, openFamilies(chip, {cjk}, busy, kIdentitySet, &forNow));
  EXPECT_TRUE(forNow);
  EXPECT_EQ(erases, chip.totalSectorErases());
  // Back where it was, the file finds the store as it was installed.
  cjk[kRegular].stamp ^= 1;
  const int installs = busy;
  const auto set = openFamilies(chip, {cjk}, busy);
  ASSERT_NE(nullptr, set);
  EXPECT_EQ(installs, busy);
  EXPECT_EQ(erases, chip.totalSectorErases());
  expectDrawnAs(reference(cjk[kRegular].bytes, 0x3042, 14), *set->font(0), kRegular,
                set->font(0)->glyph(kRegular, 0x3042));
  expectWrittenOnce(chip);
}

TEST_F(TtfFontSetTest, APlanWithoutMemoryInAnInstallErasesNothingAndAsksForNoFewerFamilies) {
  // The first install of a family only SD mode fits: its block's plan finds no memory this once. Not "too large":
  // the load fails for now, nothing erased, and the manager loads the same set again later rather than fewer
  // families.
  MemoryFile cjk[4];
  cjk[kRegular].bytes = tooLargeForFlashMode("NotoSerifJP-CffFlat.otf");
  SimNorFlash chip{kSdOnlyBytes};
  refuseNextObjectBytes = ttf::CffBlock::planBytes();
  bool forNow = false;
  EXPECT_EQ(nullptr, openFamilies(chip, {cjk}, busy, kIdentitySet, &forNow));
  EXPECT_TRUE(forNow);
  EXPECT_EQ(0, busy);
  EXPECT_EQ(0u, chip.totalSectorErases());
  // A set that is too large is not a failure for now.
  SimNorFlash small{2 * kPage};
  forNow = true;
  EXPECT_EQ(nullptr, openFamilies(small, {cjk}, busy, kIdentitySet, &forNow));
  EXPECT_FALSE(forNow);
  const auto set = openFamilies(chip, {cjk}, busy);
  ASSERT_NE(nullptr, set);
  EXPECT_TRUE(set->font(0)->readsCard());
  expectWrittenOnce(chip);
}

TEST_F(TtfFontTest, ACffFileWithoutMemoryToPlanStaysListedAndOneWhoseLayoutCannotBeCountedIsNot) {
  // Discovery plans a CFF file's block to learn its size. Without the memory this once, the size is not known: the
  // family stays listed for its load to decide, rather than be dropped as too large until the next scan. With the
  // card failing past the file's first sector, the layout tables' script lists cannot be read (whether it has a CPac
  // room): not a font for now.
  MemoryFile cjk;
  cjk.bytes = tooLargeForFlashMode("NotoSerifJP-CffFlat.otf");
  const uint32_t fileBytes = static_cast<uint32_t>(cjk.bytes.size());
  refuseNextObjectBytes = ttf::CffBlock::planBytes();
  const ttf::FileProbe withoutMemory = ttf::probeFile(cjk.source());
  EXPECT_EQ(0, withoutMemory.style);
  EXPECT_EQ(ttf::kSdBytesUnknown, withoutMemory.sdBytes);
  EXPECT_TRUE(ttf::fitsStore(&fileBytes, &withoutMemory.sdBytes, 1, kSdOnlyBytes, 24));
  cjk.readsTo = ttf::SdPageCache::kPageBytes;
  EXPECT_EQ(-1, ttf::probeFile(cjk.source()).style);
  // A file too large for flash mode that can have no block is not listed; one that can, by its size.
  const uint32_t none = UINT32_MAX;
  EXPECT_FALSE(ttf::fitsStore(&fileBytes, &none, 1, kSdOnlyBytes, 24));
  cjk.readsTo = UINT32_MAX;
  const uint32_t planned = ttf::probeFile(cjk.source()).sdBytes;
  EXPECT_LT(planned, 64u * 1024);
  EXPECT_TRUE(ttf::fitsStore(&fileBytes, &planned, 1, kSdOnlyBytes, 24));
}

TEST_F(TtfFontSetTest, AnInstallWithoutMemoryForItsHeaderErasesNothingAndAsksForNoFewerFamilies) {
  // The set is installed; another set (the body family alone) is to be installed over it. The store's header, made as
  // the install begins, finds no memory this once: armed by onBusy, after the plan and before the install begins, so no
  // other header (the open's, of the same size) takes the refusal. Nothing is erased yet, so the load fails for now.
  ASSERT_NE(nullptr, openSet());
  const uint32_t erases = flash.totalSectorErases();
  TtfFontSet other(flash);
  ttf::FileSource sources[4];
  for (int s = 0; s < 4; ++s) sources[s] = files[s].source();
  const auto beforeTheInstall = [this] {
    ++busy;
    refuseNextObjectBytes = sizeof(glyphstore::Header);
  };
  EXPECT_FALSE(other.load(&sources, 1, kIdentityA, beforeTheInstall));
  EXPECT_TRUE(other.failedForNow());
  EXPECT_EQ(2, busy);
  EXPECT_EQ(0u, refuseNextObjectBytes);  // taken by the install's header
  EXPECT_EQ(erases, flash.totalSectorErases());
  // The store still holds the first set, whole.
  ttf::FileSource both[2][4];
  for (int s = 0; s < 4; ++s) {
    both[0][s] = files[s].source();
    if (!accent[s].bytes.empty()) both[1][s] = accent[s].source();
  }
  TtfFontSet same(flash);
  EXPECT_TRUE(same.load(both, 2, kIdentitySet, {}, TtfFontSet::Install::Never));
}

namespace {

// The first yield between install chunks makes the next nothrow new of a store header fail, once: past the install's
// own header, that is the open's after the install.
bool headerRefusalArmed = false;
void refuseTheNextHeaderOnce() {
  if (headerRefusalArmed) return;
  headerRefusalArmed = true;
  refuseNextObjectBytes = sizeof(glyphstore::Header);
}

}  // namespace

TEST_F(TtfFontSetTest, AnOpenWithoutMemoryAfterAReinstallFailsForNowAndTheNextLoadOpensTheSet) {
  MemoryFile cjk[4];
  cjk[kRegular].bytes = tooLargeForFlashMode("NotoSerifJP-CffFlat.otf");
  SimNorFlash chip{kSdOnlyBytes};
  ASSERT_NE(nullptr, openFamilies(chip, {cjk}, busy));
  // Another font written in its place: installed again. Its block differs from its first bytes on, so the kept check
  // yields nothing; the first copied chunk arms the refusal, and the open after the install finds no memory for the
  // header. The set is installed whole: the load fails for now, and the next opens it.
  cjk[kRegular].bytes = tooLargeForFlashMode("NotoSansJP-CffFlat.otf");
  headerRefusalArmed = false;
  TtfFont::Hooks hooks;
  hooks.yield = &refuseTheNextHeaderOnce;
  TtfFont::setHooks(hooks);
  bool forNow = false;
  EXPECT_EQ(nullptr, openFamilies(chip, {cjk}, busy, kIdentitySet, &forNow));
  TtfFont::setHooks({});
  EXPECT_TRUE(forNow);
  EXPECT_EQ(2, busy);
  EXPECT_TRUE(headerRefusalArmed);
  EXPECT_EQ(0u, refuseNextObjectBytes);  // taken by the open's header
  const auto set = openFamilies(chip, {cjk}, busy);
  ASSERT_NE(nullptr, set);
  EXPECT_EQ(2, busy);
  expectDrawnAs(reference(cjk[kRegular].bytes, 0x6F22, 14), *set->font(0), kRegular,
                set->font(0)->glyph(kRegular, 0x6F22));
  expectWrittenOnce(chip);
}

// --- Synthetic bold (spec 7.1) ---

TEST_F(TtfFontTest, ARegularOnlyFamilyDrawsBoldEmboldenedItalicSlantedAndBoldItalicBoth) {
  for (int s = 1; s < 4; ++s) files[s].bytes.clear();
  const auto font = open();
  ASSERT_NE(nullptr, font);
  const bool bolds[4] = {false, true, false, true};
  const bool slants[4] = {false, false, true, true};
  for (uint8_t s = 0; s < 4; ++s) {
    EXPECT_EQ(bolds[s], font->emboldened(s)) << int{s};
    EXPECT_EQ(slants[s], font->slanted(s)) << int{s};
  }
  ASSERT_NE(nullptr, font->font(kBold));
  ASSERT_NE(nullptr, font->font(kItalic));
  ASSERT_NE(nullptr, font->font(kBoldItalic));
  EXPECT_FALSE(font->font(kItalic)->data->provider->hasNativeItalic(kItalic));
  EXPECT_FALSE(font->font(kBoldItalic)->data->provider->hasNativeItalic(kBoldItalic));
  EXPECT_NE(font->font(kRegular), font->font(kBold));
  EXPECT_NE(font->font(kRegular), font->font(kItalic));
  EXPECT_NE(font->font(kRegular), font->font(kBoldItalic));
  const std::vector<uint8_t>& regular = files[kRegular].bytes;
  expectDrawnAs(emboldened(regular, 'W', 14), *font, kBold, font->glyph(kBold, 'W'));
  expectDrawnAs(slanted(regular, 'W', 14), *font, kItalic, font->glyph(kItalic, 'W'));
  expectDrawnAs(slanted(regular, 'W', 14, true), *font, kBoldItalic, font->glyph(kBoldItalic, 'W'));
  expectDrawnAs(reference(regular, 'W', 14), *font, kRegular, font->glyph(kRegular, 'W'));
}

/// The style choice, run again on a family that has made it (a reopen after an install does not, today; a future one
/// might).
struct TtfFontTestAccess {
  static void chooseAgain(TtfFont& font) { font.chooseSynthetic(); }
  static bool draws(const TtfFont& font, const uint8_t style) { return font.draws(style); }
  static uint8_t source(const TtfFont& font, const uint8_t style) { return font.source_[style]; }
  /// What firmware that drew nothing for U+FFFD left in the store: `cp` marked as not in the font.
  static bool markMissing(TtfFont& font, const uint8_t style, const uint32_t cp) {
    uint32_t key = 0;
    return font.storeKey(font.body_, style, cp, &key) &&
           font.set_.store_.markNoGlyph(key) == FlashGlyphStore::Commit::Stored;
  }
};

TEST_F(TtfFontTest, ChoosingSyntheticStylesAgainGivesTheSameChoice) {
  // A regular-only family: the first choice sets source_[2] to the regular, and a second must not read that as an
  // italic file (draws(2)), or bold italic would be drawn from file slot 0xFF.
  for (int s = 1; s < 4; ++s) files[s].bytes.clear();
  const auto font = open();
  ASSERT_NE(nullptr, font);
  uint8_t before[4];
  for (uint8_t s = 0; s < 4; ++s) before[s] = TtfFontTestAccess::source(*font, s);
  TtfFontTestAccess::chooseAgain(*font);
  for (uint8_t s = 0; s < 4; ++s) EXPECT_EQ(before[s], TtfFontTestAccess::source(*font, s)) << int{s};
  EXPECT_TRUE(TtfFontTestAccess::draws(*font, kBoldItalic));
  EXPECT_TRUE(font->emboldened(kBoldItalic));
  EXPECT_TRUE(font->slanted(kBoldItalic));
}

TEST_F(TtfFontTest, BoldItalicIsEmboldenedFromTheItalicWhenThereIsOne) {
  files[kBold].bytes.clear();
  files[kBoldItalic].bytes.clear();
  const auto font = open();
  ASSERT_NE(nullptr, font);
  EXPECT_TRUE(font->synthetic(kBold));
  EXPECT_TRUE(font->synthetic(kBoldItalic));
  ASSERT_NE(nullptr, font->font(kBoldItalic));
  EXPECT_TRUE(font->font(kBoldItalic)->data->provider->hasNativeItalic(kBoldItalic));
  for (uint8_t s = 0; s < 4; ++s) EXPECT_FALSE(font->slanted(s)) << int{s};
  expectDrawnAs(emboldened(files[kRegular].bytes, 'W', 14), *font, kBold, font->glyph(kBold, 'W'));
  expectDrawnAs(emboldened(files[kItalic].bytes, 'W', 14), *font, kBoldItalic, font->glyph(kBoldItalic, 'W'));
  expectDrawnAs(reference(files[kItalic].bytes, 'W', 14), *font, kItalic, font->glyph(kItalic, 'W'));
}

TEST_F(TtfFontTest, NativeBoldItalicCanUseRegularWhenThereIsNoBoldFile) {
  files[kBold].bytes.clear();
  const auto font = open();
  ASSERT_NE(nullptr, font);
  ASSERT_EQ(nullptr, font->font(kBold));
  ASSERT_NE(nullptr, font->font(kBoldItalic));
  const EpdFontFamily family(font->font(0), font->font(1), font->font(2), font->font(3));
  const auto* data = family.getData(EpdFontFamily::BOLD_ITALIC);
  ASSERT_NE(nullptr, data->provider);
  EXPECT_TRUE(data->provider->hasNativeItalic(kBoldItalic));
  EXPECT_EQ(family.getData(EpdFontFamily::REGULAR), family.getData(EpdFontFamily::BOLD));
}

TEST_F(TtfFontTest, AFamilyWithABoldFileIsNeverEmboldened) {
  // Spec 7.1's first row, and 7.4's fourth: a bold file and no bold italic one, with a real italic. synthetic() covers
  // the slant too, so nothing is drawn from another style's file. Bold italic falls back as it always has, to the real
  // upright Bold.
  files[kBoldItalic].bytes.clear();
  const auto font = open();
  ASSERT_NE(nullptr, font);
  for (uint8_t style = 0; style < 4; ++style) EXPECT_FALSE(font->synthetic(style)) << int{style};
  EXPECT_EQ(nullptr, font->font(kBoldItalic));
  const EpdFontFamily family(font->font(0), font->font(1), font->font(2), font->font(3));
  const EpdGlyphRef boldItalic = family.getGlyph('W', EpdFontFamily::BOLD_ITALIC);
  ASSERT_TRUE(boldItalic);
  EXPECT_EQ(reference(files[kBold].bytes, 'W', 14).metrics.advanceX, boldItalic.advanceX);
}

TEST_F(TtfFontTest, ABoldFileServingAsTheRegularIsNotEmboldenedAgain) {
  // Spec 7.1's second row: a family of one bold file, which assignStyles moves to the regular slot. Its face says bold.
  const std::pair<const char*, const uint8_t*> families[] = {
      {"SourceSerif4Caption/SourceSerif4Caption-Bold.ttf", kIdentityA},
      {"OpenDyslexic/OpenDyslexic-Bold.otf", kIdentityB}};
  for (const auto& [name, identity] : families) {
    files[kRegular].bytes = readFont(name);
    for (int s = 1; s < 4; ++s) files[s].bytes.clear();
    const auto font = open(identity);
    ASSERT_NE(nullptr, font) << name;
    EXPECT_FALSE(font->synthetic(kBold)) << name;
    EXPECT_EQ(nullptr, font->font(kBold)) << name;
    EXPECT_TRUE(font->slanted(kItalic)) << name;
    // Bold only by its face: bold italic falls back to the slanted face (EpdFontFamily::getFont).
    EXPECT_EQ(nullptr, font->font(kBoldItalic)) << name;
  }
}

TEST_F(TtfFontTest, ASingleHeavyFaceIsNotEmboldened) {
  // Spec 7.1's third row: Inter Bold's head.macStyle says regular; its OS/2 weight, 700, says bold.
  files[kRegular].bytes = readFont("Inter/Inter-Bold.ttf");
  for (int s = 1; s < 4; ++s) files[s].bytes.clear();
  const auto font = open();
  ASSERT_NE(nullptr, font);
  EXPECT_FALSE(font->synthetic(kBold));
  EXPECT_EQ(nullptr, font->font(kBold));
}

TEST_F(TtfFontTest, AnOtfFamilyIsEmboldenedAsATrueTypeOne) {
  files[kRegular].bytes = readFont("OpenDyslexic/OpenDyslexic-Regular.otf");
  files[kItalic].bytes = readFont("OpenDyslexic/OpenDyslexic-Italic.otf");
  files[kBold].bytes.clear();
  files[kBoldItalic].bytes.clear();
  const auto font = open();
  ASSERT_NE(nullptr, font);
  EXPECT_TRUE(font->synthetic(kBold));
  EXPECT_TRUE(font->synthetic(kBoldItalic));
  expectDrawnAs(emboldened(files[kRegular].bytes, 'W', 14), *font, kBold, font->glyph(kBold, 'W'));
  expectDrawnAs(emboldened(files[kItalic].bytes, 'W', 14), *font, kBoldItalic, font->glyph(kBoldItalic, 'W'));
  // OpenDyslexic's one kern lookup widens "!" and its like before a space: the bold kerns by the regular's pairs.
  const int8_t widened = font->kerning(kRegular, '!', ' ');
  EXPECT_GT(widened, 0);
  EXPECT_EQ(widened, font->kerning(kBold, '!', ' '));
}

TEST_F(TtfFontTest, SyntheticBoldIsStoredUnderTheBoldStyleAndServesTheNextBoot) {
  for (int s = 1; s < 4; ++s) files[s].bytes.clear();
  {
    const auto font = open();
    ASSERT_NE(nullptr, font);
    ASSERT_NE(nullptr, font->glyph(kBold, 'W'));
    ASSERT_NE(nullptr, font->glyph(kRegular, 'W'));
    EXPECT_EQ(2u, font->renders());  // the regular's key is not the bold's
  }
  const auto font = open();
  ASSERT_NE(nullptr, font);
  expectDrawnAs(emboldened(files[kRegular].bytes, 'W', 14), *font, kBold, font->glyph(kBold, 'W'));
  expectDrawnAs(reference(files[kRegular].bytes, 'W', 14), *font, kRegular, font->glyph(kRegular, 'W'));
  EXPECT_EQ(0u, font->renders());
  EXPECT_EQ(2u, font->storeHits());
}

TEST_F(TtfFontTest, SyntheticBoldKernsAsItsFileAndIsWiderByItsStrength) {
  useBuiltFont(kernedBoxes());
  const auto font = open();
  ASSERT_NE(nullptr, font);
  EXPECT_TRUE(font->synthetic(kBold));
  // Every glyph is the same amount wider: the bold kerns by the regular's pairs, looked up once for both.
  EXPECT_EQ(-47, font->kerning(kRegular, 'A', 'B'));
  EXPECT_EQ(-47, font->kerning(kBold, 'A', 'B'));
  EXPECT_EQ(1u, font->kernLookups());
  const EpdGlyph* regular = font->glyph(kRegular, 'A');
  const EpdGlyph* bold = font->glyph(kBold, 'A');
  ASSERT_NE(nullptr, regular);
  ASSERT_NE(nullptr, bold);
  // The advance grows by the strength, from 26.6 to 12.4 as FreeType rounds it; the left side bearing and the
  // baseline stay (spec 7.2).
  EXPECT_EQ(regular->advanceX + (ttf::emboldenStrength(ttf::ppemFromPoints(14)).x + 2) / 4, bold->advanceX);
  EXPECT_EQ(regular->left, bold->left);
  EXPECT_EQ(regular->top, bold->top);
}

TEST_F(TtfFontTest, SyntheticBoldDrawsEveryGlyphAtTheLargestNativeSize) {
  // An emboldened glyph is wider than its file's plan allows for: the scratch block has room for the growth at the
  // largest size, for TrueType outlines and CFF ones.
  const auto expectEveryGlyph = [this](const std::vector<uint8_t>& regular, const uint8_t* identity,
                                       const uint32_t first, const uint32_t last, const size_t atLeast) {
    files[kRegular].bytes = regular;
    for (int s = 1; s < 4; ++s) files[s].bytes.clear();
    const auto font = open(identity);
    ASSERT_NE(nullptr, font);
    const EpdFont* fonts[4] = {};
    ASSERT_TRUE(font->nativeFonts(font->maxNativePx(), fonts));
    ASSERT_NE(nullptr, fonts[kBold]);
    // What the regular draws at this size: a glyph past the output region's 4 KB is not drawn in any style. A
    // default-ignorable codepoint draws as nothing in every style.
    std::vector<uint32_t> codepoints;
    for (const uint32_t cp : mappedCodepoints(regular)) {
      if (cp >= first && cp <= last && !utf8IsDefaultIgnorable(cp) && nativeGlyph(fonts[kRegular], cp)) {
        codepoints.push_back(cp);
      }
    }
    ASSERT_GT(codepoints.size(), atLeast);
    const uint32_t ppem = px(font->maxNativePx());
    for (const uint32_t cp : codepoints) {
      expectDrawnAs(emboldenedAt(regular, cp, ppem), *font, kBold, nativeGlyph(fonts[kBold], cp));
      if (HasFailure()) {
        ADD_FAILURE() << "U+" << std::hex << cp;
        return;
      }
    }
  };
  expectEveryGlyph(readFont("SourceSerif4Caption/SourceSerif4Caption-Regular.ttf"), kIdentityA, 0x21, 0x24F, 300);
  if (HasFailure()) return;
  expectEveryGlyph(readFixture("NotoSansJP-CffFlat.otf"), kIdentityB, 0x20, 0xFFFF, 250);
}

TEST_F(TtfFontTest, SyntheticBoldDrawsAGlyphTooLargeToEmboldenUnemboldened) {
  // At the largest native size the 4 KB output region decides: a glyph that fits as the regular does not once
  // emboldened. It is drawn unemboldened, as before synthetic bold, never marked missing (spec 7.2).
  // Ubuntu Regular alone: at its largest native size, 120 px, the DZ with caron (U+01C4) fits as the regular does and
  // not emboldened. Source Serif 4 Caption has no such glyph.
  files[kRegular].bytes = readFont("Ubuntu/Ubuntu-Regular.ttf");
  for (int s = 1; s < 4; ++s) files[s].bytes.clear();
  const auto font = open();
  ASSERT_NE(nullptr, font);
  ASSERT_TRUE(font->synthetic(kBold));
  const uint32_t ppem = px(font->maxNativePx());
  const std::vector<uint8_t>& regular = files[kRegular].bytes;
  // The glyphs that load but do not embolden, found with the rasterizer on its own.
  std::vector<uint32_t> tooLarge;
  {
    FontBytes bytes(regular.data(), static_cast<uint32_t>(regular.size()));
    ttf::Face face;
    ASSERT_EQ(ttf::FaceStatus::Ok, ttf::parseFace(bytes, &face));
    ttf::Rasterizer rasterizer;
    ASSERT_TRUE(rasterizer.allocate(ttf::planScratch(face, static_cast<uint32_t>(TtfFont::kMaxNativePx) << 6, true)));
    for (const uint32_t cp : mappedCodepoints(regular)) {
      EpdGlyph metrics{};
      if (rasterizer.load(bytes, face, ttf::glyphIndex(bytes, face, cp), ppem, &metrics) != ttf::Status::Ok) continue;
      if (rasterizer.embolden(ttf::emboldenStrength(ppem), &metrics) == ttf::Status::Unsupported) {
        tooLarge.push_back(cp);
      }
    }
  }
  ASSERT_FALSE(tooLarge.empty());
  const EpdFont* fonts[4] = {};
  ASSERT_TRUE(font->nativeFonts(font->maxNativePx(), fonts));
  ASSERT_NE(nullptr, fonts[kBold]);
  for (const uint32_t cp : tooLarge) {
    // The bold style's glyph is the regular weight's, drawn under the bold key.
    expectDrawnAs(referenceAt(regular, cp, ppem), *font, kBold, nativeGlyph(fonts[kBold], cp));
    if (HasFailure()) {
      ADD_FAILURE() << "U+" << std::hex << cp;
      return;
    }
  }
  // A glyph that fits is still emboldened.
  expectDrawnAs(emboldenedAt(regular, 'W', ppem), *font, kBold, nativeGlyph(fonts[kBold], 'W'));
}

// --- Font Weight (docs/design/font-weight.md) ---

TEST_F(TtfFontTest, AWeightIsDrawnInEveryStyleAndWidensTheAdvance) {
  const auto font = open();
  ASSERT_NE(nullptr, font);
  const uint32_t ppem = ttf::ppemFromPoints(14);
  for (uint8_t weight = 1; weight <= ttf::kMaxWeight; ++weight) {
    ASSERT_TRUE(font->setBodySize(14, weight));
    EXPECT_EQ(weight, font->bodyWeight());
    for (uint8_t style = 0; style < 4; ++style) {
      for (const uint32_t cp : {uint32_t{'a'}, uint32_t{'W'}, uint32_t{0xE9}, uint32_t{0x2014}}) {
        SCOPED_TRACE(testing::Message() << "step " << int{weight} << " style " << int{style} << " U+" << std::hex
                                        << cp);
        const EpdGlyph* drawn = font->glyph(style, cp);
        expectDrawnAs(drawnGlyph(files[style].bytes, false, cp, ppem, false, weight), *font, style, drawn);
        const Reference plain = referenceAt(files[style].bytes, cp, ppem);
        EXPECT_EQ(plain.metrics.advanceX + (ttf::drawnStrength(ppem, false, weight).x + 2) / 4, drawn->advanceX);
      }
      // A space too: the words keep their distance.
      const int32_t space =
          referenceAt(files[style].bytes, 'n', ppem).metrics.advanceX - font->glyph(style, 'n')->advanceX;
      ASSERT_TRUE(font->setBodySize(14));
      const int32_t before = font->glyph(style, ' ')->advanceX;
      ASSERT_TRUE(font->setBodySize(14, weight));
      EXPECT_EQ(before - space, font->glyph(style, ' ')->advanceX);
    }
  }
  EXPECT_FALSE(font->setBodySize(14, ttf::kMaxWeight + 1));
  EXPECT_EQ(ttf::kMaxWeight, font->bodyWeight());  // unchanged
}

TEST_F(TtfFontTest, LettersOfOneHeightStayLevelAtEveryWeight) {
  // The growth raises every top. The fitter's lines rise with it, or flat letters would go to another row than round
  // ones; at 18 pt and step 3 the row of 'o' is past the reach of 'x', so both take the lower one.
  const auto font = open();
  ASSERT_NE(nullptr, font);
  for (const uint8_t points : {10, 12, 14, 16, 18}) {
    for (uint8_t weight = 0; weight <= ttf::kMaxWeight; ++weight) {
      ASSERT_TRUE(font->setBodySize(points, weight));
      for (const char* letters : {"xzvuoea", "HETZ"}) {
        const int16_t top = font->glyph(kRegular, letters[0])->top;
        for (const char* c = letters; *c; ++c) {
          EXPECT_EQ(top, font->glyph(kRegular, *c)->top) << *c << " at " << int{points} << " pt, step " << int{weight};
        }
      }
    }
  }
}

TEST_F(TtfFontTest, EachWeightHasItsOwnGlyphsInTheStoreAndTheLineStays) {
  const EpdGlyph plainMetrics = reference(files[kRegular].bytes, 'M', 14).metrics;
  {
    const auto font = open();
    ASSERT_NE(nullptr, font);
    const EpdGlyph* plain = font->glyph(kRegular, 'M');
    const EpdFontData before = *font->font(kRegular)->data;
    ASSERT_TRUE(font->setBodySize(14, 2));
    const EpdGlyph* heavier = font->glyph(kRegular, 'M');
    ASSERT_NE(nullptr, heavier);
    EXPECT_NE(plain, heavier);
    EXPECT_GT(heavier->advanceX, plainMetrics.advanceX);
    EXPECT_EQ(before.advanceY, font->font(kRegular)->data->advanceY);
    EXPECT_EQ(before.ascender, font->font(kRegular)->data->ascender);
    EXPECT_EQ(before.descender, font->font(kRegular)->data->descender);
    ASSERT_TRUE(font->setBodySize(14));
    EXPECT_EQ(plain, font->glyph(kRegular, 'M'));  // still stored under its own weight
    EXPECT_EQ(2u, font->renders());
  }
  // The next boot reads both from the store.
  const auto font = open();
  ASSERT_NE(nullptr, font);
  expectDrawnAs(reference(files[kRegular].bytes, 'M', 14), *font, kRegular, font->glyph(kRegular, 'M'));
  ASSERT_TRUE(font->setBodySize(14, 2));
  expectDrawnAs(drawnGlyph(files[kRegular].bytes, false, 'M', ttf::ppemFromPoints(14), false, 2), *font, kRegular,
                font->glyph(kRegular, 'M'));
  EXPECT_EQ(0u, font->renders());
}

TEST_F(TtfFontTest, ANativeSizeIsHeldAtItsOwnWeight) {
  // The reader's headings are drawn at the body's weight; the UI's borrowed characters, at the same size, at none.
  const auto font = open();
  ASSERT_NE(nullptr, font);
  ASSERT_TRUE(font->setBodySize(14, 3));
  const EpdFont* heading[4] = {};
  const EpdFont* ui[4] = {};
  ASSERT_TRUE(font->nativeFonts(20, heading, nullptr, font->bodyWeight()));
  ASSERT_TRUE(font->nativeFonts(20, ui));
  EXPECT_NE(heading[kRegular], ui[kRegular]);
  EXPECT_EQ(2u, font->nativeSizeCount());
  expectDrawnAs(drawnGlyph(files[kRegular].bytes, false, 'R', px(20), false, 3), *font, kRegular,
                nativeGlyph(heading[kRegular], 'R'));
  expectDrawnAs(referenceAt(files[kRegular].bytes, 'R', px(20)), *font, kRegular, nativeGlyph(ui[kRegular], 'R'));
  EXPECT_FALSE(font->nativeFonts(20, ui, nullptr, ttf::kMaxWeight + 1));
  // With every size held, only one of the same weight stands in for another.
  for (uint8_t i = 0; font->nativeSizeCount() < TtfFont::kMaxNativeSizes; ++i) {
    ASSERT_TRUE(font->nativeFonts(static_cast<uint8_t>(30 + i), heading, nullptr, 3));
  }
  uint32_t served = 0;
  ASSERT_TRUE(font->nativeFonts(31, ui, &served));
  EXPECT_EQ(px(20), served);
  EXPECT_FALSE(font->nativeFonts(31, ui, &served, 1));
}

TEST_F(TtfFontTest, SyntheticStylesTakeTheWeightOnTopOfTheirOwn) {
  for (int s = 1; s < 4; ++s) files[s].bytes.clear();
  const auto font = open();
  ASSERT_NE(nullptr, font);
  ASSERT_TRUE(font->synthetic(kBold));
  ASSERT_TRUE(font->setBodySize(14, 2));
  const uint32_t ppem = ttf::ppemFromPoints(14);
  expectDrawnAs(drawnGlyph(files[kRegular].bytes, false, 'W', ppem, true, 2), *font, kBold, font->glyph(kBold, 'W'));
  const auto inkOf = [&](const uint8_t style) {
    const std::vector<uint8_t> bitmap = bitmapOf(*font, style, font->glyph(style, 'W'));
    uint32_t ink = 0;
    for (const uint8_t b : bitmap) ink += (b >> 6) + (b >> 4 & 3) + (b >> 2 & 3) + (b & 3);
    return ink;
  };
  EXPECT_GT(inkOf(kBold), inkOf(kRegular));  // bold still stands out
  // The italic leans at the weight: as wide an advance as the upright's.
  EXPECT_EQ(font->glyph(kRegular, 'W')->advanceX, font->glyph(kItalic, 'W')->advanceX);
}

TEST_F(TtfFontTest, AChineseCharacterKeepsItsAdvanceAtEveryWeight) {
  files[kRegular].bytes = readFixture("NotoSerifJP-CffFlat.otf");
  for (int s = 1; s < 4; ++s) files[s].bytes.clear();
  const auto font = open();
  ASSERT_NE(nullptr, font);
  const std::vector<uint8_t>& file = files[kRegular].bytes;
  const uint32_t ppem = ttf::ppemFromPoints(14);
  std::vector<uint32_t> characters;
  for (const uint32_t cp : mappedCodepoints(file)) {
    if (utf8IsCjkBreakable(cp) && characters.size() < 60) characters.push_back(cp);
  }
  ASSERT_GE(characters.size(), 30u);
  for (const uint8_t weight : {1, 3}) {
    ASSERT_TRUE(font->setBodySize(14, weight));
    for (const uint32_t cp : characters) {
      SCOPED_TRACE(testing::Message() << "step " << int{weight} << " U+" << std::hex << cp);
      const Reference plain = referenceAt(file, cp, ppem);
      const Reference want = drawnGlyph(file, false, cp, ppem, false, weight, true);
      EXPECT_EQ(plain.metrics.advanceX, want.metrics.advanceX);
      expectDrawnAs(want, *font, kRegular, font->glyph(kRegular, cp));
      // In synthetic bold the advance grows by the bold's strength, as it did.
      EXPECT_EQ(emboldenedAt(file, cp, ppem).metrics.advanceX, font->glyph(kBold, cp)->advanceX);
    }
  }
}

TEST_F(TtfFontTest, AGlyphTooLargeForTheWeightIsDrawnWithoutIt) {
  // As a glyph too large to embolden: never marked missing. At the largest native size the output region decides.
  files[kRegular].bytes = readFont("Ubuntu/Ubuntu-Regular.ttf");
  for (int s = 1; s < 4; ++s) files[s].bytes.clear();
  const auto font = open();
  ASSERT_NE(nullptr, font);
  const std::vector<uint8_t>& file = files[kRegular].bytes;
  const uint32_t ppem = px(font->maxNativePx());
  const ttf::Strength strength = ttf::drawnStrength(ppem, false, ttf::kMaxWeight);
  std::vector<uint32_t> tooLarge;
  {
    FontBytes bytes(file.data(), static_cast<uint32_t>(file.size()));
    ttf::Face face;
    ASSERT_EQ(ttf::FaceStatus::Ok, ttf::parseFace(bytes, &face));
    ttf::Rasterizer rasterizer;
    ASSERT_TRUE(
        rasterizer.allocate(ttf::planScratch(face, px(TtfFont::kMaxNativePx), false, false, false, ttf::kMaxWeight)));
    for (const uint32_t cp : mappedCodepoints(file)) {
      EpdGlyph metrics{};
      if (rasterizer.load(bytes, face, ttf::glyphIndex(bytes, face, cp), ppem, &metrics) != ttf::Status::Ok) continue;
      if (rasterizer.embolden(strength, &metrics) == ttf::Status::Unsupported) tooLarge.push_back(cp);
    }
  }
  ASSERT_FALSE(tooLarge.empty());
  const EpdFont* fonts[4] = {};
  ASSERT_TRUE(font->nativeFonts(font->maxNativePx(), fonts, nullptr, ttf::kMaxWeight));
  for (const uint32_t cp : tooLarge) {
    SCOPED_TRACE(testing::Message() << "U+" << std::hex << cp);
    expectDrawnAs(referenceAt(file, cp, ppem), *font, kRegular, nativeGlyph(fonts[kRegular], cp));
  }
  expectDrawnAs(drawnGlyph(file, false, 'W', ppem, false, ttf::kMaxWeight), *font, kRegular,
                nativeGlyph(fonts[kRegular], 'W'));
}

// What a synthetic style costs: its fonts in each size, as a style with a file costs, and no file of its own.
TEST_F(TtfFontTest, ASyntheticStyleCostsItsFontsAndNoFile) {
  Font built = kernedBoxes();
  built.extraTables.clear();  // no kerning: nothing else a style holds differs between them
  const uint8_t* const identities[] = {kIdentityA, kIdentityB};
  size_t family[2] = {};
  size_t native[2] = {};
  for (int i = 0; i < 2; ++i) {
    built.macStyle = i == 0 ? 3 : 0;  // declared bold italic, then regular: the second draws three styles synthetically
    useBuiltFont(built);
    ASSERT_NE(nullptr, open(identities[i]));  // installed: what an install or the first mapping keeps is not counted
    const size_t before = heapBytesHeld;
    const auto font = open(identities[i]);
    ASSERT_NE(nullptr, font);
    family[i] = heapBytesHeld - before;
    const EpdFont* fonts[4] = {};
    const size_t beforeNative = heapBytesHeld;
    ASSERT_TRUE(font->nativeFonts(40, fonts));
    native[i] = heapBytesHeld - beforeNative;
    EXPECT_EQ(i == 1, fonts[kBold] != nullptr);
    EXPECT_EQ(i == 1, fonts[kItalic] != nullptr);
  }
  std::printf("[  heap    ] a one-file family without and with synthetic styles: %zu/%zu B; a native size: %zu/%zu B\n",
              family[0], family[1], native[0], native[1]);
  EXPECT_GT(family[1], family[0]);
  EXPECT_LT(family[1] - family[0], 768u);
  EXPECT_GT(native[1], native[0]);
  EXPECT_LT(native[1] - native[0], 768u);
}

TEST_F(TtfFontSetTest, SyntheticBoldInSdModeIsDrawnFromTheRegularFile) {
  // A synthetic style has no style block of its own: it maps its file's, and reads that file's outlines from the card.
  MemoryFile serif[4];
  serif[kRegular].bytes = tooLargeForFlashMode("NotoSerifJP-CffFlat.otf");
  SimNorFlash chip{kSdOnlyBytes};
  const auto set = openFamilies(chip, {serif}, busy);
  ASSERT_NE(nullptr, set);
  TtfFont& font = *set->font(0);
  ASSERT_TRUE(font.readsCard());
  ASSERT_TRUE(font.synthetic(kBold));
  const char* const kana =
      "\xE3\x81\x82\xE3\x81\x84\xE3\x81\x86\xE3\x81\x88\xE3\x81\x8A\xE3\x81\x8B\xE3\x81\x8D"
      "\xE3\x81\x8F\xE3\x81\x91\xE3\x81\x93";  // あいうえおかきくけこ
  const uint32_t before = set->sdPageReads();
  font.prefetch(kBold, kana);
  EXPECT_EQ(10u, font.renders());
  EXPECT_GT(set->sdPageReads(), before);
  EXPECT_LE(set->sdPageReads() - before, 10u + 1u);  // a page for each charstring, and the one the last runs into
  for (const uint32_t cp : {0x3042u, 0x3044u, 0x3046u, 0x3048u, 0x304Au, 0x304Bu, 0x304Du, 0x304Fu, 0x3051u, 0x3053u}) {
    expectDrawnAs(emboldened(serif[kRegular].bytes, cp, 14), font, kBold, font.glyph(kBold, cp));
  }
  EXPECT_EQ(10u, font.renders());  // stored by the batch
  expectDrawnAs(reference(serif[kRegular].bytes, 0x3042, 14), font, kRegular, font.glyph(kRegular, 0x3042));
  expectWrittenOnce(chip);
}

// --- Synthetic italic (spec 7.4) ---

TEST_F(TtfFontTest, ARegularAndBoldFamilyDrawsItalicAndBoldItalicSlanted) {
  files[kItalic].bytes.clear();
  files[kBoldItalic].bytes.clear();
  const auto font = open();
  ASSERT_NE(nullptr, font);
  const bool slants[4] = {false, false, true, true};
  for (uint8_t s = 0; s < 4; ++s) {
    EXPECT_FALSE(font->emboldened(s)) << int{s};
    EXPECT_EQ(slants[s], font->slanted(s)) << int{s};
  }
  expectDrawnAs(slanted(files[kRegular].bytes, 'W', 14), *font, kItalic, font->glyph(kItalic, 'W'));
  expectDrawnAs(slanted(files[kBold].bytes, 'W', 14), *font, kBoldItalic, font->glyph(kBoldItalic, 'W'));
  // The family's fallback for a style it lacks serves the advance of the file it falls back to.
  const EpdFontFamily family(font->font(kRegular), font->font(kBold), font->font(kItalic), font->font(kBoldItalic));
  const EpdGlyphRef italic = family.getGlyph('W', EpdFontFamily::ITALIC);
  const EpdGlyphRef boldItalic = family.getGlyph('W', EpdFontFamily::BOLD_ITALIC);
  ASSERT_TRUE(italic);
  ASSERT_TRUE(boldItalic);
  EXPECT_EQ(reference(files[kRegular].bytes, 'W', 14).metrics.advanceX, italic.advanceX);
  EXPECT_EQ(reference(files[kBold].bytes, 'W', 14).metrics.advanceX, boldItalic.advanceX);
}

TEST_F(TtfFontTest, AnItalicFileServingAsTheRegularIsNotSlantedAgain) {
  const char* const names[] = {"SourceSerif4Caption/SourceSerif4Caption-It.ttf", "NotoSans/NotoSans-Italic.ttf"};
  const uint8_t* const identities[] = {kIdentityA, kIdentityB};
  for (int i = 0; i < 2; ++i) {
    files[kRegular].bytes = readFont(names[i]);
    for (int s = 1; s < 4; ++s) files[s].bytes.clear();
    const auto font = open(identities[i]);
    ASSERT_NE(nullptr, font) << names[i];
    EXPECT_FALSE(font->slanted(kItalic)) << names[i];
    EXPECT_EQ(nullptr, font->font(kItalic)) << names[i];
    EXPECT_TRUE(font->emboldened(kBold)) << names[i];
    EXPECT_TRUE(font->emboldened(kBoldItalic)) << names[i];
    expectDrawnAs(emboldened(files[kRegular].bytes, 'W', 14), *font, kBoldItalic, font->glyph(kBoldItalic, 'W'));
  }
}

TEST_F(TtfFontTest, AFaceWhoseFsSelectionSaysItalicOrObliqueIsNotSlanted) {
  const uint16_t selections[] = {1, static_cast<uint16_t>(1u << 9)};
  const uint8_t* const identities[] = {kIdentityA, kIdentityB};
  for (int i = 0; i < 2; ++i) {
    Font built = kernedBoxes();
    built.os2 = true;
    built.os2Selection = selections[i];
    useBuiltFont(built);
    const auto font = open(identities[i]);
    ASSERT_NE(nullptr, font) << i;
    EXPECT_FALSE(font->slanted(kItalic)) << i;
    EXPECT_EQ(nullptr, font->font(kItalic)) << i;
    EXPECT_TRUE(font->emboldened(kBold)) << i;
  }
}

TEST_F(TtfFontTest, AFaceFlaggedItalicOnlyByItsAngleIsNotSlanted) {
  // OpenDyslexic Italic: macStyle 0, fsSelection 0xC0, post.italicAngle -15.
  files[kRegular].bytes = readFont("OpenDyslexic/OpenDyslexic-Italic.otf");
  for (int s = 1; s < 4; ++s) files[s].bytes.clear();
  const auto font = open();
  ASSERT_NE(nullptr, font);
  EXPECT_FALSE(font->slanted(kItalic));
  EXPECT_EQ(nullptr, font->font(kItalic));
  EXPECT_TRUE(font->emboldened(kBold));
  EXPECT_TRUE(font->emboldened(kBoldItalic));
  expectDrawnAs(emboldened(files[kRegular].bytes, 'W', 14), *font, kBoldItalic, font->glyph(kBoldItalic, 'W'));
}

TEST_F(TtfFontTest, SyntheticItalicIsStoredUnderTheItalicStyleAndServesTheNextBoot) {
  for (int s = 1; s < 4; ++s) files[s].bytes.clear();
  {
    const auto font = open();
    ASSERT_NE(nullptr, font);
    ASSERT_NE(nullptr, font->glyph(kRegular, 'W'));
    ASSERT_NE(nullptr, font->glyph(kItalic, 'W'));
    ASSERT_NE(nullptr, font->glyph(kBoldItalic, 'W'));
    EXPECT_EQ(3u, font->renders());  // each style has its own key
  }
  const auto font = open();
  ASSERT_NE(nullptr, font);
  expectDrawnAs(reference(files[kRegular].bytes, 'W', 14), *font, kRegular, font->glyph(kRegular, 'W'));
  expectDrawnAs(slanted(files[kRegular].bytes, 'W', 14), *font, kItalic, font->glyph(kItalic, 'W'));
  expectDrawnAs(slanted(files[kRegular].bytes, 'W', 14, true), *font, kBoldItalic, font->glyph(kBoldItalic, 'W'));
  EXPECT_EQ(0u, font->renders());
  EXPECT_EQ(3u, font->storeHits());
}

TEST_F(TtfFontTest, SyntheticItalicKernsAsItsFileAndKeepsItsAdvance) {
  useBuiltFont(kernedBoxes());
  const auto font = open();
  ASSERT_NE(nullptr, font);
  EXPECT_TRUE(font->slanted(kItalic));
  EXPECT_EQ(-47, font->kerning(kRegular, 'A', 'B'));
  EXPECT_EQ(-47, font->kerning(kItalic, 'A', 'B'));
  EXPECT_EQ(1u, font->kernLookups());
  const EpdGlyph* regular = font->glyph(kRegular, 'A');
  const EpdGlyph* italic = font->glyph(kItalic, 'A');
  const EpdGlyph* bold = font->glyph(kBold, 'A');
  const EpdGlyph* boldItalic = font->glyph(kBoldItalic, 'A');
  ASSERT_NE(nullptr, regular);
  ASSERT_NE(nullptr, italic);
  ASSERT_NE(nullptr, bold);
  ASSERT_NE(nullptr, boldItalic);
  EXPECT_EQ(regular->advanceX, italic->advanceX);
  EXPECT_EQ(regular->left, italic->left);
  EXPECT_EQ(regular->top, italic->top);
  EXPECT_EQ(regular->height, italic->height);
  EXPECT_GT(italic->width, regular->width);
  EXPECT_EQ(bold->advanceX, boldItalic->advanceX);
}

TEST_F(TtfFontTest, SyntheticItalicAtTheLargestNativeSizeIsSlantedWhereItFitsAndUprightWhereItDoesNot) {
  const auto expectEveryGlyph = [this](const std::vector<uint8_t>& regular, const uint8_t* identity,
                                       const uint32_t first, const uint32_t last, const size_t atLeast,
                                       const bool bothKinds) {
    files[kRegular].bytes = regular;
    for (int s = 1; s < 4; ++s) files[s].bytes.clear();
    const auto font = open(identity);
    ASSERT_NE(nullptr, font);
    const EpdFont* fonts[4] = {};
    ASSERT_TRUE(font->nativeFonts(font->maxNativePx(), fonts));
    ASSERT_NE(nullptr, fonts[kItalic]);
    ASSERT_NE(nullptr, fonts[kBoldItalic]);
    std::vector<uint32_t> codepoints;
    for (const uint32_t cp : mappedCodepoints(regular)) {
      if (cp >= first && cp <= last && !utf8IsDefaultIgnorable(cp) && nativeGlyph(fonts[kRegular], cp)) {
        codepoints.push_back(cp);
      }
    }
    ASSERT_GT(codepoints.size(), atLeast);
    const uint32_t ppem = px(font->maxNativePx());
    size_t leaningItalic = 0;
    size_t uprightItalic = 0;
    for (const uint32_t cp : codepoints) {
      bool leaning = false;
      expectDrawnAs(drawnAt(regular, cp, ppem, false, &leaning), *font, kItalic, nativeGlyph(fonts[kItalic], cp));
      (leaning ? leaningItalic : uprightItalic) += 1;
      bool leaningBold = false;
      expectDrawnAs(drawnAt(regular, cp, ppem, true, &leaningBold), *font, kBoldItalic,
                    nativeGlyph(fonts[kBoldItalic], cp));
      if (HasFailure()) {
        ADD_FAILURE() << "U+" << std::hex << cp;
        return;
      }
    }
    if (bothKinds) {
      EXPECT_GT(leaningItalic, 0u);
      EXPECT_GT(uprightItalic, 0u);  // the 4 KB cap decides
    }
  };
  // Ubuntu Regular: one of its Latin glyphs does not fit slanted at 120 px. Every one of Source Serif 4 Caption's does.
  expectEveryGlyph(readFont("Ubuntu/Ubuntu-Regular.ttf"), kIdentityA, 0x21, 0x24F, 300, true);
  if (HasFailure()) return;
  expectEveryGlyph(readFixture("NotoSansJP-CffFlat.otf"), kIdentityB, 0x20, 0xFFFF, 250, false);
}

TEST_F(TtfFontTest, AnItalicGlyphReachingTooFarLeftOnceSlantedIsDrawnUpright) {
  Font built;
  built.glyphs.resize(3);
  built.glyphs[0].contours = {rect(0, 0, 400, 600)};
  built.glyphs[1].contours = {rect(50, 0, 450, 700)};
  built.glyphs[2].contours = {rect(-2200, -2000, -2100, 0)};
  built.cmap = {{'A', 1}, {'J', 2}};
  useBuiltFont(built);
  const auto font = open(kIdentityA, TtfFont::kMaxPointSize);
  ASSERT_NE(nullptr, font);
  ASSERT_TRUE(font->slanted(kItalic));
  // Upright 'J' reaches 120 px left of the pen; slanted, its foot reaches 143 px, past int8.
  expectDrawnAs(reference(files[kRegular].bytes, 'J', TtfFont::kMaxPointSize), *font, kItalic,
                font->glyph(kItalic, 'J'));
  expectDrawnAs(slanted(files[kRegular].bytes, 'A', TtfFont::kMaxPointSize), *font, kItalic, font->glyph(kItalic, 'A'));
}

TEST_F(TtfFontSetTest, SyntheticItalicInSdModeIsDrawnFromTheRegularFile) {
  MemoryFile serif[4];
  serif[kRegular].bytes = tooLargeForFlashMode("NotoSerifJP-CffFlat.otf");
  SimNorFlash chip{kSdOnlyBytes};
  const auto set = openFamilies(chip, {serif}, busy);
  ASSERT_NE(nullptr, set);
  TtfFont& font = *set->font(0);
  ASSERT_TRUE(font.readsCard());
  ASSERT_TRUE(font.slanted(kItalic));
  const char* const kana =
      "\xE3\x81\x82\xE3\x81\x84\xE3\x81\x86\xE3\x81\x88\xE3\x81\x8A\xE3\x81\x8B\xE3\x81\x8D"
      "\xE3\x81\x8F\xE3\x81\x91\xE3\x81\x93";  // the ten kana
  const uint32_t before = set->sdPageReads();
  font.prefetch(kItalic, kana);
  EXPECT_EQ(10u, font.renders());
  EXPECT_GT(set->sdPageReads(), before);
  EXPECT_LE(set->sdPageReads() - before, 10u + 1u);
  for (const uint32_t cp : {0x3042u, 0x3044u, 0x3046u, 0x3048u, 0x304Au, 0x304Bu, 0x304Du, 0x304Fu, 0x3051u, 0x3053u}) {
    expectDrawnAs(slanted(serif[kRegular].bytes, cp, 14), font, kItalic, font.glyph(kItalic, cp));
  }
  EXPECT_EQ(10u, font.renders());  // stored by the batch
  expectDrawnAs(reference(serif[kRegular].bytes, 0x3042, 14), font, kRegular, font.glyph(kRegular, 0x3042));
  expectWrittenOnce(chip);
}

// --- A character the font has not got, in a font without U+FFFD ---

namespace {
constexpr uint32_t kHan = 0x4E2D;  // 中, in neither of the fonts below
constexpr uint32_t kReplacement = 0xFFFD;

// The two kinds of outline, each a real font that does not map U+FFFD.
constexpr const char* kTrueTypeWithoutReplacement = "Inter/Inter-Regular.ttf";
constexpr const char* kCffWithoutReplacement = "OpenDyslexic/OpenDyslexic-Regular.otf";

/// A family of one style: its glyph 0 a box, glyph 1 'a'. No U+FFFD.
Font boxedFont() {
  Font built;
  built.glyphs.resize(2);
  built.glyphs[0].contours = {rect(50, 0, 450, 700)};
  built.glyphs[1].contours = {rect(100, 0, 300, 400)};
  built.cmap = {{'a', 1}};
  return built;
}
}  // namespace

class TtfFontNotdefTest : public TtfFontTest {
 protected:
  /// The family `path`, regular only, loaded.
  Loaded openOnly(const char* path) {
    files[kRegular].bytes = readFont(path);
    for (int s = 1; s < 4; ++s) files[s].bytes.clear();
    return open();
  }

  /// The font must have what the tests below need of it: no U+FFFD, not `kHan`, a .notdef with a shape.
  void expectNotMapped(const std::vector<uint8_t>& file) {
    FontBytes bytes(file.data(), static_cast<uint32_t>(file.size()));
    ttf::Face face;
    ASSERT_EQ(ttf::FaceStatus::Ok, ttf::parseFace(bytes, &face));
    ASSERT_EQ(0u, ttf::glyphIndex(bytes, face, kReplacement));
    ASSERT_EQ(0u, ttf::glyphIndex(bytes, face, kHan));
  }

  void expectNotdefStandsIn(const Loaded& font) {
    const Reference box = reference(files[kRegular].bytes, kReplacement, 14);  // glyph 0: U+FFFD is not mapped
    ASSERT_GT(box.metrics.advanceX, 0u);
    ASSERT_GT(box.metrics.width, 0u);  // a shape, so the character shows
    const EpdFontFamily family(font->font(0), font->font(1), font->font(2), font->font(3));
    const EpdGlyphRef drawn = family.getGlyph(kHan, EpdFontFamily::REGULAR);
    ASSERT_TRUE(static_cast<bool>(drawn));
    EXPECT_EQ(box.metrics.advanceX, drawn.advanceX);
    EXPECT_EQ(box.metrics.width, drawn.width);
    EXPECT_EQ(box.metrics.height, drawn.height);
    expectDrawnAs(box, *font, kRegular, font->glyph(kRegular, kReplacement));
  }
};

TEST_F(TtfFontNotdefTest, TrueTypeDrawsItsNotdefForAMissingCharacter) {
  const auto font = openOnly(kTrueTypeWithoutReplacement);
  ASSERT_NE(nullptr, font);
  expectNotMapped(files[kRegular].bytes);
  expectNotdefStandsIn(font);
}

TEST_F(TtfFontNotdefTest, CffDrawsItsNotdefForAMissingCharacter) {
  const auto font = openOnly(kCffWithoutReplacement);
  ASSERT_NE(nullptr, font);
  expectNotMapped(files[kRegular].bytes);
  expectNotdefStandsIn(font);
}

// The missing character itself stays marked: only U+FFFD stands in. Glyph 0 is never served under its own codepoint, or
// a character the font lacks would count as one it has (hasGlyph) and the lookalike below would never be tried.
TEST_F(TtfFontNotdefTest, TheMissingCharacterItselfStaysMissing) {
  const auto font = openOnly(kTrueTypeWithoutReplacement);
  ASSERT_NE(nullptr, font);
  EXPECT_EQ(nullptr, font->glyph(kRegular, kHan));
  const EpdFontFamily family(font->font(0), font->font(1), font->font(2), font->font(3));
  EXPECT_FALSE(family.hasGlyph(kHan, EpdFontFamily::REGULAR));
}

// Layout asks this of every character outside ASCII (BackupFont.h): a lookup in the store or the cmap, no outline
// drawn.
TEST_F(TtfFontNotdefTest, AskingWhetherItHasACharacterDrawsNothing) {
  const auto font = openOnly(kTrueTypeWithoutReplacement);
  ASSERT_NE(nullptr, font);
  const EpdFontFamily family(font->font(0), font->font(1), font->font(2), font->font(3));
  const uint32_t renders = font->renders();
  for (int round = 0; round < 2; ++round) {  // the second finds what the first left in the store
    EXPECT_TRUE(family.hasGlyph('A', EpdFontFamily::REGULAR));
    EXPECT_FALSE(family.hasGlyph(kHan, EpdFontFamily::REGULAR));
    EXPECT_TRUE(family.hasGlyph(REPLACEMENT_GLYPH, EpdFontFamily::REGULAR));  // its .notdef, which always draws
    EXPECT_TRUE(family.hasGlyph(0x200D, EpdFontFamily::REGULAR));             // invisible in every font
  }
  EXPECT_EQ(renders, font->renders());
  // The answers are the lookup's own, before and after the glyph is in the store.
  EXPECT_NE(nullptr, font->glyph(kRegular, 'A'));
  EXPECT_EQ(nullptr, font->glyph(kRegular, kHan));
  EXPECT_EQ(renders + 1, font->renders());
  EXPECT_TRUE(family.hasGlyph('A', EpdFontFamily::REGULAR));
  EXPECT_FALSE(family.hasGlyph(kHan, EpdFontFamily::REGULAR));
  EXPECT_EQ(renders + 1, font->renders());
}

// A close relative comes before the box: a transcription stays readable (GlyphFallback.h).
TEST_F(TtfFontNotdefTest, ALookalikeComesBeforeTheNotdef) {
  useBuiltFont(boxedFont());
  const auto font = open();
  ASSERT_NE(nullptr, font);
  const EpdFontFamily family(font->font(0), font->font(1), font->font(2), font->font(3));
  const EpdGlyphRef relative = family.getGlyph(0x0251, EpdFontFamily::REGULAR);  // ɑ, drawn as a
  const EpdGlyphRef letter = family.getGlyph('a', EpdFontFamily::REGULAR);
  ASSERT_TRUE(static_cast<bool>(relative));
  EXPECT_EQ(letter.advanceX, relative.advanceX);
  EXPECT_EQ(letter.width, relative.width);
  EXPECT_EQ(letter.height, relative.height);
}

// A dictionary's ❍ in a font that has a bullet but no Dingbats, as every reading font here (#1080): the font's own •.
TEST_F(TtfFontNotdefTest, ADingbatBulletIsDrawnAsTheFontsBullet) {
  Font built = boxedFont();
  built.cmap = {{0x2022, 1}};
  useBuiltFont(built);
  const auto font = open();
  ASSERT_NE(nullptr, font);
  const EpdFontFamily family(font->font(0), font->font(1), font->font(2), font->font(3));
  const EpdGlyphRef bullet = family.getGlyph(0x2022, EpdFontFamily::REGULAR);
  const EpdGlyphRef dingbat = family.getGlyph(0x274D, EpdFontFamily::REGULAR);  // ❍
  ASSERT_TRUE(static_cast<bool>(bullet));
  ASSERT_TRUE(static_cast<bool>(dingbat));
  EXPECT_EQ(bullet.advanceX, dingbat.advanceX);
  EXPECT_EQ(bullet.width, dingbat.width);
  EXPECT_EQ(bullet.height, dingbat.height);
  EXPECT_FALSE(family.hasGlyph(0x274D, EpdFontFamily::REGULAR));  // drawn as a stand-in, not counted as the font's
}

// A font with a U+FFFD of its own keeps drawing it.
TEST_F(TtfFontNotdefTest, AFontsOwnReplacementGlyphIsDrawnNotItsNotdef) {
  const auto font = openOnly("NotoSans/NotoSans-Regular.ttf");  // maps U+FFFD; Source Serif 4 Caption does not
  ASSERT_NE(nullptr, font);
  const std::vector<uint8_t>& file = files[kRegular].bytes;
  FontBytes bytes(file.data(), static_cast<uint32_t>(file.size()));
  ttf::Face face;
  ASSERT_EQ(ttf::FaceStatus::Ok, ttf::parseFace(bytes, &face));
  ASSERT_NE(0u, ttf::glyphIndex(bytes, face, kReplacement));
  expectDrawnAs(reference(file, kReplacement, 14), *font, kRegular, font->glyph(kRegular, kReplacement));
}

// Stored once, like any glyph: a page of missing characters is one render.
TEST_F(TtfFontNotdefTest, TheNotdefIsStoredAndFoundAgain) {
  const auto font = openOnly(kTrueTypeWithoutReplacement);
  ASSERT_NE(nullptr, font);
  ASSERT_NE(nullptr, font->glyph(kRegular, kReplacement));
  const uint32_t renders = font->renders();
  const uint32_t writes = flash.programCalls();
  ASSERT_NE(nullptr, font->glyph(kRegular, kReplacement));
  EXPECT_EQ(renders, font->renders());
  EXPECT_EQ(writes, flash.programCalls());
}

// A text that holds U+FFFD itself, as a badly converted book does: prefetch takes the same way.
TEST_F(TtfFontNotdefTest, PrefetchDrawsTheNotdefForAReplacementCharacterInTheText) {
  const auto font = openOnly(kTrueTypeWithoutReplacement);
  ASSERT_NE(nullptr, font);
  font->prefetch(kRegular, "a\xEF\xBF\xBD");
  const uint32_t renders = font->renders();
  EXPECT_EQ(2u, renders);
  expectDrawnAs(reference(files[kRegular].bytes, kReplacement, 14), *font, kRegular,
                font->glyph(kRegular, kReplacement));
  EXPECT_EQ(renders, font->renders());  // the batch stored it
}

// A store from firmware that drew nothing here holds U+FFFD's mark for good: a slot is never programmed twice, and
// find() stops at it. The box still draws, from the ring, and costs no flash: a record behind the mark could never be
// found, so one written for each draw would only fill the log.
TEST_F(TtfFontNotdefTest, AnOlderStoresMarkDoesNotHideTheNotdefAndCostsNoWrites) {
  const auto font = openOnly(kTrueTypeWithoutReplacement);
  ASSERT_NE(nullptr, font);
  ASSERT_TRUE(TtfFontTestAccess::markMissing(*font, kRegular, kReplacement));
  const uint32_t writes = flash.programCalls();
  const Reference box = reference(files[kRegular].bytes, kReplacement, 14);
  expectDrawnAs(box, *font, kRegular, font->glyph(kRegular, kReplacement));
  expectDrawnAs(box, *font, kRegular, font->glyph(kRegular, kReplacement));
  EXPECT_EQ(writes, flash.programCalls());
}

// In SD mode the .notdef's outline is read from the card like any other. A failed read is transient: U+FFFD must not be
// marked as not in the font, or the box would be gone until the store is wiped.
TEST_F(TtfFontSetTest, ACardReadErrorDrawingTheNotdefIsAskedAgain) {
  SimNorFlash chip{32 * kPage};  // as in TheBodyStaysInFlashModeWhileTheAccentFamilyGoesToTheCard
  const auto set = openFamilies(chip, {files, accent}, busy);
  ASSERT_NE(nullptr, set);
  TtfFont& inter = *set->font(1);  // does not map U+FFFD
  ASSERT_TRUE(inter.readsCard());
  accent[kRegular].failReads = true;
  EXPECT_EQ(nullptr, inter.glyph(kRegular, kReplacement));
  accent[kRegular].failReads = false;
  expectDrawnAs(reference(accent[kRegular].bytes, kReplacement, 14), inter, kRegular,
                inter.glyph(kRegular, kReplacement));
  EXPECT_FALSE(set->ringMode());
}
