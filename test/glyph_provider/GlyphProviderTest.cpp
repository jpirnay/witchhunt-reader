// EpdFont's side of GlyphProvider: who is asked for a glyph the tables lack, and for kerning.
#include <gtest/gtest.h>

#include <map>
#include <string>
#include <utility>
#include <vector>

#include "EpdFont.h"
#include "EpdFontFamily.h"
#include "GlyphProvider.h"

namespace {

class FakeProvider final : public GlyphProvider {
 public:
  std::map<uint32_t, EpdGlyph> glyphs;
  std::vector<uint32_t> asked;
  std::vector<std::pair<uint32_t, uint32_t>> kernAsked;
  int8_t kernValue = 0;

  const EpdGlyph* missGlyph(const uint32_t codepoint) override {
    asked.push_back(codepoint);
    const auto it = glyphs.find(codepoint);
    return it == glyphs.end() ? nullptr : &it->second;
  }
  int8_t kerning(const uint32_t leftCp, const uint32_t rightCp) override {
    kernAsked.emplace_back(leftCp, rightCp);
    return kernValue;
  }
  std::vector<std::string> prefetched;
  void prefetch(const char* utf8Text) override { prefetched.emplace_back(utf8Text); }
};

EpdGlyph makeGlyph(const uint8_t width, const uint8_t height, const uint16_t advanceX) {
  EpdGlyph g{};
  g.width = width;
  g.height = height;
  g.advanceX = advanceX;
  g.left = 1;
  g.top = 12;
  g.dataLength = glyphDataBytes(width, height, true);
  g.dataOffset = 40;
  return g;
}

// No interval table, no glyph array, no kern tables: every lookup has to go to the provider.
EpdFontData providerOnly(GlyphProvider* provider) {
  EpdFontData d{};
  d.advanceY = 20;
  d.ascender = 16;
  d.descender = -4;
  d.is2Bit = true;
  d.provider = provider;
  return d;
}

constexpr uint32_t kReplacement = 0xFFFD;

}  // namespace

TEST(GlyphProvider, EveryLookupGoesToTheProviderWhenTheFontHasNoIntervals) {
  FakeProvider provider;
  provider.glyphs['A'] = makeGlyph(9, 12, 10 << 4);
  const EpdFontData data = providerOnly(&provider);
  const EpdFont font(&data);

  const EpdGlyphRef glyph = font.getGlyph('A');

  ASSERT_TRUE(glyph);
  EXPECT_EQ(&provider.glyphs['A'], glyph.sdRecord);
  EXPECT_EQ(10 << 4, glyph.advanceX);
  EXPECT_EQ(9, glyph.width);
  EXPECT_EQ(12, glyph.height);
  EXPECT_EQ(1, glyph.left);
  EXPECT_EQ(12, glyph.top);
  EXPECT_EQ(40u, epdGlyphBitmapOffset(&data, glyph));
  EXPECT_EQ(std::vector<uint32_t>{'A'}, provider.asked);
}

TEST(GlyphProvider, AMissingGlyphFallsBackToTheReplacementThroughTheProvider) {
  FakeProvider provider;
  provider.glyphs[kReplacement] = makeGlyph(8, 8, 9 << 4);
  const EpdFontData data = providerOnly(&provider);
  const EpdFont font(&data);

  const EpdGlyphRef glyph = font.getGlyph('Z');

  ASSERT_TRUE(glyph);
  EXPECT_EQ(&provider.glyphs[kReplacement], glyph.sdRecord);
  ASSERT_FALSE(provider.asked.empty());
  EXPECT_EQ('Z', provider.asked.front());
  EXPECT_EQ(kReplacement, provider.asked.back());
}

TEST(GlyphProvider, NoGlyphAnywhereGivesAnInvalidRef) {
  FakeProvider provider;
  const EpdFontData data = providerOnly(&provider);
  const EpdFont font(&data);

  EXPECT_FALSE(font.getGlyph('Z'));
}

// A mark is drawn over the letter before it: a replacement sign there would hide the letter. The letter alone still
// reads.
TEST(GlyphProvider, AMarkTheFontLacksIsLeftOutInsteadOfReplaced) {
  FakeProvider provider;
  provider.glyphs['e'] = makeGlyph(8, 9, 9 << 4);
  provider.glyphs[kReplacement] = makeGlyph(14, 14, 15 << 4);
  const EpdFontData data = providerOnly(&provider);
  const EpdFont font(&data);

  EXPECT_FALSE(font.getGlyph(0x0301));  // combining acute accent
  EXPECT_FALSE(font.getGlyph(0x0323));  // combining dot below
  EXPECT_TRUE(font.getGlyph(0x4E00));   // any other character it lacks

  provider.glyphs[0x0301] = makeGlyph(4, 3, 0);
  const EpdGlyphRef mark = font.getGlyph(0x0301);
  ASSERT_TRUE(mark);
  EXPECT_EQ(&provider.glyphs[0x0301], mark.sdRecord);
}

