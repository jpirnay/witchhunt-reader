// Installing a family into the glyph store and opening it.
#include <gtest/gtest.h>

#include <cstddef>
#include <cstring>
#include <utility>
#include <vector>

#include "GlyphStoreTestUtil.h"

using namespace glyphstore;
using namespace gst_test;

namespace {

class GlyphStoreInstall : public StoreTest {};

// Two 4 KB style blocks: style 0 in `first` mode, style 1 in `second`.
Layout twoStyleLayout(const uint8_t first, const uint8_t second) {
  Layout layout = smallLayout();
  layout.geometry.styleCount = 2;
  layout.styleOffset[1] = layout.styleOffset[0] + 4096;
  layout.styleSize[1] = 4096;
  layout.styleMode[0] = first;
  layout.styleMode[1] = second;
  return layout;
}

Layout twoStyleLayout(const uint8_t mode) { return twoStyleLayout(mode, mode); }

// An SD-mode style's record: its file on the card, and its outlines there, past the 4 KB block.
StyleInfo sdStyle(const uint32_t stamp = 0xCAFE) {
  StyleInfo info{};
  info.fileStamp = stamp;
  info.fileSize = 19700000;
  info.outlines = {356736, 4096, 3576385};
  return info;
}

// A flash-mode style's record: its file's size, the block's 4 KB by default (no CPac).
StyleInfo flashStyle(const uint32_t fileSize = 4096) {
  StyleInfo info{};
  info.fileSize = fileSize;
  return info;
}

}  // namespace

TEST_F(GlyphStoreInstall, ABlankChipIsNotInstalled) { EXPECT_EQ(OpenResult::NotInstalled, store.open(kIdentityA)); }

TEST_F(GlyphStoreInstall, AnInstalledStoreOpensEmpty) {
  ASSERT_TRUE(install(store, smallLayout()));
  ASSERT_EQ(OpenResult::Ready, store.open(kIdentityA));
  EXPECT_TRUE(store.isOpen());
  EXPECT_EQ(1, store.styleCount());
  StyleInfo info{};
  ASSERT_TRUE(store.styleInfo(0, info));
  EXPECT_EQ(kModeFlash, info.mode);
  EXPECT_EQ(0u, store.logUsed());
  EXPECT_EQ(0u, store.usedSlots());
  EXPECT_EQ(0u, store.usedPairSlots());
  EXPECT_FALSE(store.wipePending());
  EXPECT_NE(nullptr, store.logBase());
}

TEST_F(GlyphStoreInstall, AnotherFamilyIsReported) {
  ASSERT_TRUE(install(store, smallLayout(), kIdentityA));
  EXPECT_EQ(OpenResult::OtherFamily, store.open(kIdentityB));
  EXPECT_FALSE(store.isOpen());
  EXPECT_EQ(0u, flash.mappings());
}

TEST_F(GlyphStoreInstall, StyleDataIsReadableThroughTheMapping) {
  ASSERT_TRUE(installAndOpen(store, smallLayout()));
  const uint8_t* style = store.mapStyle(0);
  ASSERT_NE(nullptr, style);
  for (uint32_t i = 0; i < 4096; ++i) ASSERT_EQ(styleByte(0, i), style[i]) << i;
  EXPECT_EQ(nullptr, store.mapStyle(1));
}

TEST_F(GlyphStoreInstall, UntilFinishTheStoreIsNotInstalled) {
  const Layout layout = smallLayout();
  ASSERT_TRUE(store.beginInstall(layout, kIdentityA, styleInfos(layout).data()));
  const std::vector<uint8_t> data(layout.styleSize[0], 0x11);
  ASSERT_TRUE(store.writeStyleData(0, 0, data.data(), static_cast<uint32_t>(data.size())));
  {
    FlashGlyphStore other(flash);
    EXPECT_EQ(OpenResult::NotInstalled, other.open(kIdentityA));
  }
  ASSERT_TRUE(store.finishInstall());
  EXPECT_EQ(OpenResult::Ready, store.open(kIdentityA));
}

