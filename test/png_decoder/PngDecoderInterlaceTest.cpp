// Adam7-interlaced PNGs, drawn from their last pass alone (image decoder review 2026-11-30, C5; they used to be
// refused, and the picture dropped). Pass 7 holds the odd rows whole: rows 2k and 2k + 1 both come out as the
// picture's row 2k + 1, and an odd height's last row repeats the one above it. Passes 1-6 are inflated and dropped.
//
// Each interlaced PNG is checked against its plain twin, the same pixels without interlacing, which the decoder took
// before: every colour type and depth, sizes down to the ones that leave passes empty (an empty pass has no bytes in
// the stream, not even filter bytes), each pass's rows under all five filters.
#include <InflateReader.h>
#include <PngStreamDecoder.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "PngTestImage.h"

namespace {

using png_test::Image;

// The picture's row interlaced row y shows.
uint32_t shownRow(const uint32_t y, const uint32_t height) { return (y | 1u) < height ? (y | 1u) : y - 1; }

class PngDecoderInterlace : public ::testing::Test {
 protected:
  void SetUp() override {
    path_ = (std::filesystem::temp_directory_path() /
             (std::string("png-interlace-") + ::testing::UnitTest::GetInstance()->current_test_info()->name() + "-" +
              std::to_string(getpid()) + ".png"))
                .string();
  }
  void TearDown() override { std::remove(path_.c_str()); }

  struct Rows {
    bool begun = false;
    PngStreamDecoder::Info info;
    std::vector<std::vector<uint8_t>> composited, gray, alpha;
    bool pastTheEnd = true;  // nextRow() refused a row after the last
  };

  // Every row nextRow() gives of the PNG at `at` in `file`, composited and as grey and alpha; `skip(y)` rows go through
  // skipRow() instead.
  template <class Skip>
  static Rows decodeAt(FsFile& file, const size_t at, const Skip& skip) {
    Rows out;
    for (const bool withAlpha : {false, true}) {
      EXPECT_TRUE(file.seekSet(at));
      PngStreamDecoder decoder;
      out.begun = decoder.begin(file, out.info);
      if (!out.begun) return out;
      const uint32_t w = out.info.width;
      for (uint32_t y = 0; y < out.info.height; ++y) {
        std::vector<uint8_t> g(w, 0x5B), a(w, 0x5B);
        if (skip(y)) {
          EXPECT_TRUE(decoder.skipRow()) << "row " << y;
          g.clear();
          a.clear();
        } else {
          EXPECT_TRUE(decoder.nextRow(g.data(), withAlpha ? a.data() : nullptr)) << "row " << y;
        }
        if (withAlpha) {
          out.gray.push_back(g);
          out.alpha.push_back(a);
        } else {
          out.composited.push_back(g);
        }
      }
      std::vector<uint8_t> extra(w + 1);
      out.pastTheEnd = out.pastTheEnd && !decoder.nextRow(extra.data());
      decoder.end();
    }
    return out;
  }
  template <class Skip>
  Rows decode(const std::vector<uint8_t>& png, const Skip& skip) {
    EXPECT_TRUE(png_test::writeFile(path_, png));
    FsFile file;
    EXPECT_TRUE(Storage.openFileForRead("TST", path_, file));
    Rows out = decodeAt(file, 0, skip);
    file.close();
    return out;
  }
  Rows decode(const std::vector<uint8_t>& png) {
    return decode(png, [](uint32_t) { return false; });
  }

  // Each interlaced decode of `images` against its plain twin's, row for row. All of them in one file, each decoded
  // where it lies (begin() starts at the file's position): on Windows the first open of a file just written costs
  // about 14 ms, and one file for each would take half a minute here.
  void expectPass7Rows(const std::vector<Image>& images) {
    std::vector<uint8_t> all;
    std::vector<size_t> at;
    for (const Image& im : images) {
      for (const bool interlaced : {false, true}) {
        at.push_back(all.size());
        const std::vector<uint8_t> png = png_test::build(im, interlaced).png;
        all.insert(all.end(), png.begin(), png.end());
      }
    }
    ASSERT_TRUE(png_test::writeFile(path_, all));
    FsFile file;
    ASSERT_TRUE(Storage.openFileForRead("TST", path_, file));
    const auto none = [](uint32_t) { return false; };
    for (size_t i = 0; i < images.size(); ++i) {
      const Image& im = images[i];
      SCOPED_TRACE("colour type " + std::to_string(im.colorType) + ", depth " + std::to_string(im.depth) + ", " +
                   std::to_string(im.width) + "x" + std::to_string(im.height));
      const Rows plain = decodeAt(file, at[2 * i], none);
      const Rows interlaced = decodeAt(file, at[2 * i + 1], none);
      ASSERT_TRUE(plain.begun);
      ASSERT_TRUE(interlaced.begun);
      EXPECT_FALSE(plain.info.interlaced);
      EXPECT_TRUE(interlaced.info.interlaced);
      EXPECT_EQ(im.width, interlaced.info.width);
      EXPECT_EQ(im.height, interlaced.info.height);
      EXPECT_TRUE(interlaced.pastTheEnd);
      for (uint32_t y = 0; y < im.height; ++y) {
        const uint32_t src = shownRow(y, im.height);
        ASSERT_EQ(plain.composited[src], interlaced.composited[y]) << "row " << y << " (the picture's " << src << ")";
        ASSERT_EQ(plain.gray[src], interlaced.gray[y]) << "row " << y;
        ASSERT_EQ(plain.alpha[src], interlaced.alpha[y]) << "row " << y;
      }
    }
    file.close();
  }