TEST(GlyphProvider, AMarkTheFontLacksDoesNotChangeTheTextsSize) {
  FakeProvider provider;
  provider.glyphs['A'] = makeGlyph(9, 12, 10 << 4);
  provider.glyphs['V'] = makeGlyph(9, 12, 10 << 4);
  provider.glyphs[kReplacement] = makeGlyph(14, 14, 15 << 4);
  provider.kernValue = -32;  // two pixels
  const EpdFontData data = providerOnly(&provider);
  const EpdFont font(&data);

  int width = 0;
  int height = 0;
  font.getTextDimensions("AV", &width, &height);
  int markedWidth = 0;
  int markedHeight = 0;
  font.getTextDimensions("A\u0301V", &markedWidth, &markedHeight);

  EXPECT_EQ(width, markedWidth);
  EXPECT_EQ(height, markedHeight);
}

TEST(GlyphProvider, KerningAsksTheProviderWhenTheFontHasNoKernTables) {
  FakeProvider provider;
  provider.kernValue = -3;
  const EpdFontData data = providerOnly(&provider);
  const EpdFont font(&data);

  EXPECT_EQ(-3, font.getKerning('A', 'V'));
  ASSERT_EQ(1u, provider.kernAsked.size());
  EXPECT_EQ(std::make_pair(uint32_t{'A'}, uint32_t{'V'}), provider.kernAsked.front());
}

TEST(GlyphProvider, KerningUsesTablesWhenTheFontHasThem) {
  static const EpdKernClassEntry kLeft[] = {{'A', 1}};
  static const EpdKernClassEntry kRight[] = {{'V', 1}};
  static const int8_t kMatrix[] = {-5};
  FakeProvider provider;
  provider.kernValue = 7;
  EpdFontData data = providerOnly(&provider);
  data.kernLeftClasses = kLeft;
  data.kernRightClasses = kRight;
  data.kernMatrix = kMatrix;
  data.kernLeftEntryCount = 1;
  data.kernRightEntryCount = 1;
  data.kernLeftClassCount = 1;
  data.kernRightClassCount = 1;
  const EpdFont font(&data);

  EXPECT_EQ(-5, font.getKerning('A', 'V'));
  EXPECT_EQ(0, font.getKerning('V', 'A'));  // not in the tables: 0, NOT the provider's 7
  EXPECT_TRUE(provider.kernAsked.empty());
}

// CJK text is set on a grid: no pair touching a CJK character kerns, whatever the font's tables or
// provider say, and the provider is never asked (a TTF family would fill its pair store with zeros).
TEST(GlyphProvider, NoPairTouchingCjkKerns) {
  static const EpdKernClassEntry kLeft[] = {{0x6F22, 1}};   // 漢
  static const EpdKernClassEntry kRight[] = {{0x5B57, 1}};  // 字
  static const int8_t kMatrix[] = {-5};
  FakeProvider provider;
  provider.kernValue = -3;
  const EpdFontData providerData = providerOnly(&provider);
  const EpdFont providerFont(&providerData);
  EXPECT_EQ(0, providerFont.getKerning(0x6F22, 0x5B57));
  EXPECT_EQ(0, providerFont.getKerning('A', 0x3002));  // A。
  EXPECT_TRUE(provider.kernAsked.empty());
  EXPECT_EQ(-3, providerFont.getKerning('A', 'V'));  // Latin pairs still ask

  EpdFontData tableData = providerOnly(nullptr);
  tableData.kernLeftClasses = kLeft;
  tableData.kernRightClasses = kRight;
  tableData.kernMatrix = kMatrix;
  tableData.kernLeftEntryCount = 1;
  tableData.kernRightEntryCount = 1;
  tableData.kernLeftClassCount = 1;
  tableData.kernRightClassCount = 1;
  const EpdFont tableFont(&tableData);
  EXPECT_EQ(0, tableFont.getKerning(0x6F22, 0x5B57));  // the table has the pair; it is not used
}

TEST(GlyphProvider, AFontWithoutAProviderBehavesAsBefore) {
  const EpdFontData data{};
  const EpdFont font(&data);

  EXPECT_FALSE(font.getGlyph('A'));
  EXPECT_EQ(0, font.getKerning('A', 'V'));
}

TEST(GlyphProvider, PrefetchAsksEachStylesFontOnceAfterFallback) {
  FakeProvider regularProvider;
  FakeProvider boldProvider;
  const EpdFontData regularData = providerOnly(&regularProvider);
  const EpdFontData boldData = providerOnly(&boldProvider);
  const EpdFont regular(&regularData);
  const EpdFont bold(&boldData);
  const EpdFontFamily family(&regular, &bold);  // italic falls back to regular, bold italic to bold

  family.prefetch("Wolf", 0x0F);

  EXPECT_EQ(std::vector<std::string>{"Wolf"}, regularProvider.prefetched);
  EXPECT_EQ(std::vector<std::string>{"Wolf"}, boldProvider.prefetched);
}