TEST_F(GlyphStoreInstall, AnInstallAbandonedByOpenCannotBeFinishedLater) {
  ASSERT_TRUE(store.beginInstall(smallLayout(), kIdentityA, styleInfos(smallLayout()).data()));
  EXPECT_EQ(OpenResult::NotInstalled, store.open(kIdentityA));
  EXPECT_FALSE(store.finishInstall());  // the half-done install was dropped, not left to write a stale header
}

TEST(GlyphStoreInstallCut, ACutAnywhereInTheHeaderWriteReadsAsNotInstalled) {
  const Layout layout = smallLayout();
  for (const bool partial : {false, true}) {
    for (uint32_t cut = 0; cut < sizeof(Header); ++cut) {
      SimNorFlash flash(kFlashBytes);
      FlashGlyphStore store(flash);
      ASSERT_TRUE(store.beginInstall(layout, kIdentityA, styleInfos(layout).data()));
      flash.partialCut(partial);
      flash.cutAfterSteps(cut);
      EXPECT_FALSE(store.finishInstall());
      flash.powerCycle();
      FlashGlyphStore reopened(flash);
      const OpenResult result = reopened.open(kIdentityA);
      // Only a partly programmed last byte can complete the header by chance.
      const bool lastByteByChance = partial && cut == sizeof(Header) - 1 && result == OpenResult::Ready;
      EXPECT_TRUE(result == OpenResult::NotInstalled || lastByteByChance) << "cut " << cut << " partial " << partial;
    }
  }
}

TEST_F(GlyphStoreInstall, InstallingOnABlankChipErasesNothing) {
  ASSERT_TRUE(installAndOpen(store, smallLayout()));
  EXPECT_EQ(0u, flash.eraseCalls());
}

TEST_F(GlyphStoreInstall, OpenFailsCleanlyWhenTheRegionsCannotBeMapped) {
  ASSERT_TRUE(install(store, smallLayout()));
  flash.setFreePages(0);
  EXPECT_EQ(OpenResult::MapFailed, store.open(kIdentityA));
  EXPECT_FALSE(store.isOpen());
  EXPECT_EQ(0u, flash.mappings());
  flash.setFreePages(32);
  EXPECT_EQ(OpenResult::Ready, store.open(kIdentityA));
}

TEST_F(GlyphStoreInstall, ALayoutOutsideTheChipIsRefused) {
  Layout tooLong = smallLayout();
  tooLong.geometry.logSize = kFlashBytes;  // runs past the end
  EXPECT_FALSE(store.beginInstall(tooLong, kIdentityA, styleInfos(tooLong).data()));
  Layout overlapping = smallLayout();
  overlapping.styleSize[0] = 70000;  // into the index
  EXPECT_FALSE(store.beginInstall(overlapping, kIdentityA, styleInfos(overlapping).data()));
  Layout tinyIndex = smallLayout(kMaxProbe - 1);  // a probe could wrap onto itself
  EXPECT_FALSE(store.beginInstall(tinyIndex, kIdentityA, styleInfos(tinyIndex).data()));
  EXPECT_EQ(0u, flash.eraseCalls());
  EXPECT_EQ(0u, flash.programCalls());
}

TEST_F(GlyphStoreInstall, AnSdModeStyleNeedsItsOutlinesInItsFileAndPastItsBlock) {
  const Layout layout = twoStyleLayout(kModeSd);
  EXPECT_FALSE(store.beginInstall(layout, kIdentityA, nullptr));  // no files
  StyleInfo info[kMaxStyles] = {sdStyle(), sdStyle()};
  info[1].outlines.fontOffset = 4000;  // inside the block, where its tables are
  EXPECT_FALSE(store.beginInstall(layout, kIdentityA, info));
  info[1] = sdStyle();
  info[1].fileSize = info[1].outlines.fileOffset + info[1].outlines.length - 1;  // past the end of the file
  EXPECT_FALSE(store.beginInstall(layout, kIdentityA, info));
  info[1] = sdStyle();
  info[1].outlines.fontOffset = 0xFFFFFF00u;  // its end would wrap
  EXPECT_FALSE(store.beginInstall(layout, kIdentityA, info));
  EXPECT_EQ(0u, flash.eraseCalls());
  EXPECT_EQ(0u, flash.programCalls());
}

