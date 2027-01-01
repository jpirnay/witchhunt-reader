// The glyph store's on-flash format and its install-time layout planner.
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>

#include "GlyphStoreFormat.h"

using namespace glyphstore;

namespace {

constexpr uint32_t kX3UsableBytes = 3538944 - 65536;  // the X3's spiffs partition below the language slot: 53 pages

PlanInput input(const uint8_t mode, const uint8_t styles, const uint32_t styleBytes, const uint32_t freePages = 32) {
  PlanInput in{};
  in.styleCount = styles;
  for (uint8_t s = 0; s < styles && s < kMaxStyles; ++s) {
    in.styleMode[s] = mode;
    in.styleBytes[s] = styleBytes;
  }
  in.usableBytes = kX3UsableBytes;
  in.freeMapPages = freePages;
  return in;
}

}  // namespace

TEST(GlyphStoreFormat, KeysNeverLookErased) {
  const uint32_t largest = makeKey(0x10FFFF, 3, kFaceEntries - 1);
  EXPECT_TRUE(isGlyphKey(largest));
  EXPECT_NE(kErased, largest);
  EXPECT_FALSE(isGlyphKey(kErased));
  EXPECT_EQ(0x10FFFFu, largest & 0x1FFFFFu);
  EXPECT_EQ(3u, (largest >> 21) & 0x3u);
  EXPECT_EQ(kFaceEntries - 1, keyFaceIndex(largest));
  EXPECT_EQ(0u, largest >> 28);
}

TEST(GlyphStoreFormat, AFaceIsItsFamilyAndItsSize) {
  // The largest native size of the last family a set can hold still reads as neither erased nor another face.
  const uint32_t last = faceOf(kMaxStyles - 1, 120 << 6);
  EXPECT_NE(kErased, last);
  EXPECT_EQ(static_cast<uint32_t>(kMaxStyles - 1), last >> 24);
  EXPECT_EQ(120u << 6, last & 0xFFFFFFu);
  EXPECT_EQ(29u << 6, faceOf(0, 29 << 6));  // the first family's faces are its sizes
  EXPECT_NE(faceOf(0, 29 << 6), faceOf(1, 29 << 6));
}

TEST(GlyphStoreFormat, AFaceAtAnotherWeightIsAnotherFace) {
  // Step 0 is what a store written before the steps holds (family << 24 | ppem), and a step's bits reach neither part.
  EXPECT_EQ(0x03000740u, faceOf(3, 29 << 6));
  EXPECT_EQ(0x03000740u, faceOf(3, 29 << 6, 0));
  EXPECT_EQ(0x03020740u, faceOf(3, 29 << 6, 2));
  const uint32_t last = faceOf(kMaxStyles - 1, 120 << 6, 3);
  EXPECT_EQ(static_cast<uint32_t>(kMaxStyles - 1), last >> 24);
  EXPECT_EQ(120u << 6, last & 0xFFFFu);
  EXPECT_NE(kErased, last);
}

TEST(GlyphStoreFormat, APairStyleIsItsFamilyAndItsStyle) {
  EXPECT_EQ(3u, pairStyle(0, 3));  // the first family's pairs are its styles
  EXPECT_EQ(4u, pairStyle(1, 0));
  EXPECT_NE(pairStyle(0, 1), pairStyle(1, 1));
  EXPECT_LE(pairStyle(kMaxStyles - 1, 3), 0xFFFFu);  // the high half of a pair slot's value
}

TEST(GlyphStoreFormat, ASlotValuePacksTheEpochAndTheOffset) {
  const uint32_t value = glyphSlotValue(0x1234, 0x3FFFFC);
  EXPECT_EQ(0x234u, slotEpoch(value));  // the low 12 bits
  EXPECT_EQ(0x3FFFFCu, slotDataOffset(value));
}

TEST(GlyphStoreFormat, AGlyphSlotValueIsNeverNoGlyphOrErased) {
  // The first record's bitmap is past its segment header and its own header; the last bitmap that is not in the log's
  // final 4 bytes ends inside 4 MiB.
  const uint32_t first = kSegmentHeaderBytes + kRecordHeaderBytes;
  for (uint32_t epoch : {0u, 1u, 0xFFFu, 0x1000u}) {
    EXPECT_NE(kNoGlyph, glyphSlotValue(epoch, first));
    EXPECT_NE(kErased, glyphSlotValue(epoch, kMaxLogBytes - kSectorBytes));
  }
}

