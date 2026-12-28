// A .cpfont family and its copy in the flash font area (SdCardFontManager::loadFamily, FlashFontPartition): the copy is
// drawn from while it is the card's file, and written again, once, when the file under that name is another one. A
// write erases the whole area, about ten seconds on a reader, so each test counts them. The area is simulated NOR
// flash, the card a folder of its own.
#include <gtest/gtest.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "EpdFontData.h"
#include "FlashFontPartition.h"
#include "GfxRenderer.h"
#include "HalStorage.h"
#include "SdCardFontManager.h"
#include "SdCardFontRegistry.h"
#include "SimFlashArea.h"
#include "SimNorFlash.h"

namespace {

namespace ffp = FlashFontPartition;
using Bytes = std::vector<uint8_t>;

constexpr uint32_t kAreaBytes = 1024 * 1024;  // 512 KB of it the font area, as in test/flash_area
constexpr uint32_t kHeaderBytes = 64;         // the file's header and its one style's entry

void putU16(Bytes& b, const size_t at, const uint16_t v) {
  b[at] = v & 0xFF;
  b[at + 1] = v >> 8;
}
void putU32(Bytes& b, const size_t at, const uint32_t v) {
  for (int i = 0; i < 4; i++) b[at + i] = (v >> (8 * i)) & 0xFF;
}

// A one-style v4 .cpfont with the glyphs '!' and up, `bitmapBytes` each. `ink` fills the bitmaps: another ink is
// another font of the same size.
Bytes cpfont(const uint32_t glyphs, const uint16_t bitmapBytes, const uint8_t ink) {
  const uint32_t glyphsAt = kHeaderBytes + sizeof(EpdUnicodeInterval);
  const uint32_t bitmapsAt = glyphsAt + glyphs * sizeof(EpdGlyph);
  Bytes b(bitmapsAt + glyphs * bitmapBytes, ink);
  std::fill(b.begin(), b.begin() + bitmapsAt, 0);
  const char magic[8] = {'C', 'P', 'F', 'O', 'N', 'T', '\0', '\0'};
  std::copy(magic, magic + 8, b.begin());
  putU16(b, 8, 4);  // version
  b[12] = 1;        // one style
  putU32(b, 32 + 4, 1);
  putU32(b, 32 + 8, glyphs);
  b[32 + 12] = 20;                                // advanceY
  putU16(b, 32 + 13, 16);                         // ascender
  putU16(b, 32 + 15, static_cast<uint16_t>(-4));  // descender
  putU32(b, 32 + 24, kHeaderBytes);
  putU32(b, kHeaderBytes, '!');
  putU32(b, kHeaderBytes + 4, '!' + glyphs - 1);
  for (uint32_t g = 0; g < glyphs; g++) {
    const size_t at = glyphsAt + g * sizeof(EpdGlyph);
    b[at] = 8;
    b[at + 1] = 8;
    putU16(b, at + 2, 10 << 4);
    putU16(b, at + 6, 8);
    putU16(b, at + 8, bitmapBytes);
    putU32(b, at + 12, g * bitmapBytes);
  }
  return b;
}

// Flash that no longer takes all that is written to it: from kWornFrom on, past what a font is opened with, every byte
// comes back with a bit missing.
class WornFlash final : public NorFlash {
 public:
  static constexpr uint32_t kWornFrom = ffp::HEADER_BYTES + 4096;
  explicit WornFlash(SimNorFlash& flash) : flash_(flash) {}
  uint32_t size() const override { return flash_.size(); }
  bool read(const uint32_t offset, void* dst, const uint32_t len) const override {
    return flash_.read(offset, dst, len);
  }
  bool program(const uint32_t offset, const void* src, const uint32_t len) override {
    const auto* const from = static_cast<const uint8_t*>(src);
    Bytes kept(from, from + len);
    for (uint32_t i = 0; i < len; ++i) {
      if (offset + i >= kWornFrom) kept[i] &= 0xFE;
    }
    return flash_.program(offset, kept.data(), len);
  }
  bool erase(const uint32_t offset, const uint32_t len) override { return flash_.erase(offset, len); }
  const uint8_t* map(const uint32_t offset, const uint32_t len) override { return flash_.map(offset, len); }
  void unmap(const uint8_t* mapped) override { flash_.unmap(mapped); }
  uint32_t freeMapPages() const override { return flash_.freeMapPages(); }