TEST_F(GlyphStoreInstall, AStyleOfAnUnknownModeIsRefused) {
  const StyleInfo info[kMaxStyles] = {flashStyle(), sdStyle()};
  EXPECT_FALSE(store.beginInstall(twoStyleLayout(kModeFlash, kModeSd + 1), kIdentityA, info));
  EXPECT_TRUE(store.beginInstall(twoStyleLayout(kModeFlash, kModeSd), kIdentityA, info));
}

TEST_F(GlyphStoreInstall, AFlashModeStyleKeepsItsFileSize) {
  // A file of 3,999 bytes, its CPac from 4,000 to the block's end.
  const Layout layout = smallLayout();
  const StyleInfo info[kMaxStyles] = {flashStyle(3999)};
  ASSERT_TRUE(store.beginInstall(layout, kIdentityA, info));
  const std::vector<uint8_t> data(layout.styleSize[0], 0x5A);
  ASSERT_TRUE(store.writeStyleData(0, 0, data.data(), static_cast<uint32_t>(data.size())));
  ASSERT_TRUE(store.finishInstall());
  ASSERT_EQ(OpenResult::Ready, store.open(kIdentityA));
  StyleInfo read{};
  ASSERT_TRUE(store.styleInfo(0, read));
  EXPECT_EQ(kModeFlash, read.mode);
  EXPECT_EQ(3999u, read.fileSize);
  EXPECT_EQ(4096u, read.size);
  EXPECT_EQ(0u, read.fileStamp);  // flash mode takes the file's size alone
}

TEST_F(GlyphStoreInstall, AFlashModeFileLargerThanItsBlockIsRefused) {
  ASSERT_TRUE(install(store, smallLayout()));
  const uint32_t erases = flash.eraseCalls();
  const uint32_t programs = flash.programCalls();
  Layout layout = smallLayout();
  layout.styleSize[0] = 4095;
  // No file; one past the block; and one whose CPac would start past the block's end (4,094 aligns to 4,096).
  for (const uint32_t fileSize : {0u, 4096u, 4094u}) {
    const StyleInfo info[kMaxStyles] = {flashStyle(fileSize)};
    EXPECT_FALSE(store.beginInstall(layout, kIdentityA, info)) << fileSize;
  }
  EXPECT_EQ(erases, flash.eraseCalls());  // refused before anything is erased
  EXPECT_EQ(programs, flash.programCalls());
  EXPECT_EQ(OpenResult::Ready, store.open(kIdentityA));  // the store installed before is still there
  // A file the block's size has no CPac, aligned or not.
  const StyleInfo whole[kMaxStyles] = {flashStyle(4095)};
  EXPECT_TRUE(store.beginInstall(layout, kIdentityA, whole));
}

TEST_F(GlyphStoreInstall, AnSdModeStyleKeepsItsFileAndOutlines) {
  const Layout layout = twoStyleLayout(kModeSd);
  StyleInfo info[kMaxStyles] = {sdStyle(), sdStyle(0xBEEF)};
  ASSERT_TRUE(install(store, layout, kIdentityA, info));
  ASSERT_EQ(OpenResult::Ready, store.open(kIdentityA));
  StyleInfo read{};
  ASSERT_TRUE(store.styleInfo(1, read));
  EXPECT_EQ(kModeSd, read.mode);
  EXPECT_EQ(0xBEEFu, read.fileStamp);
  EXPECT_EQ(19700000u, read.fileSize);
  EXPECT_EQ(356736u, read.outlines.fileOffset);
  EXPECT_EQ(4096u, read.outlines.fontOffset);
  EXPECT_EQ(3576385u, read.outlines.length);
  EXPECT_EQ(layout.styleOffset[1], read.offset);
}

namespace {

// A body in flash mode (styles of 3 and 1 pages) and an accent in SD mode (tables of 2 and 1), planned as a load plans
// them: the header page, 7 pages of styles, an index page, a pair page and the log.
constexpr uint32_t kMixedStyleBytes[4] = {3 * kPageBytes - 100, 5000, kPageBytes + 4464, 6000};

struct MixedSet {
  explicit MixedSet(const uint32_t freePages) : flash(20 * kPageBytes, freePages), store(flash) {
    PlanInput in{};
    in.styleCount = 4;
    in.usableBytes = flash.size();
    in.freeMapPages = freePages;
    StyleInfo info[kMaxStyles] = {};
    for (uint8_t s = 0; s < 4; ++s) {
      in.styleBytes[s] = kMixedStyleBytes[s];
      in.styleMode[s] = s < 2 ? kModeFlash : kModeSd;
      if (s < 2) continue;
      info[s] = sdStyle();
      info[s].outlines.fontOffset = 2 * kPageBytes;
    }
    planned = planLayout(in, layout) && install(store, layout, kIdentityA, info);
  }