TEST(GlyphStoreFormat, HomeSlotMatchesFibonacciHashingForPowersOfTwo) {
  for (const uint32_t bits : {10u, 13u, 15u}) {
    const uint32_t slots = 1u << bits;
    for (uint32_t cp = 0x20; cp < 0x2000; cp += 7) {
      const uint32_t key = makeKey(cp, cp % 4, cp % 16);
      EXPECT_EQ((key * 2654435761u) >> (32 - bits), homeSlot(key, slots));
    }
  }
}

TEST(GlyphStoreFormat, HomeSlotStaysInRangeForAnySlotCount) {
  const uint32_t slots = 3 * kSlotsPerPage;  // three pages: not a power of two
  for (uint32_t cp = 0; cp < 0x30000; cp += 13) EXPECT_LT(homeSlot(makeKey(cp, 0, 0), slots), slots);
}

TEST(GlyphStoreFormat, HeaderLayoutIsStable) {
  // Bump kFormatVersion when any of these change.
  EXPECT_EQ(5u, kFormatVersion);
  EXPECT_EQ(316u, sizeof(Header));
  EXPECT_EQ(312u, offsetof(Header, check));
  static_assert(sizeof(SegmentHeader) == kSegmentHeaderBytes, "a segment header is 16 bytes");
  EXPECT_EQ(479u, kJournalEntries);
  EXPECT_EQ(32u, sizeof(StyleInfo));
  EXPECT_EQ(8u, sizeof(Slot));
  EXPECT_EQ(8u, sizeof(FaceEntry));
}

TEST(GlyphStoreFormat, ARecordIsItsHeaderAndBitmapRoundedToFourBytes) {
  EXPECT_EQ(20u, recordBytes(0));  // a space: the header alone
  EXPECT_EQ(24u, recordBytes(1));
  EXPECT_EQ(24u, recordBytes(4));
  EXPECT_EQ(28u, recordBytes(5));
}

TEST(GlyphStorePlan, LatinFlashModeFillsThePartition) {
  // A large Latin family: four styles of 450 KB, 8 pages each.
  Layout layout{};
  ASSERT_TRUE(planLayout(input(kModeFlash, 4, 460800), layout));
  const Geometry& g = layout.geometry;
  EXPECT_EQ(65536u, layout.styleOffset[0]);
  EXPECT_EQ(65536u + 3 * 8 * 65536u, layout.styleOffset[3]);
  EXPECT_EQ(33 * 65536u, g.indexOffset);
  EXPECT_EQ(2 * kSlotsPerPage, g.indexSlots);
  EXPECT_EQ(g.indexOffset + 2 * 65536u, g.pairOffset);
  EXPECT_EQ(kSlotsPerPage, g.pairSlots);
  EXPECT_EQ(g.pairOffset + 65536u, g.logOffset);
  EXPECT_EQ(17 * 65536u, g.logSize);
  EXPECT_EQ(kX3UsableBytes, g.logOffset + g.logSize);  // the partition, not the budget, was the limit
}

TEST(GlyphStorePlan, CjkSdModeGetsTheLargestLog) {
  // One style whose copied tables take 7 pages.
  Layout layout{};
  ASSERT_TRUE(planLayout(input(kModeSd, 1, 430000), layout));
  const Geometry& g = layout.geometry;
  EXPECT_EQ(kModeSd, layout.styleMode[0]);
  EXPECT_EQ(8 * 65536u, g.indexOffset);
  EXPECT_EQ(kSlotsPerPage, g.indexSlots);
  EXPECT_EQ(21 * 65536u, g.logSize);
}

// A book's hyphenation trie maps beside the open store on the C3 (on an X4, German's 4 pages found 3 free): the pages
// asked for come out of the log.
TEST(GlyphStorePlan, ReservedPagesComeOutOfTheLog) {
  PlanInput in = input(kModeSd, 1, 430000);
  in.reservedMapPages = 4;
  Layout layout{};
  ASSERT_TRUE(planLayout(in, layout));
  EXPECT_EQ(17 * 65536u, layout.geometry.logSize);  // 21 pages without them (CjkSdModeGetsTheLargestLog)
  EXPECT_EQ(kSlotsPerPage, layout.geometry.indexSlots);
}

// Pages the log cannot spare and still keep kMinLogPages are not reserved: the fonts are installed whole, and the trie
// reads from the card.
TEST(GlyphStorePlan, ReservedPagesThatDoNotFitAreLeftOut) {
  // 7 pages of tables, an index page, a pair page and 2 spare leave 5 of 16 to the log; 4 reserved would leave 1.
  PlanInput in = input(kModeSd, 1, 430000, 16);
  in.reservedMapPages = 4;
  Layout layout{};
  ASSERT_TRUE(planLayout(in, layout));
  EXPECT_EQ(5 * 65536u, layout.geometry.logSize);
  in.reservedMapPages = 1;  // one page fits: the log keeps 4
  ASSERT_TRUE(planLayout(in, layout));
  EXPECT_EQ(4 * 65536u, layout.geometry.logSize);
}