 private:
  SimNorFlash& flash_;
};

class CardFontCopyTest : public ::testing::Test {
 protected:
  void SetUp() override {
    dir = std::filesystem::temp_directory_path() / ("card_font_copy_" + std::to_string(::getpid()));
    std::filesystem::create_directories(dir);
    sim_area::use(&area);
    family.name = "Bitter";
  }
  void TearDown() override {
    manager.reset();
    ffp::unmap();
    sim_area::use(nullptr);
    HalFile::failReadsOf.clear();
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
  }

  std::string pathOf(const uint8_t points) const {
    return (dir / ("Bitter_" + std::to_string(points) + ".cpfont")).string();
  }

  // Puts `bytes` on the card as the family's file of that size, in place of what was there, as an update does.
  void install(const uint8_t points, const Bytes& bytes) {
    const std::string path = pathOf(points);
    std::FILE* const f = std::fopen(path.c_str(), "wb");
    ASSERT_NE(nullptr, f);
    if (!bytes.empty()) {  // an empty vector's data() may be null, which fwrite does not take
      ASSERT_EQ(bytes.size(), std::fwrite(bytes.data(), 1, bytes.size(), f));
    }
    std::fclose(f);
    for (SdCardFontFileInfo& file : family.files) {
      if (file.pointSize == points) {
        file.fileBytes = static_cast<uint32_t>(bytes.size());
        return;
      }
    }
    family.files.push_back({path, points, 0, static_cast<uint32_t>(bytes.size())});
  }

  // Opens a book in the font: loads it, and closes it again. How many times that wrote the font area.
  uint32_t writesToOpen(const uint8_t points, const FlashCachePolicy policy = FlashCachePolicy::ReadWrite) {
    const uint32_t before = area.eraseCalls();
    popups = 0;
    EXPECT_TRUE(manager->loadFamily(family, renderer, points, [this] { ++popups; }, policy));
    fromFlash = ffp::isMapped();
    EXPECT_FALSE(renderer.fonts.empty());
    manager->unloadAll(renderer);
    const uint32_t writes = area.eraseCalls() - before;
    EXPECT_EQ(writes, popups) << "the \"Loading font\" popup shows with a write, and only then";
    return writes;
  }

  // What the area holds for that size.
  Bytes copyOf(const uint8_t points) {
    const uint8_t* data = nullptr;
    size_t size = 0;
    if (!ffp::mmap("Bitter", points, &data, &size)) return {};
    Bytes copy(data, data + size);
    ffp::unmap();
    return copy;
  }

  std::filesystem::path dir;
  SimNorFlash area{kAreaBytes};
  GfxRenderer renderer;
  SdCardFontFamilyInfo family;
  std::unique_ptr<SdCardFontManager> manager = std::make_unique<SdCardFontManager>();
  uint32_t popups = 0;
  bool fromFlash = false;
};

}  // namespace

TEST_F(CardFontCopyTest, AFontIsWrittenOnceHoweverOftenItIsOpened) {
  const Bytes font = cpfont(90, 40, 0x55);
  install(14, font);
  EXPECT_EQ(1u, writesToOpen(14));
  EXPECT_EQ(font, copyOf(14));
  for (int again = 0; again < 3; ++again) {
    EXPECT_EQ(0u, writesToOpen(14));
    EXPECT_TRUE(fromFlash);
  }
}

TEST_F(CardFontCopyTest, AFontSmallerThanOneComparedPieceIsWrittenOnceToo) {
  install(14, cpfont(3, 8, 0x55));
  EXPECT_EQ(1u, writesToOpen(14));
  EXPECT_EQ(0u, writesToOpen(14));
  install(14, cpfont(3, 8, 0x56));
  EXPECT_EQ(1u, writesToOpen(14));
  EXPECT_EQ(0u, writesToOpen(14));
}

TEST_F(CardFontCopyTest, AnUpdatedFontOfAnotherSizeIsWrittenOnceMore) {
  install(14, cpfont(90, 40, 0x55));
  ASSERT_EQ(1u, writesToOpen(14));
  const Bytes update = cpfont(91, 40, 0x55);
  install(14, update);
  EXPECT_EQ(1u, writesToOpen(14));
  EXPECT_TRUE(fromFlash);
  EXPECT_EQ(update, copyOf(14));
  EXPECT_EQ(0u, writesToOpen(14));
}