  // Style `s` mapped where its block is; its bytes, read through the mapping.
  void expectMapped(const uint8_t s) {
    const uint8_t* const mapped = store.mapStyle(s);
    ASSERT_NE(nullptr, mapped) << unsigned{s};
    EXPECT_EQ(layout.styleOffset[s], static_cast<uint32_t>(mapped - flash.raw())) << unsigned{s};
    EXPECT_EQ(styleByte(s, 9), mapped[9]) << unsigned{s};
    EXPECT_EQ(styleByte(s, kMixedStyleBytes[s] - 1), mapped[kMixedStyleBytes[s] - 1]) << unsigned{s};
  }

  SimNorFlash flash;
  FlashGlyphStore store;
  Layout layout{};
  bool planned = false;
};

}  // namespace

TEST(GlyphStoreStyleWindow, EveryStyleMapsAloneInTheLargestOnesPages) {
  MixedSet set{14};
  ASSERT_TRUE(set.planned);
  ASSERT_EQ(OpenResult::Ready, set.store.open(kIdentityA));
  EXPECT_EQ(1u, set.flash.mappings());  // the glyph regions: no style is mapped before it is asked for
  const uint32_t freePages = set.flash.freeMapPages();
  for (const uint8_t s : {0, 1, 2, 3, 0, 3, 1, 2, 0, 2}) {
    set.expectMapped(s);
    EXPECT_EQ(2u, set.flash.mappings());
    EXPECT_EQ(freePages - 3, set.flash.freeMapPages()) << unsigned{s};
  }
  set.store.close();
  EXPECT_EQ(0u, set.flash.mappings());
}

TEST(GlyphStoreStyleWindow, AStyleBesideTheMappedOneIsReadThroughTheSameMapping) {
  MixedSet set{14};
  ASSERT_TRUE(set.planned);
  ASSERT_EQ(OpenResult::Ready, set.store.open(kIdentityA));
  const uint8_t* const bold = set.store.mapStyle(1);  // one page, and the two after it: the accent's regular
  ASSERT_NE(nullptr, bold);
  const uint8_t* const accent = set.store.mapStyle(2);
  EXPECT_EQ(bold + (set.layout.styleOffset[2] - set.layout.styleOffset[1]), accent);
  EXPECT_EQ(styleByte(1, 9), bold[9]);  // still mapped
  EXPECT_EQ(bold, set.store.mapStyle(1));
}

TEST(GlyphStoreStyleWindow, NoStylesMappingReachesThePagesWrittenWhileItIsMapped) {
  // ESP-IDF invalidates one mapping of a page after a write: a second one would go on showing what was there before.
  MixedSet set{14};
  ASSERT_TRUE(set.planned);
  ASSERT_EQ(OpenResult::Ready, set.store.open(kIdentityA));
  const Geometry& g = set.layout.geometry;
  for (uint8_t s = 0; s < 4; ++s) {
    set.expectMapped(s);
    for (uint32_t at = g.indexOffset; at < g.logOffset + g.logSize; at += kPageBytes) {
      EXPECT_EQ(1u, set.flash.mappingsOf(at)) << "style " << unsigned{s} << ", flash page " << at / kPageBytes;
    }
  }
}

TEST(GlyphStoreStyleWindow, TheLargestStyleMapsAfterATrieWasMappedBesideASmallOne) {
  // 14 free pages: the log takes what 3 style pages and 2 spare leave. A hyphenation trie of 2 pages, mapped beside the
  // one-page style, would leave that style's page alone, and 2 past the trie, had the style mapped its own pages.
  MixedSet set{14};
  ASSERT_TRUE(set.planned);
  ASSERT_EQ(OpenResult::Ready, set.store.open(kIdentityA));
  set.expectMapped(1);
  const uint8_t* const trie = set.flash.map(0, 2 * kPageBytes);
  ASSERT_NE(nullptr, trie);
  set.expectMapped(0);
  set.expectMapped(3);
  set.expectMapped(0);
  set.flash.unmap(trie);
}