TEST(GlyphStorePlan, TheLogIsCutIntoPageSegments) {
  Layout layout{};
  ASSERT_TRUE(planLayout(input(kModeSd, 1, 430000), layout));
  const Geometry& g = layout.geometry;
  EXPECT_EQ(kPageBytes, g.segmentBytes);
  EXPECT_EQ(0u, g.logOffset % kPageBytes);
  EXPECT_EQ(0u, g.logSize % g.segmentBytes);
  EXPECT_GE(g.logSize / g.segmentBytes, kMinSegments);
  EXPECT_LE(g.logSize / g.segmentBytes, kMaxSegments);
  EXPECT_LT(g.logSize, kMaxLogBytes);
}

TEST(GlyphStorePlan, ALargePartitionGetsTheLargestLogTheFormatAllows) {
  // 8 MiB of partition and a budget to map it all: the log stops at 63 pages, the most segments under 4 MiB.
  PlanInput in = input(kModeSd, 1, 430000, 200);
  in.usableBytes = 128 * kPageBytes;
  Layout layout{};
  ASSERT_TRUE(planLayout(in, layout));
  const Geometry& g = layout.geometry;
  EXPECT_EQ(63 * kPageBytes, g.logSize);
  EXPECT_LE(g.logSize / g.segmentBytes, kMaxSegments);
  EXPECT_LT(g.logSize, kMaxLogBytes);
  EXPECT_LE(uint64_t{g.logOffset} + g.logSize, in.usableBytes);
  // The index still holds what the log holds.
  EXPECT_GE(uint64_t{g.indexSlots} * kIndexLoadPercent / 100, uint64_t{g.logSize} / kExpectedRecordSd);
}

TEST(GlyphStorePlan, LargeStylesShrinkTheLog) {
  // Noto Sans-sized: four styles of 629 KB, 10 pages each.
  Layout layout{};
  ASSERT_TRUE(planLayout(input(kModeFlash, 4, 644096), layout));
  EXPECT_EQ(9 * 65536u, layout.geometry.logSize);
  EXPECT_EQ(2 * kSlotsPerPage, layout.geometry.indexSlots);
}

TEST(GlyphStorePlan, AFamilySetMapsItsLargestStyleNotTheirSum) {
  // A large Latin body (four styles of 7 pages) and an Inter-sized accent family (two of 6 pages), in the set's
  // order. Flash mode maps one style block at a time, so the budget counts 7 pages, not 40.
  PlanInput in = input(kModeFlash, 6, 450048, 24);
  in.styleBytes[4] = in.styleBytes[5] = 342000;
  Layout layout{};
  ASSERT_TRUE(planLayout(in, layout));
  EXPECT_EQ(65536u + 4 * 7 * 65536u, layout.styleOffset[4]);
  EXPECT_EQ(layout.styleOffset[4] + 6 * 65536u, layout.styleOffset[5]);
  EXPECT_EQ(41 * 65536u, layout.geometry.indexOffset);
  EXPECT_EQ(9 * 65536u, layout.geometry.logSize);  // the partition, not the budget, is the limit
  EXPECT_EQ(kX3UsableBytes, layout.geometry.logOffset + layout.geometry.logSize);
}

TEST(GlyphStorePlan, AMixedSetMapsItsLargestStyleWhateverItsMode) {
  // A large Latin body in flash mode (four styles of 7 pages) and three accent families in SD mode (tables of
  // 3, 3 and 2 pages): one of the seven is mapped at a time.
  PlanInput in = input(kModeFlash, 7, 450048, 24);
  for (const uint8_t s : {4, 5, 6}) in.styleMode[s] = kModeSd;
  in.styleBytes[4] = in.styleBytes[5] = 176176;
  in.styleBytes[6] = 100000;
  Layout layout{};
  ASSERT_TRUE(planLayout(in, layout));
  EXPECT_EQ(kModeFlash, layout.styleMode[3]);
  EXPECT_EQ(kModeSd, layout.styleMode[4]);
  EXPECT_EQ(65536u + 4 * 7 * 65536u, layout.styleOffset[4]);
  EXPECT_EQ(layout.styleOffset[4] + 3 * 65536u, layout.styleOffset[5]);
  EXPECT_EQ(layout.styleOffset[5] + 3 * 65536u, layout.styleOffset[6]);
  // The budget leaves 24 - 7 - 2 = 15 pages for the index, the pairs and the log (the partition 16): 2 + 1 + 12.
  EXPECT_EQ(2 * kSlotsPerPage, layout.geometry.indexSlots);
  EXPECT_EQ(12 * 65536u, layout.geometry.logSize);
  // An accent whose tables take 9 pages is the largest now.
  in.styleBytes[6] = 9 * 65536;
  in.usableBytes += 7 * 65536;
  ASSERT_TRUE(planLayout(in, layout));
  EXPECT_EQ(2 * kSlotsPerPage, layout.geometry.indexSlots);
  EXPECT_EQ(10 * 65536u, layout.geometry.logSize);
}

