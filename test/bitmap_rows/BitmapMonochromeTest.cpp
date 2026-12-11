// Bitmap::readNextRow() for a picture drawn on the B/W plane alone (BitmapLevels::Monochrome, the sleep screen's 1-bit
// filters). GfxRenderer::drawBitmap() in BW mode draws every value below white black, so the rows must hold black (0)
// and white (3) only, dithered to two levels: the 4-level dither's grays came out solid black there.

#include <gtest/gtest.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "Bitmap.h"

namespace {

namespace fs = std::filesystem;

constexpr int kSide = 64;

void putLE16(std::vector<uint8_t>& out, const uint16_t v) {
  out.push_back(static_cast<uint8_t>(v));
  out.push_back(static_cast<uint8_t>(v >> 8));
}

void putLE32(std::vector<uint8_t>& out, const uint32_t v) {
  for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}

// A bottom-up BMP of `bpp` bits with a gray palette of `paletteLums`, each pixel's index (its gray at 24 bits) from
// `indexAt`.
void writeBmp(const std::string& path, const uint16_t bpp, const std::vector<uint8_t>& paletteLums,
              const std::function<uint8_t(int x, int y)>& indexAt) {
  const int rowBytes = ((kSide * bpp + 31) / 32) * 4;
  const auto colors = static_cast<uint32_t>(paletteLums.size());
  const uint32_t pixelOffset = 14 + 40 + colors * 4;
  std::vector<uint8_t> out;
  out.push_back('B');
  out.push_back('M');
  putLE32(out, pixelOffset + static_cast<uint32_t>(rowBytes * kSide));
  putLE32(out, 0);
  putLE32(out, pixelOffset);
  putLE32(out, 40);
  putLE32(out, kSide);
  putLE32(out, kSide);
  putLE16(out, 1);
  putLE16(out, bpp);
  putLE32(out, 0);
  putLE32(out, static_cast<uint32_t>(rowBytes * kSide));
  putLE32(out, 2835);
  putLE32(out, 2835);
  putLE32(out, colors);
  putLE32(out, colors);
  for (const uint8_t lum : paletteLums) {
    for (int c = 0; c < 3; ++c) out.push_back(lum);
    out.push_back(0);
  }
  for (int y = 0; y < kSide; ++y) {
    std::vector<uint8_t> row(static_cast<size_t>(rowBytes), 0);
    for (int x = 0; x < kSide; ++x) {
      if (bpp == 24) {
        for (int c = 0; c < 3; ++c) row[static_cast<size_t>(x * 3 + c)] = indexAt(x, y);
        continue;
      }
      const int bit = x * bpp;
      row[static_cast<size_t>(bit / 8)] |= static_cast<uint8_t>(indexAt(x, y) << (8 - bpp - bit % 8));
    }
    out.insert(out.end(), row.begin(), row.end());
  }
  FILE* f = std::fopen(path.c_str(), "wb");
  ASSERT_NE(f, nullptr);
  std::fwrite(out.data(), 1, out.size(), f);
  std::fclose(f);
}

std::vector<uint8_t> grayRamp() {
  std::vector<uint8_t> lums(256);
  for (int i = 0; i < 256; ++i) lums[static_cast<size_t>(i)] = static_cast<uint8_t>(i);
  return lums;
}

// How many pixels of each 2-bit value the whole picture reads as.
struct Counts {
  int value[4] = {};
  int total() const { return value[0] + value[1] + value[2] + value[3]; }
  double whiteShare() const { return static_cast<double>(value[3]) / total(); }
};

class BitmapMonochromeTest : public ::testing::Test {
 protected:
  void SetUp() override {
    dir_ = fs::temp_directory_path() / ("bitmap_monochrome_" + std::to_string(getpid()));
    fs::remove_all(dir_);
    fs::create_directories(dir_);
    path_ = (dir_ / "picture.bmp").string();
  }
  void TearDown() override { fs::remove_all(dir_); }