TEST_F(GlyphStoreInstall, FlashModeMapsOneStyleAtATime) {
  ASSERT_TRUE(install(store, twoStyleLayout(kModeFlash)));
  ASSERT_EQ(OpenResult::Ready, store.open(kIdentityA));
  ASSERT_NE(nullptr, store.mapStyle(0));
  const uint8_t* italic = store.mapStyle(1);
  ASSERT_NE(nullptr, italic);
  EXPECT_EQ(styleByte(1, 9), italic[9]);
  EXPECT_EQ(2u, flash.mappings());  // the glyph regions and the one style
  store.close();
  EXPECT_EQ(0u, flash.mappings());
}

TEST_F(GlyphStoreInstall, UnmapStyleGivesTheOneStyleBackUntilItIsAskedFor) {
  ASSERT_TRUE(install(store, twoStyleLayout(kModeFlash)));
  ASSERT_EQ(OpenResult::Ready, store.open(kIdentityA));
  EXPECT_FALSE(store.unmapStyle());  // none mapped yet
  ASSERT_NE(nullptr, store.mapStyle(1));
  EXPECT_EQ(2u, flash.mappings());
  EXPECT_TRUE(store.unmapStyle());
  EXPECT_EQ(1u, flash.mappings());  // the glyph regions stay
  EXPECT_FALSE(store.unmapStyle());
  const uint8_t* italic = store.mapStyle(1);  // the same style again: mapped, not taken for still there
  ASSERT_NE(nullptr, italic);
  EXPECT_EQ(styleByte(1, 9), italic[9]);
  EXPECT_EQ(2u, flash.mappings());
  EXPECT_TRUE(store.unmapStyle());
  store.close();
  EXPECT_EQ(0u, flash.mappings());
}

TEST_F(GlyphStoreInstall, UnmapStyleGivesAnSdModeStyleBackToo) {
  StyleInfo info[kMaxStyles] = {sdStyle(), sdStyle()};
  ASSERT_TRUE(install(store, twoStyleLayout(kModeSd), kIdentityA, info));
  ASSERT_EQ(OpenResult::Ready, store.open(kIdentityA));
  ASSERT_NE(nullptr, store.mapStyle(1));
  EXPECT_EQ(2u, flash.mappings());
  EXPECT_TRUE(store.unmapStyle());
  EXPECT_EQ(1u, flash.mappings());
  const uint8_t* italic = store.mapStyle(1);
  ASSERT_NE(nullptr, italic);
  EXPECT_EQ(styleByte(1, 5), italic[5]);
}

namespace {

// An older header: its first fields as this version has them, with that version's number and size (version 1: one
// family's four style blocks, 648 B; version 2: eight blocks with table maps, 1,240 B), its check valid.
struct OldHeader {
  uint32_t magic;
  uint16_t version;
  uint16_t headerBytes;
  uint8_t identity[kIdentityBytes];
  Geometry geometry;
  StyleInfo styles[1];
  uint32_t check;
};

}  // namespace