TEST(GlyphProvider, PrefetchAsksOnlyTheStylesInTheMask) {
  FakeProvider regularProvider;
  FakeProvider boldProvider;
  const EpdFontData regularData = providerOnly(&regularProvider);
  const EpdFontData boldData = providerOnly(&boldProvider);
  const EpdFont regular(&regularData);
  const EpdFont bold(&boldData);
  const EpdFontFamily family(&regular, &bold);

  family.prefetch("Wolf", 1u << EpdFontFamily::BOLD);

  EXPECT_TRUE(regularProvider.prefetched.empty());
  EXPECT_EQ(std::vector<std::string>{"Wolf"}, boldProvider.prefetched);
}

TEST(GlyphProvider, ByDefaultAProviderDrawsNoGlyphKeysAndPrefetchesNoGlyphs) {
  FakeProvider provider;
  const uint16_t glyphs[] = {3, 4};
  EXPECT_FALSE(provider.drawsGlyphKeys());
  provider.prefetchGlyphs(glyphs, 2);
  EXPECT_TRUE(provider.asked.empty());
  EXPECT_TRUE(provider.prefetched.empty());
}

TEST(GlyphProvider, PrefetchSkipsFontsWithoutAProvider) {
  FakeProvider boldProvider;
  const EpdFontData builtIn{};  // a built-in font has no provider
  const EpdFontData boldData = providerOnly(&boldProvider);
  const EpdFont regular(&builtIn);
  const EpdFont bold(&boldData);
  const EpdFontFamily family(&regular, &bold);

  family.prefetch("Wolf", 0x0F);

  EXPECT_EQ(std::vector<std::string>{"Wolf"}, boldProvider.prefetched);
}

// A provider that knows what its font holds without fetching it.
class CoverageProvider final : public GlyphProvider {
 public:
  uint32_t held = 0;
  int fetched = 0;
  std::vector<uint32_t> asked;
  const EpdGlyph* missGlyph(uint32_t) override {
    ++fetched;
    return nullptr;
  }
  bool hasGlyph(const uint32_t codepoint) override {
    asked.push_back(codepoint);
    return codepoint == held;
  }
};

TEST(GlyphProvider, AskingForCoverageFetchesNoGlyph) {
  CoverageProvider provider;
  provider.held = 0x416;  // Zhe
  const EpdFontData data = providerOnly(&provider);
  const EpdFont font(&data);
  const EpdFontFamily family(&font);

  EXPECT_TRUE(font.hasGlyph(0x416));
  EXPECT_FALSE(font.hasGlyph(0x3A9));
  EXPECT_TRUE(family.hasGlyph(0x416));
  EXPECT_EQ(0, provider.fetched);
}

TEST(GlyphProvider, AProviderWithoutACoverageAnswerIsAskedForTheGlyph) {
  FakeProvider provider;
  provider.glyphs['A'] = makeGlyph(9, 12, 10 << 4);
  const EpdFontData data = providerOnly(&provider);
  const EpdFont font(&data);

  EXPECT_TRUE(font.hasGlyph('A'));
  EXPECT_FALSE(font.hasGlyph('B'));
  EXPECT_EQ((std::vector<uint32_t>{'A', 'B'}), provider.asked);
}

TEST(GlyphProvider, ACharacterOfTheIntervalTableIsCoveredWithoutAskingTheProvider) {
  CoverageProvider provider;
  provider.held = 'Z';
  const EpdUnicodeInterval intervals[] = {{'A', 'C', 0}, {'a', 'c', 3}};
  EpdFontData data = providerOnly(&provider);
  data.intervals = intervals;
  data.intervalCount = 2;
  const EpdFont font(&data);

  for (const uint32_t cp : {'A', 'C', 'a', 'c'}) EXPECT_TRUE(font.hasGlyph(cp)) << cp;
  EXPECT_TRUE(provider.asked.empty());
  EXPECT_FALSE(font.hasGlyph('D'));  // between the two
  EXPECT_FALSE(font.hasGlyph('@'));  // before the first
  EXPECT_TRUE(font.hasGlyph('Z'));   // only the provider has it
  EXPECT_EQ((std::vector<uint32_t>{'D', '@', 'Z'}), provider.asked);
}

TEST(GlyphProvider, AFontWithoutAProviderCoversItsIntervalsOnly) {
  const EpdUnicodeInterval intervals[] = {{'A', 'C', 0}};
  EpdFontData data{};
  data.intervals = intervals;
  data.intervalCount = 1;
  const EpdFont font(&data);
  EXPECT_TRUE(font.hasGlyph('B'));
  EXPECT_FALSE(font.hasGlyph('D'));
}