TEST(GlyphStorePlan, FourCjkStylesOnTheCardFit) {
  // A Chinese family of four full styles, 8 pages of tables each (discussion #1317), on the X3: 46 pages of font area,
  // 30 mapping pages free and 4 asked for by a hyphenation trie. Mapped together the tables alone would take 32.
  PlanInput in = input(kModeSd, 4, 8 * 65536, 30);
  in.usableBytes = 46 * 65536;
  in.reservedMapPages = 4;
  Layout layout{};
  ASSERT_TRUE(planLayout(in, layout));
  EXPECT_EQ(11 * 65536u, layout.geometry.logSize);  // what the partition leaves
  // Its regular and bold alone: the budget is the limit.
  in.styleCount = 2;
  ASSERT_TRUE(planLayout(in, layout));
  EXPECT_EQ(14 * 65536u, layout.geometry.logSize);
}

TEST(GlyphStorePlan, AStyleOfAnUnknownModeIsRefused) {
  PlanInput in = input(kModeFlash, 2, 100000);
  in.styleMode[1] = kModeSd + 1;
  Layout layout{};
  EXPECT_FALSE(planLayout(in, layout));
}

TEST(GlyphStorePlan, TheIndexExpectsTheBodysRecords) {
  // A body in SD mode is a font too large for flash mode, a CJK font in practice: its records are about 250 B, so
  // the same log needs fewer index slots than a Latin body's 100 B records.
  PlanInput latin = input(kModeFlash, 2, 100000);
  latin.styleMode[1] = kModeSd;
  PlanInput cjk = input(kModeSd, 2, 100000);
  Layout a{};
  Layout b{};
  ASSERT_TRUE(planLayout(latin, a));
  ASSERT_TRUE(planLayout(cjk, b));
  EXPECT_GE(uint64_t{a.geometry.indexSlots} * kIndexLoadPercent / 100,
            uint64_t{a.geometry.logSize} / kExpectedRecordFlash);
  EXPECT_GE(uint64_t{b.geometry.indexSlots} * kIndexLoadPercent / 100,
            uint64_t{b.geometry.logSize} / kExpectedRecordSd);
  EXPECT_LT(b.geometry.indexSlots, a.geometry.indexSlots);
}

TEST(GlyphStorePlan, StylesThatDoNotFitAreRefused) {
  Layout layout{};
  EXPECT_FALSE(planLayout(input(kModeFlash, 4, 900000), layout));
}

TEST(GlyphStorePlan, ATightMappingBudgetIsRefused) {
  Layout layout{};
  EXPECT_FALSE(planLayout(input(kModeFlash, 4, 460800, 12), layout));
}

TEST(GlyphStorePlan, TheIndexHoldsWhatTheLogHolds) {
  // The index reaches 70 % no earlier than the log fills with typical records, so the store is not
  // wiped (and erased) while half the log is still empty.
  for (const uint32_t bytes : {200000u, 460800u, 644096u}) {
    Layout layout{};
    ASSERT_TRUE(planLayout(input(kModeFlash, 4, bytes), layout));
    const Geometry& g = layout.geometry;
    EXPECT_GE(uint64_t{g.indexSlots} * kIndexLoadPercent / 100, uint64_t{g.logSize} / kExpectedRecordFlash) << bytes;
  }
}

TEST(GlyphStorePlan, BadInputIsRefused) {
  Layout layout{};
  EXPECT_TRUE(planLayout(input(kModeFlash, kMaxStyles, 200000), layout)) << "the most styles it accepts";
  EXPECT_FALSE(planLayout(input(kModeFlash, 0, 1000), layout));
  EXPECT_FALSE(planLayout(input(kModeFlash, kMaxStyles + 1, 1000), layout));
  EXPECT_FALSE(planLayout(input(2, 1, 1000), layout));
  PlanInput empty = input(kModeFlash, 2, 1000);
  empty.styleBytes[1] = 0;
  EXPECT_FALSE(planLayout(empty, layout));
}