TEST(GlyphStoreOlderVersions, AnOlderStoreIsInstalledOverAndHoldsNothingOfIt) {
  for (const auto& [version, bytes] : {std::pair<uint16_t, uint16_t>{1, 648}, {2, 1240}}) {
    // What older firmware left: a header, a face (size) table entry, and a glyph with its slot.
    SimNorFlash flash(kFlashBytes);
    FlashGlyphStore store(flash);
    const Layout layout = smallLayout();
    OldHeader old{};
    old.magic = kMagic;
    old.version = version;
    old.headerBytes = bytes;
    std::memcpy(old.identity, kIdentityA, kIdentityBytes);
    old.geometry = layout.geometry;
    old.styles[0].offset = layout.styleOffset[0];
    old.styles[0].size = layout.styleSize[0];
    old.check = fnv1a(&old, offsetof(OldHeader, check));
    ASSERT_TRUE(flash.program(0, &old, sizeof old));
    const FaceEntry size{29 << 6, 0};
    ASSERT_TRUE(flash.program(kFaceTableOffset, &size, sizeof size));
    const uint32_t key = makeKey('A', 0, 0);
    writeRawRecord(flash, layout, 0, key, 9, 12);
    const Slot slot{key, kRecordHeaderBytes};
    ASSERT_TRUE(flash.program(layout.geometry.indexOffset + homeSlot(key, layout.geometry.indexSlots) * kSlotBytes,
                              &slot, sizeof slot));

    EXPECT_EQ(OpenResult::NotInstalled, store.open(kIdentityA)) << version;
    ASSERT_TRUE(installAndOpen(store, layout)) << version;  // claims faces 0-3 afresh: the old entry was erased
    EXPECT_GT(flash.eraseCalls(), 0u);
    EXPECT_EQ(Lookup::NotStored, store.find(key, nullptr)) << version;
    EXPECT_EQ(0u, store.logUsed());
    EXPECT_EQ(0u, store.usedSlots());
    EXPECT_EQ(0u, flash.reprograms());
  }
}

TEST_F(GlyphStoreInstall, AHeaderThatPassesItsCheckButDescribesOverlappingStylesIsNotInstalled) {
  ASSERT_TRUE(install(store, twoStyleLayout(kModeFlash)));
  Header header{};
  ASSERT_TRUE(flash.read(0, &header, sizeof header));
  header.styles[0].size = 8192;  // now runs into style 1
  header.check = fnv1a(&header, offsetof(Header, check));
  ASSERT_TRUE(flash.erase(0, kSectorBytes));
  ASSERT_TRUE(flash.program(0, &header, sizeof header));
  EXPECT_EQ(OpenResult::NotInstalled, store.open(kIdentityA));
}

TEST_F(GlyphStoreInstall, APlanForALargePartitionInstalls) {
  // 8 MiB of partition: the planner keeps the log inside what beginInstall() accepts.
  constexpr uint32_t kBig = 128 * kPageBytes;
  SimNorFlash big(kBig, 200);
  FlashGlyphStore store(big);
  PlanInput in{};
  in.styleCount = 1;
  in.styleMode[0] = kModeFlash;
  in.styleBytes[0] = 4096;
  in.usableBytes = kBig;
  in.freeMapPages = 200;
  Layout layout{};
  ASSERT_TRUE(planLayout(in, layout));
  ASSERT_TRUE(install(store, layout));
  ASSERT_EQ(OpenResult::Ready, store.open(kIdentityA));
  EXPECT_EQ(layout.geometry.logSize, store.geometry().logSize);
  EXPECT_EQ(layout.geometry.logSize / layout.geometry.segmentBytes, store.segmentCount());
  EXPECT_EQ(0u, big.violations());
  EXPECT_EQ(0u, big.reprograms());
}

TEST_F(GlyphStoreInstall, ALayoutWithBadSegmentsIsRefused) {
  SimNorFlash big(5u << 20);  // room for every log below, so only its segment count or size refuses it
  FlashGlyphStore store(big);
  const auto infos = styleInfos(smallLayout());  // every layout below has smallLayout()'s style
  const StyleInfo* const info = infos.data();
  for (const uint32_t segment : {0u, 1000u, 24576u /* does not divide 64 KB */, 32768u /* 2 segments */}) {
    EXPECT_FALSE(store.beginInstall(smallLayout(1024, 512, 65536, segment), kIdentityA, info)) << segment;
  }
  // 65 segments: one past kMaxSegments.
  EXPECT_FALSE(store.beginInstall(smallLayout(1024, 512, 65 * kSectorBytes, kSectorBytes), kIdentityA, info));
  // The log stays under kMaxLogBytes: 64 segments of 64 KB are exactly 4 MiB, 63 are not.
  EXPECT_FALSE(store.beginInstall(smallLayout(1024, 512, 64 * kPageBytes, kPageBytes), kIdentityA, info));
  EXPECT_TRUE(store.beginInstall(smallLayout(1024, 512, 63 * kPageBytes, kPageBytes), kIdentityA, info));
  EXPECT_TRUE(store.beginInstall(smallLayout(1024, 512, 64 * kSectorBytes, kSectorBytes), kIdentityA, info));
}