TEST_F(CardFontCopyTest, AnUpdatedFontOfTheSameSizeIsWrittenOnceMore) {
  install(14, cpfont(90, 40, 0x55));
  ASSERT_EQ(1u, writesToOpen(14));
  const Bytes update = cpfont(90, 40, 0x5D);
  install(14, update);
  EXPECT_EQ(1u, writesToOpen(14));
  EXPECT_EQ(update, copyOf(14));
  EXPECT_EQ(0u, writesToOpen(14));
}

TEST_F(CardFontCopyTest, AChangeInTheFirstOrTheLastByteIsSeen) {
  Bytes font = cpfont(90, 40, 0x55);
  install(14, font);
  ASSERT_EQ(1u, writesToOpen(14));
  font.back() ^= 1;
  install(14, font);
  EXPECT_EQ(1u, writesToOpen(14));
  font[11] ^= 0x80;  // in the file's header, where nothing reads it
  install(14, font);
  EXPECT_EQ(1u, writesToOpen(14));
  EXPECT_EQ(font, copyOf(14));
}

TEST_F(CardFontCopyTest, AFamilysSizesAreWrittenTogetherAndAgainWhenTheOneOpenedChanged) {
  install(12, cpfont(80, 30, 0x55));
  install(14, cpfont(80, 40, 0x55));
  EXPECT_EQ(1u, writesToOpen(12));
  EXPECT_EQ(0u, writesToOpen(14));
  const Bytes update = cpfont(81, 40, 0x55);
  install(14, update);
  EXPECT_EQ(0u, writesToOpen(12)) << "12 pt is as it was";
  EXPECT_EQ(1u, writesToOpen(14));
  EXPECT_EQ(update, copyOf(14));
  EXPECT_EQ(0u, writesToOpen(12));
  EXPECT_EQ(0u, writesToOpen(14));
}

TEST_F(CardFontCopyTest, APreviewOfAnUpdatedFontReadsTheCardAndWritesNothing) {
  const Bytes font = cpfont(90, 40, 0x55);
  install(14, font);
  ASSERT_EQ(1u, writesToOpen(14));
  EXPECT_EQ(0u, writesToOpen(14, FlashCachePolicy::ReadOnly));
  EXPECT_TRUE(fromFlash);

  install(14, cpfont(91, 40, 0x55));
  const uint32_t programs = area.programCalls();
  EXPECT_EQ(0u, writesToOpen(14, FlashCachePolicy::ReadOnly));
  EXPECT_FALSE(fromFlash);
  EXPECT_EQ(programs, area.programCalls());
  EXPECT_EQ(font, copyOf(14)) << "the old copy stays until a book is opened in the font";
}

TEST_F(CardFontCopyTest, AFileThatCannotBeComparedLeavesTheCopyInUse) {
  const Bytes font = cpfont(90, 40, 0x55);
  install(14, font);
  ASSERT_EQ(1u, writesToOpen(14));
  HalFile::failReadsOf = "Bitter_14.cpfont";
  EXPECT_EQ(0u, writesToOpen(14));
  EXPECT_TRUE(fromFlash);
  HalFile::failReadsOf.clear();
  std::filesystem::remove(pathOf(14));
  EXPECT_EQ(0u, writesToOpen(14));
  EXPECT_TRUE(fromFlash);
  install(14, {});  // an empty file is no font: an upload that broke off
  EXPECT_EQ(0u, writesToOpen(14));
  EXPECT_TRUE(fromFlash);
  EXPECT_EQ(font, copyOf(14));
}

TEST_F(CardFontCopyTest, AFileListedWithoutASizeIsComparedLikeAnyOther) {
  install(14, cpfont(90, 40, 0x55));
  family.files.front().fileBytes = 0;
  EXPECT_EQ(1u, writesToOpen(14));
  EXPECT_EQ(0u, writesToOpen(14));
}

TEST_F(CardFontCopyTest, FlashThatDoesNotKeepTheCopyIsWrittenOnceAStart) {
  WornFlash worn(area);
  sim_area::use(&worn);
  install(14, cpfont(90, 40, 0x55));
  EXPECT_EQ(1u, writesToOpen(14));
  EXPECT_FALSE(fromFlash) << "a copy that came out wrong is not drawn from";
  for (int again = 0; again < 3; ++again) {
    EXPECT_EQ(0u, writesToOpen(14));
    EXPECT_FALSE(fromFlash);
  }
}