  std::string path_;
};

struct Format {
  uint8_t colorType, depth;
};
constexpr Format kFormats[] = {{0, 1}, {0, 2}, {0, 4}, {0, 8}, {0, 16}, {2, 8}, {2, 16}, {3, 1},
                               {3, 2}, {3, 4}, {3, 8}, {4, 8}, {4, 16}, {6, 8}, {6, 16}};

// Widths and heights from 1 (passes 2, 4 and 6 empty across) and 2 (pass 3 and 5 empty down) up past one 8x8 tile.
TEST_F(PngDecoderInterlace, EveryRowIsAPass7RowForEveryFormatAndSize) {
  constexpr uint32_t kWidths[] = {1, 2, 3, 5, 8, 9, 13, 17};
  constexpr uint32_t kHeights[] = {2, 3, 4, 5, 7, 8, 9, 17};
  uint32_t seed = 1;
  std::vector<Image> images;
  for (const Format& f : kFormats) {
    for (const uint32_t w : kWidths) {
      for (const uint32_t h : kHeights) images.push_back(png_test::noise(f.colorType, f.depth, w, h, seed++));
    }
  }
  expectPass7Rows(images);
}

// Wider than one 2 KB IDAT read and more than one stored block: the passes' bytes cross both.
TEST_F(PngDecoderInterlace, ALargerPictureCrossesReadsAndBlocks) {
  expectPass7Rows({png_test::noise(2, 8, 301, 97, 7),     // about 88 KB inflated
                   png_test::noise(6, 16, 64, 129, 8)});  // 8-byte pixels: the filters' widest stride
}

// A downscaler skips rows: a skipped pass-7 row still has to be decoded, for the next row's filter.
TEST_F(PngDecoderInterlace, SkippedRowsKeepTheFilterHistory) {
  for (const Format& f : {Format{2, 8}, Format{3, 4}, Format{0, 16}}) {
    const Image im = png_test::noise(f.colorType, f.depth, 13, 23, 99);
    const auto png = png_test::build(im, true).png;
    const Rows all = decode(png);
    for (const uint32_t period : {2u, 3u, 4u}) {
      SCOPED_TRACE("colour type " + std::to_string(f.colorType) + ", every " + std::to_string(period) + " skipped");
      const Rows some = decode(png, [period](const uint32_t y) { return y % period == 1; });
      ASSERT_TRUE(some.begun);
      for (uint32_t y = 0; y < im.height; ++y) {
        if (y % period == 1) continue;
        ASSERT_EQ(all.composited[y], some.composited[y]) << "row " << y;
        ASSERT_EQ(all.gray[y], some.gray[y]) << "row " << y;
      }
    }
  }
}

// The ring must hold the whole inflated stream, which interlacing lengthens by the passes' filter bytes and part bytes.
// A ring sized for the plain stream would be short of it and could let a back-reference read overwritten bytes.
TEST_F(PngDecoderInterlace, TheRingIsTheWholeInterlacedStream) {
  for (const Format& f : kFormats) {
    for (const uint32_t w : {1u, 3u, 100u}) {
      for (const uint32_t h : {2u, 9u, 60u}) {
        SCOPED_TRACE("colour type " + std::to_string(f.colorType) + ", depth " + std::to_string(f.depth) + ", " +
                     std::to_string(w) + "x" + std::to_string(h));
        const Image im = png_test::noise(f.colorType, f.depth, w, h, 3);
        PngStreamDecoder::Info info;
        info.width = w;
        info.height = h;
        info.bitDepth = f.depth;
        info.colorType = f.colorType;
        const PngStreamDecoder::Scratch plain = PngStreamDecoder::scratchFor(info);
        info.interlaced = true;
        const PngStreamDecoder::Scratch interlaced = PngStreamDecoder::scratchFor(info);
        EXPECT_EQ(InflateReader::ringSizeFor(png_test::build(im, true).streamBytes), interlaced.ringBytes);
        EXPECT_EQ(InflateReader::ringSizeFor(png_test::build(im, false).streamBytes), plain.ringBytes);
        EXPECT_EQ(plain.rowBytes, interlaced.rowBytes) << "pass 7's rows are the picture's";
      }
    }
  }
  PngStreamDecoder::Info gray;
  gray.width = 100;
  gray.height = 60;
  gray.bitDepth = 8;
  gray.colorType = 0;
  const size_t plainRing = PngStreamDecoder::scratchFor(gray).ringBytes;
  gray.interlaced = true;
  EXPECT_EQ(6060u, plainRing);
  EXPECT_EQ(6113u, PngStreamDecoder::scratchFor(gray).ringBytes) << "53 more filter bytes: 113 pass rows, not 60";
}

// Pass 7 starts at row 1: a one-row image has nothing there. Interlace methods past 1 do not exist.
TEST_F(PngDecoderInterlace, OneRowTallOrAnUnknownMethodIsRefused) {
  const Image oneRow = png_test::noise(0, 8, 16, 1, 5);
  EXPECT_FALSE(decode(png_test::build(oneRow, true).png).begun);
  EXPECT_TRUE(decode(png_test::build(oneRow, false).png).begun) << "the plain twin still decodes";

  const Image im = png_test::noise(0, 8, 16, 16, 5);
  EXPECT_FALSE(decode(png_test::build(im, true, 2).png).begun);

  PngStreamDecoder::Info info;
  info.width = 16;
  info.height = 1;
  info.bitDepth = 8;
  info.colorType = 0;
  info.interlaced = true;
  EXPECT_EQ(0u, PngStreamDecoder::scratchFor(info).rowBytes) << "a header begin() refuses";
}

// A stream that ends inside passes 1-6 or inside pass 7: the first row it cannot give fails, and no later one comes.
TEST_F(PngDecoderInterlace, AStreamCutShortFailsCleanly) {
  const Image im = png_test::noise(2, 8, 40, 30, 11);
  const png_test::Built whole = png_test::build(im, true);
  // The IDAT's zlib stream, as build() wrote it: after the signature, IHDR and the IDAT's length and type.
  constexpr size_t kIdatData = 8 + 25 + 8;
  const size_t zlibBytes = whole.png.size() - kIdatData - 4 - 12;  // its CRC, IEND
  for (const size_t keep : {size_t{40}, zlibBytes / 2, zlibBytes - 200}) {
    SCOPED_TRACE("first " + std::to_string(keep) + " of " + std::to_string(zlibBytes) + " zlib bytes");
    std::vector<uint8_t> cut(whole.png.begin(), whole.png.begin() + 8 + 25);
    png_test::appendChunk(cut, "IDAT",
                          std::vector<uint8_t>(whole.png.begin() + kIdatData,
                                               whole.png.begin() + static_cast<std::ptrdiff_t>(kIdatData + keep)));
    png_test::appendChunk(cut, "IEND", {});
    ASSERT_TRUE(png_test::writeFile(path_, cut));
    FsFile file;
    ASSERT_TRUE(Storage.openFileForRead("TST", path_, file));
    PngStreamDecoder decoder;
    PngStreamDecoder::Info info;
    ASSERT_TRUE(decoder.begin(file, info));
    std::vector<uint8_t> row(info.width);
    uint32_t rows = 0;
    while (rows < info.height && decoder.nextRow(row.data())) ++rows;
    EXPECT_LT(rows, info.height);
    EXPECT_FALSE(decoder.nextRow(row.data()));
    EXPECT_FALSE(decoder.skipRow());
    decoder.end();
    file.close();
  }
}

// A deflated fixture, from the generator rather than this file's builder: the same pixels as noise_gray.png.
TEST_F(PngDecoderInterlace, TheDeflatedFixtureIsItsPlainTwinsOddRows) {
  const auto read = [](const char* name) {
    FILE* fp = std::fopen((std::string(FIXTURE_DIR "/") + name).c_str(), "rb");
    std::vector<uint8_t> bytes;
    if (!fp) return bytes;
    int c;
    while ((c = std::fgetc(fp)) != EOF) bytes.push_back(static_cast<uint8_t>(c));
    std::fclose(fp);
    return bytes;
  };
  const Rows plain = decode(read("noise_gray.png"));
  const Rows interlaced = decode(read("noise_gray_adam7.png"));
  ASSERT_TRUE(plain.begun);
  ASSERT_TRUE(interlaced.begun);
  ASSERT_TRUE(interlaced.info.interlaced);
  ASSERT_EQ(150u, interlaced.info.height);
  for (uint32_t y = 0; y < 150; ++y) ASSERT_EQ(plain.composited[shownRow(y, 150)], interlaced.composited[y]) << y;
}

}  // namespace