  Counts read(const BitmapLevels levels) {
    Counts counts;
    FsFile file;
    EXPECT_TRUE(Storage.openFileForRead("T", path_, file));
    Bitmap bitmap(file, true, BitmapToneMapping::None, adaptive_tone::EQ_BLEND_NUM, levels);
    EXPECT_EQ(bitmap.parseHeaders(), BmpReaderError::Ok);
    std::vector<uint8_t> raw(static_cast<size_t>(bitmap.getRowBytes()));
    std::vector<uint8_t> row(static_cast<size_t>((kSide + 3) / 4));
    for (int y = 0; y < kSide; ++y) {
      EXPECT_EQ(bitmap.readNextRow(row.data(), raw.data()), BmpReaderError::Ok) << "row " << y;
      for (int x = 0; x < kSide; ++x) counts.value[(row[static_cast<size_t>(x / 4)] >> (6 - 2 * (x % 4))) & 3]++;
    }
    return counts;
  }

  fs::path dir_;
  std::string path_;
};

TEST_F(BitmapMonochromeTest, RowsHoldOnlyBlackAndWhite) {
  writeBmp(path_, 8, grayRamp(), [](const int x, const int y) { return static_cast<uint8_t>((x + y) * 2); });
  const Counts counts = read(BitmapLevels::Monochrome);
  EXPECT_EQ(counts.value[1], 0);
  EXPECT_EQ(counts.value[2], 0);
  EXPECT_GT(counts.value[0], 0);
  EXPECT_GT(counts.value[3], 0);
}

// The 4-level dither put a flat 128 on light gray, which the B/W plane draws black: no white at all.
TEST_F(BitmapMonochromeTest, AMidGrayKeepsItsShareOfWhite) {
  writeBmp(path_, 8, grayRamp(), [](int, int) { return uint8_t{128}; });
  const Counts counts = read(BitmapLevels::Monochrome);
  EXPECT_GT(counts.whiteShare(), 0.40);
  EXPECT_LT(counts.whiteShare(), 0.60);
}

// A 2-bit picture's palette is the native one, which the 4-level path maps without dithering: its grays need a dither
// of their own on the B/W plane too.
TEST_F(BitmapMonochromeTest, ANativeTwoBitGrayIsDitheredToo) {
  writeBmp(path_, 2, {0, 85, 170, 255}, [](int, int) { return uint8_t{2}; });
  const Counts counts = read(BitmapLevels::Monochrome);
  EXPECT_EQ(counts.value[1] + counts.value[2], 0);
  EXPECT_GT(counts.whiteShare(), 0.55);
  EXPECT_LT(counts.whiteShare(), 0.80);
}

// The four-level rendition every gray path draws keeps its grays.
TEST_F(BitmapMonochromeTest, FourLevelsKeepTheirGrays) {
  writeBmp(path_, 8, grayRamp(), [](int, int) { return uint8_t{128}; });
  const Counts counts = read(BitmapLevels::Gray4);
  EXPECT_GT(counts.value[1] + counts.value[2], counts.total() / 2);
}

// A 24-bit picture's pixels carry their own colours, and a palette in front of them is only a hint for displays with
// one. Black and white in it made the picture a native one, drawn without a dither: its grays in four flat bands.
TEST_F(BitmapMonochromeTest, ATrueColourPictureIsNoNativeOneForItsPalette) {
  writeBmp(path_, 24, {0, 255}, [](int, int) { return uint8_t{128}; });
  const Counts counts = read(BitmapLevels::Gray4);
  EXPECT_GT(counts.value[1], 0);
  EXPECT_GT(counts.value[2], 0);
}

// The hint may be longer than any palette a picture could be drawn from.
TEST_F(BitmapMonochromeTest, ATrueColourPictureOpensWhateverThePaletteCount) {
  writeBmp(path_, 24, std::vector<uint8_t>(300, 0), [](int, int) { return uint8_t{255}; });
  const Counts counts = read(BitmapLevels::Gray4);
  EXPECT_EQ(counts.value[3], counts.total());
}

}  // namespace
